#pragma once

#include "bingo/network/TcpConnection.h"

#include <boost/asio.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

class TestTcpConnection {
public:
    using Message = bingo::protocol::Message;

private:
    boost::asio::io_context& ioContext;
    std::shared_ptr<bingo::network::TcpConnection> connection;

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
        ioContext.run();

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
        ioContext.run();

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

        std::optional<Message> result;
        boost::system::error_code receiveError;
        bool completed = false;
        bool timedOut = false;

        boost::asio::steady_timer timer(ioContext);
        if (timeout != std::chrono::milliseconds::max()) {
            timer.expires_after(timeout);
            timer.async_wait([&](const boost::system::error_code& error) {
                if (!error && !completed) {
                    completed = true;
                    timedOut = true;
                    connection->asyncClose();
                }
            });
        }

        connection->asyncReceiveMessage(
            [&](const boost::system::error_code& error, Message message) {
                if (completed) {
                    return;
                }

                completed = true;
                receiveError = error;
                if (!error) {
                    result = std::move(message);
                }
                boost::system::error_code ignored;
                timer.cancel(ignored);
            }
        );

        ioContext.run();

        if (timedOut) {
            throw boost::system::system_error(
                boost::asio::error::timed_out
            );
        }
        if (receiveError) {
            throw boost::system::system_error(receiveError);
        }
        if (!result) {
            throw std::runtime_error("Asynchronous test receive did not complete");
        }
        return std::move(*result);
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
        ioContext.run();

        if (!completed) {
            throw std::runtime_error("Asynchronous test close did not complete");
        }
        if (result) {
            throw boost::system::system_error(result);
        }
    }
};
