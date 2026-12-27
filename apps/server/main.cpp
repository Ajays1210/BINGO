
#include "bingo/network/Discovery.h"
#include "bingo/network/Port.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <csignal>
#include <exception>
#include <iostream>
#include <optional>
#include <thread>

int main(int argc, char* argv[]) {
    std::uint16_t port = 4000;

    if (argc > 2 ||
        (argc == 2 && !bingo::network::parsePort(argv[1], port))) {
        std::cerr << "Usage: bingo_server [PORT]\n";
        return 1;
    }

    try {
        boost::asio::io_context ioContext;

        bingo::server::TcpServer server(ioContext, port);

        // Lets clients on the same network find this server.
        std::optional<bingo::network::DiscoveryResponder> discovery;

        try {
            discovery.emplace(ioContext, port);
        }
        catch (const std::exception& exception) {
            std::cerr << "Server discovery is unavailable: "
                      << exception.what() << '\n';
        }

        // Listen for Ctrl+C and termination signals.
        boost::asio::signal_set signals(
            ioContext,
            SIGINT,
            SIGTERM
        );

        signals.async_wait(
            [&server](
                const boost::system::error_code& error,
                int signal
            ) {
                if (!error) {
                    std::cout << "\nReceived shutdown signal: "
                              << signal << '\n';

                    server.stop();
                }
            }
        );

        // Run the signal handler on a separate thread.
        std::thread signalThread([&ioContext]() {
            ioContext.run();
        });

        try {
            server.run();
        }
        catch (...) {
            ioContext.stop();

            if (signalThread.joinable()) {
                signalThread.join();
            }

            throw;
        }

        // Stop the signal-processing thread.
        ioContext.stop();

        if (signalThread.joinable()) {
            signalThread.join();
        }
    }
    catch (const std::exception& exception) {
        std::cerr << "Server error: "
                  << exception.what()
                  << '\n';

        return 1;
    }

    return 0;
}
