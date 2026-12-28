#pragma once

#include "bingo/network/TcpConnection.h"

#include <boost/asio.hpp>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

class TestTcpConnection {
public:
    using Message = bingo::protocol::Message;

private:
    boost::asio::io_context& ioContext;
    std::shared_ptr<bingo::network::TcpConnection> connection;

    struct PendingReceive {
        bool completed = false;
        boost::system::error_code error;
        std::optional<Message> message;
    };

    std::shared_ptr<PendingReceive> pendingReceive;

    void pumpUntil(const std::function<bool()>& completed) {
        while (!completed()) {
            ioContext.run_for(std::chrono::milliseconds(10));
            if (ioContext.stopped()) {
                ioContext.restart();
            }
        }
    }

    void restartContext() {
        if (ioContext.stopped()) {
            ioContext.restart();
        }
    }

public:
    explicit TestTcpConnection(boost::asio::io_context& context)
        : ioContext(context),
          connection(
              std::make_shared<bingo::network::TcpConnection>(context)
          ) {}

    TestTcpConnection(const TestTcpConnection&) = delete;
    TestTcpConnection& operator=(const TestTcpConnection&) = delete;

    ~TestTcpConnection() {
        try {
            close();
        } catch (...) {
        }
    }

    void connect(const std::string& host, std::uint16_t port) {
        restartContext();
        boost::system::error_code result;
        bool completed = false;

        connection->asyncConnect(
            host,
            port,
            [&](const boost::system::error_code& error) {
                result = error;
                completed = true;
            }
        );
        pumpUntil([&] { return completed; });

        if (!completed) {
            throw std::runtime_error("Asynchronous test connect did not complete");
        }
        if (result) {
            throw boost::system::system_error(result);
        }
    }

    void sendMessage(const Message& message) {
        restartContext();
        boost::system::error_code result;
        bool completed = false;

        connection->asyncSendMessage(
            message,
            [&](const boost::system::error_code& error) {
                result = error;
                completed = true;
            }
        );
        pumpUntil([&] { return completed; });

        if (!completed) {
            throw std::runtime_error("Asynchronous test send did not complete");
        }
        if (result) {
            throw boost::system::system_error(result);
        }
    }

    Message receiveMessage(
        std::chrono::milliseconds timeout =
            std::chrono::milliseconds::max()
    ) {
        restartContext();

        if (!pendingReceive) {
            pendingReceive = std::make_shared<PendingReceive>();
            const auto pending = pendingReceive;

            connection->asyncReceiveMessage(
                [pending](const boost::system::error_code& error,
                          Message message) {
                    pending->error = error;
                    if (!error) {
                        pending->message = std::move(message);
                    }
                    pending->completed = true;
                }
            );
        }

        const auto pending = pendingReceive;
        if (pending->completed) {
            pendingReceive.reset();
            if (pending->error) {
                throw boost::system::system_error(pending->error);
            }
            if (!pending->message) {
                throw std::runtime_error(
                    "Asynchronous test receive returned no message"
                );
            }
            return std::move(*pending->message);
        }

        bool timedOut = false;
        boost::asio::steady_timer timer(ioContext);

        if (timeout != std::chrono::milliseconds::max()) {
            timer.expires_after(timeout);
            timer.async_wait([&](const boost::system::error_code& error) {
                if (!error && !pending->completed) {
                    timedOut = true;
                }
            });

            ioContext.run_for(timeout);
        } else {
            pumpUntil([&] { return pending->completed; });
        }

        if (pending->completed) {
            boost::system::error_code ignored;
            timer.cancel(ignored);
            pendingReceive.reset();

            if (pending->error) {
                throw boost::system::system_error(pending->error);
            }
            if (!pending->message) {
                throw std::runtime_error(
                    "Asynchronous test receive returned no message"
                );
            }
            return std::move(*pending->message);
        }

        if (timedOut) {
            throw boost::system::system_error(
                boost::asio::error::timed_out
            );
        }

        throw std::runtime_error("Asynchronous test receive did not complete");
    }

    bool isOpen() const {
        return connection->isOpen();
    }

    void close() {
        if (!connection) {
            return;
        }

        restartContext();
        boost::system::error_code result;
        bool completed = false;
        connection->asyncClose(
            [&](const boost::system::error_code& error) {
                result = error;
                completed = true;
            }
        );
        pumpUntil([&] { return completed; });

        if (!completed) {
            throw std::runtime_error("Asynchronous test close did not complete");
        }
        if (result) {
            throw boost::system::system_error(result);
        }
    }
};
