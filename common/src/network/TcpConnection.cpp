#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Frame.h"

#include <array>
#include <new>
#include <stdexcept>
#include <utility>

namespace bingo::network {
namespace {
template <typename Handler, typename... Args>
void invokeSafely(const Handler& handler, Args&&... args) noexcept {
    if (!handler) return;
    try { handler(std::forward<Args>(args)...); } catch (...) {}
}

boost::system::error_code currentExceptionError() noexcept {
    try {
        throw;
    } catch (const boost::system::system_error& error) {
        return error.code();
    } catch (const std::bad_alloc&) {
        return boost::asio::error::no_memory;
    } catch (...) {
        return boost::asio::error::fault;
    }
}

struct ConnectCompletion {
    explicit ConnectCompletion(TcpConnection::ConnectHandler callback)
        : handler(std::move(callback)) {}

    bool complete(const boost::system::error_code& error) noexcept {
        if (completed.exchange(true, std::memory_order_acq_rel)) return false;
        invokeSafely(handler, error);
        return true;
    }

    TcpConnection::ConnectHandler handler;
    std::atomic<bool> completed{false};
    // Accessed only by the connection strand after the operation is posted.
    bool operationActive = false;
};

}

TcpConnection::TcpConnection(boost::asio::io_context& ioContext)
    : socket(ioContext), strand(ioContext.get_executor()) {
}

TcpConnection::TcpConnection(TcpSocket&& acceptedSocket)
    : socket(std::move(acceptedSocket)),
      strand(boost::asio::make_strand(socket.get_executor())) {
    if (socket.is_open()) publishedState.store(State::Open);
}

void TcpConnection::connect(const std::string& host, std::uint16_t port) {
    Mode expected = Mode::Unselected;
    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error("Cannot use synchronous connect in asynchronous mode");
    }
    boost::asio::ip::tcp::resolver syncResolver(socket.get_executor());
    const auto endpoints = syncResolver.resolve(host, std::to_string(port));
    boost::asio::connect(socket, endpoints);
    publishedState.store(State::Open, std::memory_order_release);
}

void TcpConnection::asyncConnect(const std::string& host, std::uint16_t port,
                                 ConnectHandler handler) {
    auto completion = std::make_shared<ConnectCompletion>(std::move(handler));
    auto self = weak_from_this().lock();
    Mode expected = Mode::Unselected;
    if (!self || (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
                  expected == Mode::Synchronous)) {
        completion->complete(boost::asio::error::operation_not_supported);
        return;
    }

    try {
        boost::asio::post(strand,
            [this, self, host, port, completion]() mutable {
            if (asyncClosing) {
                completion->complete(boost::asio::error::operation_aborted);
                return;
            }
            if (resolver || socket.is_open()) {
                completion->complete(boost::asio::error::already_started);
                return;
            }

            auto finish = [this, self, completion](
                              const boost::system::error_code& result) {
                if (completion->completed.load(std::memory_order_acquire)) return;
                resolver.reset();
                if (result || asyncClosing) {
                    boost::system::error_code ignored;
                    socket.close(ignored);
                    publishedState.store(State::Closed, std::memory_order_release);
                } else {
                    publishedState.store(State::Open, std::memory_order_release);
                }
                const auto finalResult = asyncClosing
                    ? boost::system::error_code(boost::asio::error::operation_aborted)
                    : result;
                if (completion->complete(finalResult) &&
                    completion->operationActive) {
                    completion->operationActive = false;
                    operationFinished();
                }
            };

            try {
                resolver = std::make_shared<boost::asio::ip::tcp::resolver>(
                    socket.get_executor());
                ++activeOperations;
                completion->operationActive = true;
                resolver->async_resolve(host, std::to_string(port),
                    boost::asio::bind_executor(strand,
                        [this, self, completion, finish](
                            const boost::system::error_code& resolveError,
                            boost::asio::ip::tcp::resolver::results_type endpoints) mutable {
                            if (resolveError || asyncClosing) {
                                const auto result = asyncClosing
                                    ? boost::asio::error::operation_aborted
                                    : resolveError;
                                finish(result);
                                return;
                            }

                            try {
                                boost::asio::async_connect(socket, endpoints,
                                    boost::asio::bind_executor(strand,
                                        [this, self, completion, finish](
                                            const boost::system::error_code& connectError,
                                            const boost::asio::ip::tcp::endpoint&) mutable {
                                            finish(connectError);
                                        }));
                            } catch (...) {
                                finish(currentExceptionError());
                            }
                        }));
            } catch (...) {
                finish(currentExceptionError());
            }
        });
    } catch (...) {
        completion->complete(currentExceptionError());
    }
}

void TcpConnection::sendMessage(const bingo::protocol::Message& message) {
    Mode expected = Mode::Unselected;
    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error("Cannot use synchronous send in asynchronous mode");
    }
    std::lock_guard<std::mutex> lock(sendCloseMutex);
    const auto frame = bingo::protocol::Frame::encode(message.serialize());
    boost::asio::write(socket, boost::asio::buffer(frame));
}

bingo::protocol::Message TcpConnection::receiveMessage() {
    Mode expected = Mode::Unselected;
    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error("Cannot use synchronous receive in asynchronous mode");
    }
    std::array<std::uint8_t, 4> header{};
    boost::asio::read(socket, boost::asio::buffer(header));
    const std::uint32_t length =
        (static_cast<std::uint32_t>(header[0]) << 24) |
        (static_cast<std::uint32_t>(header[1]) << 16) |
        (static_cast<std::uint32_t>(header[2]) << 8) |
        static_cast<std::uint32_t>(header[3]);
    if (length == 0) throw std::runtime_error("Received an empty frame");
    if (length > bingo::protocol::Frame::MAX_FRAME_SIZE)
        throw std::length_error("Received an oversized frame");
    std::string serializedMessage(length, '\0');
    boost::asio::read(socket, boost::asio::buffer(serializedMessage));
    std::string error;
    auto message = bingo::protocol::Message::deserialize(serializedMessage, error);
    if (!message) throw std::runtime_error("Invalid protocol message: " + error);
    return *message;
}

bool TcpConnection::isOpen() const {
    return publishedState.load(std::memory_order_acquire) == State::Open;
}

void TcpConnection::close() {
    Mode expected = Mode::Unselected;
    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous)
        throw std::logic_error("Use asyncClose in asynchronous mode");
    std::lock_guard<std::mutex> lock(sendCloseMutex);
    if (socket.is_open()) {
        boost::system::error_code error;
        socket.shutdown(TcpSocket::shutdown_both, error);
        socket.close(error);
    }
    publishedState.store(State::Closed, std::memory_order_release);
}

void TcpConnection::asyncReceiveMessage(MessageHandler handler) {
    auto self = weak_from_this().lock();
    Mode expected = Mode::Unselected;
    if (!self || (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
                  expected == Mode::Synchronous)) {
        invokeSafely(handler, boost::asio::error::operation_not_supported,
                     bingo::protocol::Message{});
        return;
    }
    boost::asio::post(strand, [this, self, handler = std::move(handler)]() mutable {
        if (asyncClosing) {
            invokeSafely(handler, boost::asio::error::operation_aborted,
                         bingo::protocol::Message{});
            return;
        }
        if (readActive) {
            invokeSafely(handler, boost::asio::error::already_started,
                         bingo::protocol::Message{});
            return;
        }
        readActive = true;
        ++activeOperations;
        auto header = std::make_shared<std::array<std::uint8_t, 4>>();
        boost::asio::async_read(socket, boost::asio::buffer(*header),
            boost::asio::bind_executor(strand,
                [this, self, header, handler = std::move(handler)](
                    const boost::system::error_code& error, std::size_t) mutable {
                    if (error) {
                        readActive = false;
                        invokeSafely(handler, error, bingo::protocol::Message{});
                        operationFinished();
                        return;
                    }
                    const std::uint32_t length =
                        (static_cast<std::uint32_t>((*header)[0]) << 24) |
                        (static_cast<std::uint32_t>((*header)[1]) << 16) |
                        (static_cast<std::uint32_t>((*header)[2]) << 8) |
                        static_cast<std::uint32_t>((*header)[3]);
                    if (length == 0 || length > bingo::protocol::Frame::MAX_FRAME_SIZE) {
                        readActive = false;
                        invokeSafely(handler, boost::asio::error::message_size,
                                     bingo::protocol::Message{});
                        operationFinished();
                        return;
                    }
                    auto body = std::make_shared<std::string>(length, '\0');
                    boost::asio::async_read(socket, boost::asio::buffer(*body),
                        boost::asio::bind_executor(strand,
                            [this, self, body, handler = std::move(handler)](
                                const boost::system::error_code& bodyError,
                                std::size_t) mutable {
                                readActive = false;
                                if (bodyError) {
                                    invokeSafely(handler, bodyError,
                                                 bingo::protocol::Message{});
                                } else {
                                    std::string parseError;
                                    auto message = bingo::protocol::Message::deserialize(*body, parseError);
                                    if (!message)
                                        invokeSafely(handler, boost::asio::error::invalid_argument,
                                                     bingo::protocol::Message{});
                                    else
                                        invokeSafely(handler, boost::system::error_code{},
                                                     std::move(*message));
                                }
                                operationFinished();
                            }));
                }));
    });
}

void TcpConnection::asyncSendMessage(
    const bingo::protocol::Message& message, SendHandler handler) {
    auto self = weak_from_this().lock();
    Mode expected = Mode::Unselected;
    if (!self || (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
                  expected == Mode::Synchronous)) {
        invokeSafely(handler, boost::asio::error::operation_not_supported);
        return;
    }
    auto frame = std::make_shared<std::vector<std::uint8_t>>();
    try {
        *frame = bingo::protocol::Frame::encode(message.serialize());
    } catch (...) {
        boost::asio::post(strand, [handler = std::move(handler)]() mutable {
            invokeSafely(handler, boost::asio::error::invalid_argument);
        });
        return;
    }
    boost::asio::post(strand, [this, self, frame, handler = std::move(handler)]() mutable {
        if (asyncClosing) {
            invokeSafely(handler, boost::asio::error::operation_aborted);
            return;
        }
        writeQueue.push_back(PendingWrite{frame, std::move(handler)});
        if (!writeActive) startWrite();
    });
}

void TcpConnection::startWrite() {
    if (writeQueue.empty() || asyncClosing) return;
    writeActive = true;
    ++activeOperations;
    auto frame = writeQueue.front().frame;
    boost::asio::async_write(socket, boost::asio::buffer(*frame),
        boost::asio::bind_executor(strand,
            [this, self = shared_from_this(), frame](const boost::system::error_code& error, std::size_t) {
                auto handler = std::move(writeQueue.front().handler);
                writeQueue.pop_front();
                writeActive = false;
                invokeSafely(handler, error);
                if (error) {
                    asyncClosing = true;
                    publishedState.store(State::Closing, std::memory_order_release);
                    boost::system::error_code ignored;
                    socket.close(ignored);
                    while (!writeQueue.empty()) {
                        auto pending = std::move(writeQueue.front().handler);
                        writeQueue.pop_front();
                        invokeSafely(pending, boost::asio::error::operation_aborted);
                    }
                }
                operationFinished();
                if (!error && !writeQueue.empty()) startWrite();
            }));
}

boost::system::error_code TcpConnection::requestClose() {
    return asyncClose({});
}

boost::system::error_code TcpConnection::asyncClose(CloseHandler handler) {
    auto self = weak_from_this().lock();
    Mode expected = Mode::Unselected;
    if (!self || (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
                  expected == Mode::Synchronous)) {
        invokeSafely(handler, boost::asio::error::operation_not_supported);
        return boost::asio::error::operation_not_supported;
    }
    boost::asio::post(strand, [this, self, handler = std::move(handler)]() mutable {
        if (handler) closeHandlers.push_back(std::move(handler));
        if (!asyncClosing) {
            asyncClosing = true;
            publishedState.store(State::Closing, std::memory_order_release);
            boost::system::error_code ignored;
            if (resolver) resolver->cancel();
            socket.cancel(ignored);
            socket.shutdown(TcpSocket::shutdown_both, ignored);
            socket.close(ignored);
            while (writeQueue.size() > (writeActive ? 1U : 0U)) {
                auto pending = std::move(writeQueue.back().handler);
                writeQueue.pop_back();
                invokeSafely(pending, boost::asio::error::operation_aborted);
            }
        }
        finishCloseIfReady();
    });
    return {};
}

void TcpConnection::operationFinished() {
    if (activeOperations > 0) --activeOperations;
    finishCloseIfReady();
}

void TcpConnection::finishCloseIfReady() {
    if (!asyncClosing || activeOperations != 0) return;
    publishedState.store(State::Closed, std::memory_order_release);
    auto handlers = std::move(closeHandlers);
    closeHandlers.clear();
    for (auto& handler : handlers)
        invokeSafely(handler, boost::system::error_code{});
}

}
