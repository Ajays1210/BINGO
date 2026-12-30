#include "ClientConnection.h"
#include "ClientSession.h"
#include "ClientRoomWorkflow.h"
#include "ClientGameWorkflow.h"
#include "ClientRematchWorkflow.h"
#include "ClientShutdown.h"
#include "ClientInput.h"
#include "ClientRequests.h"

#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace {

// Quitting on purpose is not a network drop: leave the room first so the
// opponent is not kept waiting for a reconnection.
void leaveRoomBeforeExit(ClientSession& session) {
    {
        std::lock_guard<std::mutex> lock(session.messages->mutex);
        if (!session.inRoom || session.messages->isStopped()) {
            return;
        }
    }

    try {
        bingo::protocol::Message request;
        request.type = bingo::protocol::MessageType::LEAVE_ROOM;
        request.requestId = session.nextRequestId++;
        sendAsyncAndWait(session.connection, request);
        (void)waitForResponse(*session.messages, request.requestId);
    }
    catch (const std::exception& exception) {
        std::cerr << "Could not leave the room cleanly: "
                  << exception.what() << '\n';
    }
}

} // namespace

int runClientApplication(int argc, char* argv[]) {
    ClientConnection clientConnection;

    auto messageQueueOwner = std::make_shared<ClientMessageQueue>();
    auto& messageQueue = *messageQueueOwner;

    ClientSession session;
    session.messages = messageQueueOwner;

    auto& inputThread = session.inputThread;

    try {
        const auto connectionResult = clientConnection.start(
            argc, argv, messageQueueOwner
        );

        if (!connectionResult.connected) {
            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                messageQueue.stop();
            }

            messageQueue.condition.notify_all();

            stopClientNetworking(clientConnection);

            return connectionResult.exitCode;
        }

        // Taken after start-up, which replaces the socket if an address fails.
        session.connection = clientConnection.connection();

        const std::uint64_t playerId = connectionResult.playerId;

        session.playerId = playerId;

        auto& running = session.running;

        while (running) {
            const auto roomResult = runRoomWorkflow(session);

            if (roomResult == RoomWorkflowResult::Exit) {
                break;
            }

            if (roomResult == RoomWorkflowResult::ConnectionStopped) {
                (void)runGameWorkflow(session);
                break;
            }

            while (running) {
                const auto gameResult = runGameWorkflow(session);

                if (gameResult == GameWorkflowResult::ReturnToRoom) {
                    break;
                }

                if (gameResult != GameWorkflowResult::ShowRematch) {
                    running = false;
                    break;
                }

                const auto rematchResult = runRematchWorkflow(session);

                if (rematchResult == RematchWorkflowResult::ReturnToRoom) {
                    break;
                }

                if (rematchResult != RematchWorkflowResult::StartGame) {
                    running = false;
                    break;
                }
            }
        }

        leaveRoomBeforeExit(session);

        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            messageQueue.stop();
        }

        messageQueue.condition.notify_all();

        stopClientNetworking(clientConnection);

        if (inputThread.joinable()) {
            inputThread.join();
        }

        std::cout << "\nDisconnected from BINGO Server.\n";
    }
    catch (const std::exception& exception) {
        std::cerr << "Client error: "
                  << exception.what()
                  << '\n';

        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            messageQueue.stop();
        }

        messageQueue.condition.notify_all();

        stopClientNetworking(clientConnection);

        if (inputThread.joinable()) {
            inputThread.join();
        }

        return 1;
    }

    return 0;
}