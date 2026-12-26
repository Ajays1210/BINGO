#include "ClientRematchWorkflow.h"
#include "ClientInput.h"
#include "ClientRequests.h"
#include <charconv>
#include <iostream>
#include <mutex>
#include <stdexcept>

RematchWorkflowResult runRematchWorkflow(ClientSession& session) {
    auto& messageQueue = *session.messages;
    const auto& connection = session.connection;
    auto& requestId = session.nextRequestId;
    auto& inRoom = session.inRoom;
    auto& currentRoomId = session.roomId;
    auto& running = session.running;
            // ======================================
            // REMATCH MENU
            // ======================================

            std::cout << "\n========== GAME FINISHED ==========\n";
            std::cout << "1. Rematch\n";
            std::cout << "2. Exit\n";
            std::cout << "===================================\n";

            int choice = 0;

            // Ask again after a typo instead of dropping the connection.
            while (true) {
                auto choiceInput = readMenuInput(
                    messageQueue,
                    "Enter your choice: "
                );

                if (!choiceInput.has_value()) {
                    bool opponentLeftDuringRematchMenu = false;

                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);

                        if (messageQueue.opponentDisconnected) {
                            messageQueue.opponentDisconnected = false;
                            messageQueue.gameStarted = false;
                            messageQueue.gameOver = false;
                            messageQueue.gameOverMessageReceived = false;
                            opponentLeftDuringRematchMenu = true;
                        }
                    }

                    if (opponentLeftDuringRematchMenu) {
                        inRoom = false;
                        currentRoomId = 0;
                        std::cout
                            << "\nOpponent left. Returning to the room menu.\n";
                        return RematchWorkflowResult::ReturnToRoom;
                    }

                    running = false;
                    return RematchWorkflowResult::Exit;
                }

                const char* choiceBegin = choiceInput->data();
                const char* choiceEnd = choiceBegin + choiceInput->size();

                const auto choiceConversion = std::from_chars(
                    choiceBegin,
                    choiceEnd,
                    choice
                );

                if (!choiceInput->empty() &&
                    choiceConversion.ec == std::errc{} &&
                    choiceConversion.ptr == choiceEnd &&
                    (choice == 1 || choice == 2)) {
                    break;
                }

                std::cout << "\nInvalid choice. Enter 1 or 2.\n";
            }

            if (choice == 2) {
                running = false;
                return RematchWorkflowResult::Exit;
            }

            // Reset game state before requesting a rematch.
            {
                std::lock_guard<std::mutex> lock(
                    messageQueue.mutex
                );

                messageQueue.gameStarted = false;
                messageQueue.gameOver = false;
                messageQueue.gameOverMessageReceived = false;

                messageQueue.movePending = false;
                messageQueue.inputAvailable = false;

                messageQueue.inputValue.clear();
                messageQueue.inputError.clear();
            }

            // Send REMATCH request to the server.
            bingo::protocol::Message rematchRequest;

            rematchRequest.type =
                bingo::protocol::MessageType::REMATCH;

            rematchRequest.requestId = requestId++;

            rematchRequest.payload = {
                {"room_id", currentRoomId}
            };

            sendAsyncAndWait(connection, rematchRequest);

            std::cout << "\nRematch request sent!\n";
            std::cout << "Waiting for the other player...\n";

            const auto rematchResponse = waitForResponse(
                messageQueue,
                rematchRequest.requestId
            );

            if (rematchResponse.type ==
                bingo::protocol::MessageType::ERROR_MESSAGE) {

                bool opponentLeftDuringRematch = false;

                {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);

                    if (messageQueue.opponentDisconnected) {
                        messageQueue.opponentDisconnected = false;
                        messageQueue.gameStarted = false;
                        messageQueue.gameOver = false;
                        messageQueue.gameOverMessageReceived = false;
                        opponentLeftDuringRematch = true;
                    }
                }

                if (opponentLeftDuringRematch) {
                    inRoom = false;
                    currentRoomId = 0;
                    std::cout
                        << "\nOpponent left. Returning to the room menu.\n";
                    return RematchWorkflowResult::ReturnToRoom;
                }

                std::cout << "\nRematch failed: "
                          << rematchResponse.payload.at("message")
                                 .get<std::string>()
                          << '\n';

                running = false;
                return RematchWorkflowResult::Exit;
            }

            if (rematchResponse.type !=
                bingo::protocol::MessageType::REMATCH) {

                throw std::runtime_error(
                    "Unexpected response to REMATCH request"
                );
            }

            const std::string rematchStatus =
                rematchResponse.payload.at("status")
                    .get<std::string>();

            if (rematchStatus == "waiting") {
                std::cout
                    << "\nYour rematch request was accepted.\n";

                std::cout
                    << "Waiting for the other player to agree...\n";
            }
            else if (rematchStatus == "started") {
                std::cout << "\nBoth players agreed!\n";
            }
            else {
                throw std::runtime_error(
                    "Unknown rematch status received"
                );
            }

            // Wait for the server to start the next game.
            {
                waitForClientState(messageQueue, [](const auto& state) {
                    return state.gameStarted || state.opponentDisconnected ||
                           state.stopped;
                });
                std::unique_lock<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.opponentDisconnected) {
                    messageQueue.opponentDisconnected = false;
                    messageQueue.gameStarted = false;
                    messageQueue.gameOver = false;
                    messageQueue.gameOverMessageReceived = false;
                    inRoom = false;
                    currentRoomId = 0;

                    std::cout
                        << "\nOpponent left while waiting for a rematch. Returning to the room menu.\n";
                }
                else if (messageQueue.stopped) {
                    running = false;
                    return RematchWorkflowResult::ConnectionStopped;
                }
            }

            if (running) {
                bool disconnected = false;
                {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);
                    disconnected = !messageQueue.gameStarted &&
                                   currentRoomId == 0;
                }
                if (disconnected) {
                    return RematchWorkflowResult::ReturnToRoom;
                }
            }

            // If the next game started, the outer loop creates
            // a fresh keyboard thread and starts the new game.

            return RematchWorkflowResult::StartGame;
}
