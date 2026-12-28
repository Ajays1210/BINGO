#include "bingo/logging/Logger.h"
#include "bingo/network/Discovery.h"
#include "bingo/network/Port.h"
#include "bingo/server/TcpServer.h"
#include "bingo/server/ServerConfig.h"

#include <boost/asio.hpp>

#include <csignal>
#include <exception>
#include <iostream>
#include <optional>

int main(int argc, char* argv[]) {
    bingo::server::ServerConfig config;

    if (argc > 2 ||
        (argc == 2 && !bingo::network::parsePort(argv[1], config.tcpPort))) {
        std::cerr << "Usage: bingo_server [PORT]\n";
        return 1;
    }

    try {
        boost::asio::io_context ioContext;

        bingo::server::TcpServer server(ioContext, config);

        // Lets clients on the same network find this server.
        std::optional<bingo::network::DiscoveryResponder> discovery;

        try {
            discovery.emplace(ioContext, config.tcpPort, config.discoveryPort);
        }
        catch (const std::exception& exception) {
            bingo::logging::Logger::warning(
                "Server discovery is unavailable: ", exception.what()
            );
        }

        // Listen for Ctrl+C and termination signals.
        boost::asio::signal_set signals(
            ioContext,
            SIGINT,
            SIGTERM
        );

        signals.async_wait(
            [&server, &signals, &discovery](
                const boost::system::error_code& error,
                int signal
            ) {
                if (!error) {
                    bingo::logging::Logger::info(
                        "Received shutdown signal: ", signal
                    );

                    boost::system::error_code ignored;
                    signals.cancel(ignored);
                    if (discovery) {
                        discovery->stop();
                    }
                    server.stop();
                }
            }
        );

        // The server, discovery responder, and signal handler share one
        // asynchronous event loop. No auxiliary server thread is required.
        server.run();
    }
    catch (const std::exception& exception) {
        bingo::logging::Logger::error(
            "Server error: ", exception.what()
        );

        return 1;
    }

    return 0;
}
