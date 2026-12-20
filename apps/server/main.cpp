
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <csignal>
#include <exception>
#include <iostream>
#include <thread>

int main() {
    try {
        boost::asio::io_context ioContext;

        bingo::server::TcpServer server(ioContext, 4000);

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
