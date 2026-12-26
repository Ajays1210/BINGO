#include "ClientShutdown.h"

#include <chrono>
#include <future>
#include <iostream>
#include <memory>

void stopClientNetworking(ClientConnection& clientConnection) {
    if (clientConnection.asyncStarted &&
        clientConnection.ioThread.joinable()) {

        auto closePromise = std::make_shared<
            std::promise<boost::system::error_code>>();

        auto closeFuture = closePromise->get_future();

        const auto requestError =
            clientConnection.tcpConnection->asyncClose(
                [closePromise](
                    const boost::system::error_code& error
                ) {
                    closePromise->set_value(error);
                }
            );

        if (requestError) {
            std::cerr << "Connection close completed with an error: "
                      << requestError.message() << '\n';
        } else {
            if (closeFuture.wait_for(std::chrono::seconds(5)) !=
                std::future_status::ready) {

                std::cerr
                    << "Connection close is taking longer than expected; "
                    << "keeping the I/O worker alive until cancellation "
                    << "completes.\n";
                }

            const auto closeError = closeFuture.get();

            if (closeError) {
                std::cerr << "Connection close completed with an error: "
                          << closeError.message() << '\n';
            }
        }

        // The signal_set has an outstanding asynchronous wait.
        // Stop the I/O context so its worker can exit.
        clientConnection.ioWork.reset();
        clientConnection.ioContext.stop();

        clientConnection.ioThread.join();

        clientConnection.asyncStarted = false;
        }
}