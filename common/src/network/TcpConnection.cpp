#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Frame.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <new>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <poll.h>
#include <sys/socket.h>
#endif

namespace bingo::network {
namespace {

template <typename Handler, typename... Args>
void invokeSafely(const Handler& handler, Args&&... args) noexcept {
    if (!handler) return;

    try {
        handler(std::forward<Args>(args)...);
    } catch (...) {
    }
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
        if (completed.exchange(true, std::memory_order_acq_rel)) {
            return false;
        }

        invokeSafely(handler, error);
        return true;
    }

    TcpConnection::ConnectHandler handler;
    std::atomic<bool> completed{false};
    bool operationActive = false;
};

} // namespace

TcpConnection::TcpConnection(boost::asio::io_context& ioContext)
    : socket(ioContext),
      strand(ioContext.get_executor()) {
}

    TcpConnection::TcpConnection(TcpSocket&& acceptedSocket)
        : socket(std::move(acceptedSocket)),
          strand(boost::asio::make_strand(socket.get_executor())) {
    if (socket.is_open()) {
        // A failed mode change must not leave this connection in a state
        // where synchronous I/O can block indefinitely. The constructor
        // propagates the error; the socket is closed during unwinding.
        socket.non_blocking(true);
        publishedState.store(State::Open, std::memory_order_release);
    }
}

void TcpConnection::connect(const std::string& host, std::uint16_t port) {
    Mode expected = Mode::Unselected;

    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error(
            "Cannot use synchronous connect in asynchronous mode");
        }

    boost::asio::ip::tcp::resolver syncResolver(socket.get_executor());
    const auto endpoints = syncResolver.resolve(host, std::to_string(port));

    boost::asio::connect(socket, endpoints);
    socket.non_blocking(true);

    publishedState.store(State::Open, std::memory_order_release);
}

void TcpConnection::asyncConnect(
    const std::string& host,
    std::uint16_t port,
    ConnectHandler handler) {

    std::shared_ptr<ConnectCompletion> completion;

    try {
        completion = std::make_shared<ConnectCompletion>(std::move(handler));
    } catch (...) {
        invokeSafely(handler, currentExceptionError());
        return;
    }

    auto self = weak_from_this().lock();

    Mode expected = Mode::Unselected;

    if (!self ||
        (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
         expected == Mode::Synchronous)) {
        completion->complete(
            boost::asio::error::operation_not_supported);
        return;
    }

    try {
        boost::asio::post(
            strand,
            [this, self, host, port, completion]() mutable {
                if (asyncClosing) {
                    completion->complete(
                        boost::asio::error::operation_aborted);
                    return;
                }

                if (resolver || socket.is_open()) {
                    completion->complete(
                        boost::asio::error::already_started);
                    return;
                }

                auto finish =
                    [this, self, completion](
                        const boost::system::error_code& result) {

                        if (completion->completed.load(
                                std::memory_order_acquire)) {
                            return;
                        }

                        resolver.reset();

                        if (result || asyncClosing) {
                            boost::system::error_code ignored;
                            socket.close(ignored);

                            publishedState.store(
                                State::Closed,
                                std::memory_order_release);
                        } else {
                            publishedState.store(
                                State::Open,
                                std::memory_order_release);
                        }

                        const auto finalResult =
                            asyncClosing
                                ? boost::system::error_code(
                                      boost::asio::error::operation_aborted)
                                : result;

                        if (completion->complete(finalResult) &&
                            completion->operationActive) {

                            completion->operationActive = false;
                            operationFinished();
                        }
                    };

                try {
                    resolver =
                        std::make_shared<boost::asio::ip::tcp::resolver>(
                            socket.get_executor());

                    ++activeOperations;
                    completion->operationActive = true;

                    resolver->async_resolve(
                        host,
                        std::to_string(port),
                        boost::asio::bind_executor(
                            strand,
                            [this, self, completion, finish](
                                const boost::system::error_code& resolveError,
                                boost::asio::ip::tcp::resolver::results_type
                                    endpoints) mutable {

                                if (resolveError || asyncClosing) {
                                    finish(
                                        asyncClosing
                                            ? boost::system::error_code(
                                                  boost::asio::error::
                                                      operation_aborted)
                                            : resolveError);
                                    return;
                                }

                                try {
                                    boost::asio::async_connect(
                                        socket,
                                        endpoints,
                                        boost::asio::bind_executor(
                                            strand,
                                            [finish](
                                                const boost::system::
                                                    error_code& connectError,
                                                const boost::asio::ip::tcp::
                                                    endpoint&) mutable {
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

void TcpConnection::sendMessage(
        const bingo::protocol::Message& message) {

    Mode expected = Mode::Unselected;

    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error(
            "Cannot use synchronous send in asynchronous mode");
        }

    std::lock_guard<std::mutex> lock(sendCloseMutex);

    const auto frame =
        bingo::protocol::Frame::encode(message.serialize());

    // Bound the send so that a peer which stops reading cannot block the
    // caller (and every lock it holds) indefinitely.
    const auto deadline = std::chrono::steady_clock::now() + SEND_TIMEOUT;
    std::size_t sent = 0;

    while (sent < frame.size()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            // The stream now holds a partial frame, so it cannot be reused.
            boost::system::error_code ignored;
            socket.shutdown(TcpSocket::shutdown_both, ignored);
            publishedState.store(State::Closing, std::memory_order_release);
            throw boost::system::system_error(boost::asio::error::timed_out);
        }

        boost::system::error_code error;
        const std::size_t written = socket.write_some(
            boost::asio::buffer(frame.data() + sent, frame.size() - sent),
            error);

        if (error == boost::asio::error::would_block ||
            error == boost::asio::error::try_again) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
            }

        if (error && error != boost::asio::error::interrupted) {
            throw boost::system::system_error(error);
        }

        sent += written;
    }
}

bingo::protocol::Message TcpConnection::receiveMessage(
    std::chrono::milliseconds timeout) {

    const bool hasDeadline =
        timeout != std::chrono::milliseconds::max();

    const auto deadline = hasDeadline
        ? std::chrono::steady_clock::now() + timeout
        : std::chrono::steady_clock::time_point::max();

    Mode expected = Mode::Unselected;

    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error(
            "Cannot use synchronous receive in asynchronous mode");
    }

    // Read only when the socket is reported as readable.
    // The short select timeout also lets shutdown() interrupt this loop
    // on Windows, where socket.shutdown() may not release a blocked read.
    const auto readExact =
        [this, hasDeadline, deadline](
            void* destination,
            std::size_t length) {

        auto* output = static_cast<std::uint8_t*>(destination);
        std::size_t received = 0;

        while (received < length) {

            if (publishedState.load(std::memory_order_acquire) !=
                State::Open) {
                throw boost::system::system_error(
                    boost::asio::error::operation_aborted);
            }

            auto waitDuration = std::chrono::milliseconds(50);

            if (hasDeadline) {
                const auto remaining =
                    deadline - std::chrono::steady_clock::now();

                if (remaining <=
                    std::chrono::steady_clock::duration::zero()) {
                    throw boost::system::system_error(
                        boost::asio::error::timed_out);
                }

                waitDuration = std::min(
                    waitDuration,
                    std::chrono::duration_cast<
                        std::chrono::milliseconds
                    >(remaining));

                if (waitDuration.count() == 0) {
                    waitDuration = std::chrono::milliseconds(1);
                }
            }

#ifdef _WIN32
            const auto waitMicroseconds =
                std::chrono::duration_cast<
                    std::chrono::microseconds
                >(waitDuration);

            timeval selectTimeout{};

            selectTimeout.tv_sec = static_cast<long>(
                waitMicroseconds.count() / 1'000'000);

            selectTimeout.tv_usec = static_cast<long>(
                waitMicroseconds.count() % 1'000'000);

            fd_set readSet;
            FD_ZERO(&readSet);
            FD_SET(socket.native_handle(), &readSet);

            const int result = ::select(
                0,
                &readSet,
                nullptr,
                nullptr,
                &selectTimeout);

            if (result == SOCKET_ERROR) {
                const int error = WSAGetLastError();

                if (error == WSAEINTR) {
                    continue;
                }

                throw boost::system::system_error(
                    boost::system::error_code(
                        error,
                        boost::system::system_category()));
            }
#else
            // poll() rather than select(): FD_SET cannot represent
            // descriptors at or above FD_SETSIZE (usually 1024).
            pollfd descriptor{};
            descriptor.fd = socket.native_handle();
            descriptor.events = POLLIN;

            const int result = ::poll(
                &descriptor,
                1,
                static_cast<int>(waitDuration.count()));

            if (result < 0) {
                if (errno == EINTR) {
                    continue;
                }

                throw boost::system::system_error(
                    boost::system::error_code(
                        errno,
                        boost::system::generic_category()));
            }
#endif

            // No data arrived during this polling interval.
            if (result == 0) {
                if (hasDeadline &&
                    std::chrono::steady_clock::now() >= deadline) {
                    throw boost::system::system_error(
                        boost::asio::error::timed_out);
                }

                continue;
            }

            if (publishedState.load(std::memory_order_acquire) !=
                State::Open) {
                throw boost::system::system_error(
                    boost::asio::error::operation_aborted);
            }

            boost::system::error_code error;

            const std::size_t bytesRead = socket.read_some(
                boost::asio::buffer(
                    output + received,
                    length - received),
                error);

            // The socket is non-blocking, so "readable" can be a false alarm.
            if (error == boost::asio::error::would_block ||
                error == boost::asio::error::try_again) {
                continue;
            }

            if (error) {
                throw boost::system::system_error(error);
            }

            if (bytesRead == 0) {
                throw boost::system::system_error(
                    boost::asio::error::eof);
            }

            received += bytesRead;
        }
    };

    std::array<std::uint8_t, 4> header{};

    readExact(header.data(), header.size());

    const std::uint32_t length =
        (static_cast<std::uint32_t>(header[0]) << 24) |
        (static_cast<std::uint32_t>(header[1]) << 16) |
        (static_cast<std::uint32_t>(header[2]) << 8) |
        static_cast<std::uint32_t>(header[3]);

    if (length == 0) {
        throw std::runtime_error("Received an empty frame");
    }

    if (length > bingo::protocol::Frame::MAX_FRAME_SIZE) {
        throw std::length_error("Received an oversized frame");
    }

    std::string serializedMessage(length, '\0');

    // The same deadline applies to both the header and message body.
    readExact(
        serializedMessage.data(),
        serializedMessage.size());

    std::string error;

    auto message =
        bingo::protocol::Message::deserialize(
            serializedMessage,
            error);

    if (!message) {
        throw std::runtime_error(
            "Invalid protocol message: " + error);
    }

    return *message;
}
bool TcpConnection::isOpen() const {
    return publishedState.load(std::memory_order_acquire) == State::Open;
}

void TcpConnection::shutdown() {
    Mode expected = Mode::Unselected;

    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error("Use asyncClose in asynchronous mode");
    }

    std::lock_guard<std::mutex> lock(lifecycleMutex);

    if (!socket.is_open()) {
        publishedState.store(State::Closed, std::memory_order_release);
        return;
    }

    boost::system::error_code ignored;
    socket.shutdown(TcpSocket::shutdown_both, ignored);
    publishedState.store(State::Closing, std::memory_order_release);
}

void TcpConnection::close() {
    Mode expected = Mode::Unselected;

    if (!mode.compare_exchange_strong(expected, Mode::Synchronous) &&
        expected == Mode::Asynchronous) {
        throw std::logic_error("Use asyncClose in asynchronous mode");
    }

    std::lock_guard<std::mutex> lifecycleLock(lifecycleMutex);
    std::lock_guard<std::mutex> sendLock(sendCloseMutex);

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

    if (!self ||
        (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
         expected == Mode::Synchronous)) {
        invokeSafely(
            handler,
            boost::asio::error::operation_not_supported,
            bingo::protocol::Message{});
        return;
    }

    std::shared_ptr<MessageHandler> callback;

    try {
        callback = std::make_shared<MessageHandler>(std::move(handler));
    } catch (...) {
        invokeSafely(
            handler,
            currentExceptionError(),
            bingo::protocol::Message{});
        return;
    }

    try {
        boost::asio::post(
            strand,
            [this, self, callback]() mutable {
                if (asyncClosing) {
                    invokeSafely(
                        *callback,
                        boost::asio::error::operation_aborted,
                        bingo::protocol::Message{});
                    return;
                }

                if (readActive) {
                    invokeSafely(
                        *callback,
                        boost::asio::error::already_started,
                        bingo::protocol::Message{});
                    return;
                }

                std::shared_ptr<
                    std::array<std::uint8_t, 4>> header;

                try {
                    header = std::make_shared<
                        std::array<std::uint8_t, 4>>();
                } catch (...) {
                    invokeSafely(
                        *callback,
                        currentExceptionError(),
                        bingo::protocol::Message{});
                    return;
                }

                readActive = true;
                ++activeOperations;

                try {
                    boost::asio::async_read(
                        socket,
                        boost::asio::buffer(*header),
                        boost::asio::bind_executor(
                            strand,
                            [this, self, header, callback](
                                const boost::system::error_code& error,
                                std::size_t) mutable {

                                if (error) {
                                    readActive = false;

                                    invokeSafely(
                                        *callback,
                                        error,
                                        bingo::protocol::Message{});

                                    operationFinished();
                                    return;
                                }

                                const std::uint32_t length =
                                    (static_cast<std::uint32_t>((*header)[0])
                                     << 24) |
                                    (static_cast<std::uint32_t>((*header)[1])
                                     << 16) |
                                    (static_cast<std::uint32_t>((*header)[2])
                                     << 8) |
                                    static_cast<std::uint32_t>((*header)[3]);

                                if (length == 0 ||
                                    length >
                                        bingo::protocol::Frame::MAX_FRAME_SIZE) {

                                    readActive = false;

                                    invokeSafely(
                                        *callback,
                                        boost::asio::error::message_size,
                                        bingo::protocol::Message{});

                                    operationFinished();
                                    return;
                                }

                                std::shared_ptr<std::string> body;

                                try {
                                    body = std::make_shared<std::string>(
                                        length, '\0');
                                } catch (...) {
                                    readActive = false;

                                    invokeSafely(
                                        *callback,
                                        currentExceptionError(),
                                        bingo::protocol::Message{});

                                    operationFinished();
                                    return;
                                }

                                try {
                                    boost::asio::async_read(
                                        socket,
                                        boost::asio::buffer(*body),
                                        boost::asio::bind_executor(
                                            strand,
                                            [this, self, body, callback](
                                                const boost::system::
                                                    error_code& bodyError,
                                                std::size_t) mutable {

                                                readActive = false;

                                                if (bodyError) {
                                                    invokeSafely(
                                                        *callback,
                                                        bodyError,
                                                        bingo::protocol::
                                                            Message{});
                                                } else {
                                                    try {
                                                        std::string parseError;

                                                        auto message =
                                                            bingo::protocol::
                                                                Message::
                                                                    deserialize(
                                                                        *body,
                                                                        parseError);

                                                        if (!message) {
                                                            invokeSafely(
                                                                *callback,
                                                                boost::asio::
                                                                    error::
                                                                        invalid_argument,
                                                                bingo::protocol::
                                                                    Message{});
                                                        } else {
                                                            invokeSafely(
                                                                *callback,
                                                                boost::system::
                                                                    error_code{},
                                                                std::move(
                                                                    *message));
                                                        }
                                                    } catch (...) {
                                                        invokeSafely(
                                                            *callback,
                                                            currentExceptionError(),
                                                            bingo::protocol::
                                                                Message{});
                                                    }
                                                }

                                                operationFinished();
                                            }));
                                } catch (...) {
                                    readActive = false;

                                    invokeSafely(
                                        *callback,
                                        currentExceptionError(),
                                        bingo::protocol::Message{});

                                    operationFinished();
                                }
                            }));

                } catch (...) {
                    readActive = false;

                    invokeSafely(
                        *callback,
                        currentExceptionError(),
                        bingo::protocol::Message{});

                    operationFinished();
                }
            });

    } catch (...) {
        invokeSafely(
            *callback,
            currentExceptionError(),
            bingo::protocol::Message{});
    }
}

void TcpConnection::asyncSendMessage(
    const bingo::protocol::Message& message,
    SendHandler handler) {

    auto self = weak_from_this().lock();

    Mode expected = Mode::Unselected;

    if (!self ||
        (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
         expected == Mode::Synchronous)) {
        invokeSafely(
            handler,
            boost::asio::error::operation_not_supported);
        return;
    }

    std::shared_ptr<SendHandler> callback;
    std::shared_ptr<std::vector<std::uint8_t>> frame;

    try {
        callback = std::make_shared<SendHandler>(std::move(handler));

        frame = std::make_shared<std::vector<std::uint8_t>>(
            bingo::protocol::Frame::encode(message.serialize()));

    } catch (...) {
        const auto error = currentExceptionError();

        if (callback) {
            invokeSafely(*callback, error);
        }
        else {
            invokeSafely(handler, error);
        }

        return;
    }

    try {
        boost::asio::post(
            strand,
            [this, self, frame, callback]() mutable {
                if (asyncClosing) {
                    invokeSafely(
                        *callback,
                        boost::asio::error::operation_aborted);
                    return;
                }

                try {
                    writeQueue.push_back(
                        PendingWrite{frame, *callback});

                    *callback = {};

                } catch (...) {
                    invokeSafely(
                        *callback,
                        currentExceptionError());
                    return;
                }

                if (!writeActive) {
                    startWrite();
                }
            });

    } catch (...) {
        invokeSafely(*callback, currentExceptionError());
    }
}

void TcpConnection::startWrite() {
    if (writeQueue.empty() || asyncClosing) {
        return;
    }

    writeActive = true;
    ++activeOperations;

    auto self = shared_from_this();
    auto frame = writeQueue.front().frame;

    try {
        boost::asio::async_write(
            socket,
            boost::asio::buffer(*frame),
            boost::asio::bind_executor(
                strand,
                [this, self, frame](
                    const boost::system::error_code& error,
                    std::size_t) {

                    if (writeQueue.empty()) {
                        writeActive = false;
                        operationFinished();
                        return;
                    }

                    auto handler =
                        std::move(writeQueue.front().handler);

                    writeQueue.pop_front();
                    writeActive = false;

                    invokeSafely(handler, error);

                    if (error) {
                        asyncClosing = true;

                        publishedState.store(
                            State::Closing,
                            std::memory_order_release);

                        boost::system::error_code ignored;
                        socket.close(ignored);

                        while (!writeQueue.empty()) {
                            auto pending =
                                std::move(writeQueue.front().handler);

                            writeQueue.pop_front();

                            invokeSafely(
                                pending,
                                boost::asio::error::operation_aborted);
                        }
                    }

                    operationFinished();

                    if (!error && !writeQueue.empty()) {
                        startWrite();
                    }
                }));

    } catch (...) {
        const auto error = currentExceptionError();

        writeActive = false;

        if (!writeQueue.empty()) {
            auto handler = std::move(writeQueue.front().handler);
            writeQueue.pop_front();

            invokeSafely(handler, error);
        }

        operationFinished();

        if (!writeQueue.empty() && !asyncClosing) {
            startWrite();
        }
    }
}

boost::system::error_code TcpConnection::requestClose() {
    return asyncClose({});
}

boost::system::error_code TcpConnection::asyncClose(
    CloseHandler handler) {

    auto self = weak_from_this().lock();

    Mode expected = Mode::Unselected;

    if (!self ||
        (!mode.compare_exchange_strong(expected, Mode::Asynchronous) &&
         expected == Mode::Synchronous)) {
        invokeSafely(
            handler,
            boost::asio::error::operation_not_supported);

        return boost::asio::error::operation_not_supported;
    }

    std::shared_ptr<CloseHandler> callback;

    try {
        callback = std::make_shared<CloseHandler>(std::move(handler));
    } catch (...) {
        invokeSafely(handler, currentExceptionError());
        return currentExceptionError();
    }

    try {
        boost::asio::post(
            strand,
            [this, self, callback]() mutable {
                if (*callback) {
                    try {
                        closeHandlers.push_back(*callback);
                        *callback = {};
                    } catch (...) {
                        invokeSafely(
                            *callback,
                            currentExceptionError());
                    }
                }

                if (!asyncClosing) {
                    asyncClosing = true;

                    publishedState.store(
                        State::Closing,
                        std::memory_order_release);

                    boost::system::error_code ignored;

                    if (resolver) {
                        resolver->cancel();
                    }

                    socket.cancel(ignored);
                    socket.shutdown(TcpSocket::shutdown_both, ignored);
                    socket.close(ignored);

                    while (
                        writeQueue.size() >
                        (writeActive ? 1U : 0U)) {

                        auto pending =
                            std::move(writeQueue.back().handler);

                        writeQueue.pop_back();

                        invokeSafely(
                            pending,
                            boost::asio::error::operation_aborted);
                    }
                }

                finishCloseIfReady();
            });

    } catch (...) {
        const auto error = currentExceptionError();
        invokeSafely(*callback, error);
        return error;
    }

    return {};
}

void TcpConnection::operationFinished() {
    if (activeOperations > 0) {
        --activeOperations;
    }

    finishCloseIfReady();
}

void TcpConnection::finishCloseIfReady() {
    if (!asyncClosing || activeOperations != 0) {
        return;
    }

    publishedState.store(State::Closed, std::memory_order_release);

    auto handlers = std::move(closeHandlers);
    closeHandlers.clear();

    for (auto& handler : handlers) {
        invokeSafely(handler, boost::system::error_code{});
    }
}

} // namespace bingo::network
