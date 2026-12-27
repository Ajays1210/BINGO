
#include "ClientShutdown.h"

#include <chrono>
#include <future>
#include <iostream>
#include <memory>

void stopClientNetworking(ClientConnection& clientConnection) {
    if (!clientConnection.asyncStarted ||
        !clientConnection.ioThread.joinable()) {
        return;
        }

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

    bool closeTimedOut = false;

    if (requestError) {
        std::cerr << "Connection close request failed: "
                  << requestError.message() << '\n';
    } else {
        const auto closeStatus =
            closeFuture.wait_for(std::chrono::seconds(5));

        if (closeStatus == std::future_status::ready) {
            const auto closeError = closeFuture.get();

            if (closeError) {
                std::cerr << "Connection close completed with an error: "
                          << closeError.message() << '\n';
            }
        } else {
            closeTimedOut = true;

            std::cerr
                << "Connection close timed out after 5 seconds. "
                << "Stopping the I/O context.\n";
        }
    }

    // Release the work guard and stop the I/O context.
    // This also handles an outstanding signal_set asynchronous wait.
    clientConnection.ioWork.reset();
    clientConnection.ioContext.stop();

    // Wait for the I/O worker to exit.
    clientConnection.ioThread.join();

    clientConnection.asyncStarted = false;

    if (closeTimedOut) {
        std::cerr
            << "I/O worker stopped after the shutdown timeout.\n";
    }
}
