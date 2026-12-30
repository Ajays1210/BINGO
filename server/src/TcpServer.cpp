#include "bingo/server/TcpServer.h"

#include "bingo/logging/Logger.h"
#include "bingo/network/TcpConnection.h"

#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace bingo::server {
namespace {

ServerConfig configForPort(std::uint16_t port) {
    ServerConfig config;
    config.tcpPort = port;
    return config;
}

} // namespace

TcpServer::TcpServer(
    boost::asio::io_context& context,
    std::uint16_t port
)
    : TcpServer(context, configForPort(port)) {
}

TcpServer::TcpServer(
    boost::asio::io_context& context,
    ServerConfig serverConfig
)
    : config(std::move(serverConfig)),
      ioContext(context),
      acceptor(
          context,
          boost::asio::ip::tcp::endpoint(
              boost::asio::ip::tcp::v4(),
              config.tcpPort
          )
      ),
      maintenanceTimer(context),
      acceptRetryTimer(context) {
    config.validate();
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

    config.turnTimeout = turn;
    config.idleTimeout = idle;
    config.waitingTimeout = waiting;
}

void TcpServer::run() {
    if (stopping.load()) {
        return;
    }

    bingo::logging::Logger::info(
        "BINGO server listening on TCP port ",
        acceptor.local_endpoint().port()
    );

    acceptNext();
    scheduleMaintenance();
    ioContext.run();

    bingo::logging::Logger::info("Server event loop stopped.");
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
                acceptRetryDelay = std::chrono::milliseconds::zero();
                std::shared_ptr<bingo::network::TcpConnection> connection;

                try {
                    connection =
                        std::make_shared<bingo::network::TcpConnection>(
                            std::move(socket)
                        );
                }
                catch (const std::exception& exception) {
                    bingo::logging::Logger::error(
                        "Failed to configure accepted socket: ",
                        exception.what()
                    );
                }

                if (connection) {
                    bool accepted = false;
                    {
                        std::lock_guard<std::mutex> lock(activeConnectionsMutex);
                        if (activeConnections.size() < config.maxConnections &&
                            !stopping.load()) {
                            activeConnections.insert(connection);
                            accepted = true;
                        }
                    }

                    if (accepted) {
                        bingo::logging::Logger::info(
                            "New client connection accepted."
                        );
                        handleClient(std::move(connection));
                    }
                    else {
                        bingo::logging::Logger::warning(
                            "Connection rejected: server capacity reached."
                        );
                        connection->asyncClose();
                    }
                }
            }
            else if (error != boost::asio::error::operation_aborted) {
                // Errors such as running out of descriptors repeat at once,
                // so wait before retrying and log only the first of a run.
                if (acceptRetryDelay == std::chrono::milliseconds::zero()) {
                    bingo::logging::Logger::error(
                        "Accept error: ", error.message(),
                        ". Retrying until it clears."
                    );
                    acceptRetryDelay = std::chrono::milliseconds(100);
                }
                else {
                    acceptRetryDelay = std::min(
                        acceptRetryDelay * 2, std::chrono::milliseconds(1000));
                }

                acceptRetryTimer.expires_after(acceptRetryDelay);
                acceptRetryTimer.async_wait(
                    [this](const boost::system::error_code& waitError) {
                        if (!waitError) {
                            acceptNext();
                        }
                    }
                );
                return;
            }

            acceptNext();
        }
    );
}

void TcpServer::scheduleMaintenance() {
    if (stopping.load()) {
        return;
    }

    maintenanceTimer.expires_after(config.maintenanceInterval);
    maintenanceTimer.async_wait(
        [this](const boost::system::error_code& error) {
            if (error || stopping.load()) {
                return;
            }

            try {
                skipExpiredTurns();
                closeIdleClients();
                expireDisconnectedPlayers();
            }
            catch (const std::exception& exception) {
                bingo::logging::Logger::error(
                    "Server maintenance error: ", exception.what()
                );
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
        acceptRetryTimer.cancel();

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

        bingo::logging::Logger::info("Shutting down BINGO server.");
    });
}

} // namespace bingo::server
