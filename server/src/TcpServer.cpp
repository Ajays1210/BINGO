#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"

#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace bingo::server {

TcpServer::TcpServer(
    boost::asio::io_context& context,
    std::uint16_t port
)
    : ioContext(context),
      acceptor(
          context,
          boost::asio::ip::tcp::endpoint(
              boost::asio::ip::tcp::v4(),
              port
          )
      ),
      maintenanceTimer(context) {
}

std::uint16_t TcpServer::getPort() const {
    return acceptor.local_endpoint().port();
}

void TcpServer::setTimeouts(
    std::chrono::milliseconds turn,
    std::chrono::milliseconds idle,
    std::chrono::milliseconds waiting
) {
    if (turn <= std::chrono::milliseconds::zero() ||
        idle <= std::chrono::milliseconds::zero() ||
        waiting <= std::chrono::milliseconds::zero()) {
        throw std::invalid_argument(
            "Server timeouts must all be greater than zero"
        );
    }

    turnTimeout = turn;
    idleTimeout = idle;
    waitingTimeout = waiting;
}

void TcpServer::run() {
    if (stopping.load()) {
        return;
    }

    const auto port = acceptor.local_endpoint().port();
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "BINGO Server is listening on port "
                  << port << '\n';
    }

    acceptNext();
    scheduleMaintenance();

    ioContext.run();

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Server event loop stopped.\n";
    }
}

void TcpServer::acceptNext() {
    if (stopping.load() || !acceptor.is_open()) {
        return;
    }

    acceptor.async_accept(
        [this](const boost::system::error_code& error,
               boost::asio::ip::tcp::socket socket) {
            if (stopping.load()) {
                return;
            }

            if (!error) {
                std::shared_ptr<bingo::network::TcpConnection> connection;

                try {
                    connection =
                        std::make_shared<bingo::network::TcpConnection>(
                            std::move(socket)
                        );
                }
                catch (const std::exception& exception) {
                    std::lock_guard<std::mutex> lock(outputMutex);
                    std::cerr << "Failed to configure accepted socket: "
                              << exception.what() << '\n';
                }

                if (connection) {
                    bool accepted = false;
                    {
                        std::lock_guard<std::mutex> lock(activeConnectionsMutex);
                        if (activeConnections.size() < MAX_CONNECTIONS &&
                            !stopping.load()) {
                            activeConnections.insert(connection);
                            accepted = true;
                        }
                    }

                    if (accepted) {
                        {
                            std::lock_guard<std::mutex> lock(outputMutex);
                            std::cout << "\nNew client connection accepted.\n";
                        }
                        handleClient(std::move(connection));
                    }
                    else {
                        connection->asyncClose();
                    }
                }
            }
            else if (error != boost::asio::error::operation_aborted) {
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cerr << "Accept error: " << error.message() << '\n';
            }

            acceptNext();
        }
    );
}

void TcpServer::scheduleMaintenance() {
    if (stopping.load()) {
        return;
    }

    maintenanceTimer.expires_after(std::chrono::milliseconds(100));
    maintenanceTimer.async_wait(
        [this](const boost::system::error_code& error) {
            if (error || stopping.load()) {
                return;
            }

            try {
                skipExpiredTurns();
                closeIdleClients();
            }
            catch (const std::exception& exception) {
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cerr << "Timer error: " << exception.what() << '\n';
            }

            scheduleMaintenance();
        }
    );
}

void TcpServer::stop() {
    if (stopping.exchange(true)) {
        return;
    }

    boost::asio::post(ioContext, [this]() {
        boost::system::error_code ignored;
        acceptor.cancel(ignored);
        acceptor.close(ignored);
        maintenanceTimer.cancel();

        std::vector<std::shared_ptr<bingo::network::TcpConnection>>
            connections;
        {
            std::lock_guard<std::mutex> lock(activeConnectionsMutex);
            connections.assign(
                activeConnections.begin(),
                activeConnections.end()
            );
        }

        for (const auto& connection : connections) {
            if (connection) {
                connection->asyncClose();
            }
        }

        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "\nShutting down BINGO Server...\n";
    });
}

} // namespace bingo::server
