#pragma once

#include "bingo/network/TcpConnection.h"

#include <boost/asio.hpp>

#include <atomic>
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
        std::atomic<bool> completed{false};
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
        std::atomic<bool> completed{false};

        connection->asyncConnect(
            host,
            port,
            [&](const boost::system::error_code& error) {
                result = error;
                completed.store(true, std::memory_order_release);
            }
        );
        pumpUntil([&] {
            return completed.load(std::memory_order_acquire);
        });

        if (result) {
            throw boost::system::system_error(result);
        }
    }

    void sendMessage(const Message& message) {
        restartContext();
        boost::system::error_code result;
        std::atomic<bool> completed{false};

        connection->asyncSendMessage(
            message,
            [&](const boost::system::error_code& error) {
                result = error;
                completed.store(true, std::memory_order_release);
            }
        );
        pumpUntil([&] {
            return completed.load(std::memory_order_acquire);
        });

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
                    pending->completed.store(
                        true,
                        std::memory_order_release
                    );
                }
            );
        }

        const auto pending = pendingReceive;
        if (!pending->completed.load(std::memory_order_acquire)) {
            if (timeout == std::chrono::milliseconds::max()) {
                pumpUntil([&] {
                    return pending->completed.load(
                        std::memory_order_acquire
                    );
                });
            } else {
                ioContext.run_for(timeout);
            }
        }

        if (!pending->completed.load(std::memory_order_acquire)) {
            throw boost::system::system_error(
                boost::asio::error::timed_out
            );
        }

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

    bool isOpen() const {
        return connection->isOpen();
    }

    void close() {
        if (!connection) {
            return;
        }

        restartContext();
        boost::system::error_code result;
        std::atomic<bool> completed{false};
        connection->asyncClose(
            [&](const boost::system::error_code& error) {
                result = error;
                completed.store(true, std::memory_order_release);
            }
        );
        pumpUntil([&] {
            return completed.load(std::memory_order_acquire);
        });

        if (result) {
            throw boost::system::system_error(result);
        }
    }
};
