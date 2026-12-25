#include "ClientGameWorkflow.h"
#include "ClientInput.h"
#include "ClientRequests.h"
#include "bingo/platform/TerminalInput.h"
#include <charconv>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <functional>

GameWorkflowResult runGameWorkflow(ClientSession& session) {
    auto& messageQueue = *session.messages;
    const auto& connection = session.connection;
    auto& requestId = session.nextRequestId;
    auto& playerId = session.playerId;
    auto& inRoom = session.inRoom;
    auto& currentRoomId = session.roomId;
    auto& running = session.running;
    auto& inputThread = session.inputThread;
            // Start a new keyboard input thread for this game.
            inputThread = std::thread(
                receiveKeyboardInput,
                std::ref(messageQueue),
                playerId
            );

            // ======================================
            // INDIVIDUAL GAME LOOP
            // ======================================

            while (running) {
                std::string input;
                std::uint64_t previousStateVersion = 0;

                {
                    std::unique_lock<std::mutex> lock(
                        messageQueue.mutex
                    );

                    messageQueue.condition.wait(lock, [&]() {
                        return messageQueue.inputAvailable ||
                               messageQueue.gameOver ||
                               messageQueue.stopped;
                    });

                    if (messageQueue.stopped) {
                        if (!messageQueue.inputError.empty()) {
                            throw std::runtime_error(
                                "Terminal input failed: " +
                                messageQueue.inputError
                            );
                        }

                        running = false;
                        break;
                    }

                    if (messageQueue.gameOver) {
                        break;
                    }

                    input = std::move(messageQueue.inputValue);
                    messageQueue.inputValue.clear();
                    messageQueue.inputAvailable = false;

                    if (messageQueue.currentPlayerId != playerId ||
                        messageQueue.movePending) {
                        messageQueue.condition.notify_all();
                        continue;
                    }

                    // Reserve this turn while the move is being processed.
                    messageQueue.movePending = true;
                    previousStateVersion = messageQueue.stateVersion;
                }

                messageQueue.condition.notify_all();

                int number = 0;

                const char* begin = input.data();
                const char* end = begin + input.size();

                const auto conversion = std::from_chars(
                    begin,
                    end,
                    number
                );

                if (input.empty() ||
                    conversion.ec != std::errc{} ||
                    conversion.ptr != end ||
                    number < 1 ||
                    number > 25) {

                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.movePending = false;
                    }

                    messageQueue.condition.notify_all();

                    std::lock_guard<std::mutex> outputLock(
                        bingo::platform::TerminalInput::outputMutex()
                    );

                    std::cout
                        << "\nInvalid input. Enter a number between 1 and 25.\n";

                    continue;
                }

                bingo::protocol::Message moveRequest;

                moveRequest.type =
                    bingo::protocol::MessageType::MAKE_MOVE;

                moveRequest.requestId = requestId++;
                moveRequest.payload = {
                    {"number", number}
                };

                sendAsyncAndWait(connection, moveRequest);

                {
                    std::lock_guard<std::mutex> outputLock(
                        bingo::platform::TerminalInput::outputMutex()
                    );

                    std::cout
                        << "\nMove sent to server. Waiting for validation...\n";
                }

                const auto moveResponse = waitForResponse(
                    messageQueue,
                    moveRequest.requestId
                );

                if (moveResponse.type ==
                    bingo::protocol::MessageType::ERROR_MESSAGE) {

                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.movePending = false;
                    }

                    messageQueue.condition.notify_all();

                    std::lock_guard<std::mutex> outputLock(
                        bingo::platform::TerminalInput::outputMutex()
                    );

                    std::cout << "\nMove rejected!\n";
                    std::cout << "Reason: "
                              << moveResponse.payload.at("message")
                                     .get<std::string>()
                              << '\n';

                    continue;
                }

                if (moveResponse.type !=
                    bingo::protocol::MessageType::MOVE_RESULT) {
                    throw std::runtime_error(
                        "Unexpected response to MAKE_MOVE"
                    );
                }

                {
                    std::lock_guard<std::mutex> outputLock(
                        bingo::platform::TerminalInput::outputMutex()
                    );

                    std::cout << "\nMove accepted!\n";
                    std::cout << "Number called: "
                              << moveResponse.payload.at("called_number")
                                     .get<int>()
                              << '\n';
                }

                // Wait for the corresponding GAME_STATE update.
                {
                    std::unique_lock<std::mutex> lock(
                        messageQueue.mutex
                    );

                    messageQueue.condition.wait(lock, [&]() {
                        return messageQueue.stateVersion >
                                   previousStateVersion ||
                               messageQueue.gameOver ||
                               messageQueue.stopped;
                    });

                    messageQueue.movePending = false;

                    if (messageQueue.stopped) {
                        running = false;
                    }

                    if (messageQueue.gameOver) {
                        break;
                    }
                }

                messageQueue.condition.notify_all();
            }

            // ======================================
            // END OF INDIVIDUAL GAME
            // ======================================

            if (inputThread.joinable()) {
                inputThread.join();
            }

            bool opponentLeftDuringGame = false;

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.opponentDisconnected) {
                    messageQueue.opponentDisconnected = false;
                    messageQueue.gameStarted = false;
                    messageQueue.gameOver = false;
                    messageQueue.gameOverMessageReceived = false;
                    messageQueue.movePending = false;
                    messageQueue.inputAvailable = false;
                    messageQueue.inputValue.clear();
                    messageQueue.inputError.clear();

                    opponentLeftDuringGame = true;
                }
            }

            if (opponentLeftDuringGame) {
                inRoom = false;
                currentRoomId = 0;

                std::cout
                    << "\nOpponent left the game. You can create or join another room.\n";

                return GameWorkflowResult::ReturnToRoom;
            }

            if (!running) return GameWorkflowResult::Exit;

            // Wait until the GAME_OVER notification is processed.
            {
                std::unique_lock<std::mutex> lock(
                    messageQueue.mutex
                );

                messageQueue.condition.wait(lock, [&]() {
                    return messageQueue.gameOverMessageReceived ||
                           messageQueue.opponentDisconnected ||
                           messageQueue.stopped;
                });

                if (messageQueue.opponentDisconnected) {
                    messageQueue.opponentDisconnected = false;
                    messageQueue.gameStarted = false;
                    messageQueue.gameOver = false;
                    messageQueue.gameOverMessageReceived = false;
                    messageQueue.movePending = false;
                    messageQueue.inputAvailable = false;
                    messageQueue.inputValue.clear();
                    messageQueue.inputError.clear();

                    inRoom = false;
                    currentRoomId = 0;

                    std::cout
                        << "\nOpponent left after the game. Returning to the room menu.\n";
                }
                else if (messageQueue.stopped) {
                    running = false;
                }
            }

            if (running && currentRoomId == 0) {
                return GameWorkflowResult::ReturnToRoom;
            }

            if (!running) return GameWorkflowResult::Exit;

            return GameWorkflowResult::ShowRematch;
}
