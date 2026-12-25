#include "ClientRoomWorkflow.h"
#include "ClientInput.h"
#include "ClientRequests.h"
#include <charconv>
#include <iostream>
#include <mutex>
#include <stdexcept>

RoomWorkflowResult runRoomWorkflow(ClientSession& session) {
    auto& messageQueue = *session.messages;
    const auto& connection = session.connection;
    auto& requestId = session.nextRequestId;
    auto& inRoom = session.inRoom;
    auto& currentRoomId = session.roomId;
    auto& running = session.running;
        while (running) {
            bool opponentLeft = false;

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.opponentDisconnected) {
                    messageQueue.opponentDisconnected = false;
                    messageQueue.gameStarted = false;
                    messageQueue.gameOver = false;
                    messageQueue.gameOverMessageReceived = false;

                    opponentLeft = true;
                }

                if (messageQueue.gameStarted ||
                    messageQueue.stopped) {
                    break;
                }
            }

            if (opponentLeft) {
                inRoom = false;
                currentRoomId = 0;

                std::cout << "\nReturning to the room menu...\n";
            }

            std::cout << "\n========== BINGO ROOM MENU ==========\n";

            if (!inRoom) {
                std::cout << "1. Create a room\n";
                std::cout << "2. Join a room\n";
                std::cout << "3. Disconnect\n";
            }
            else {
                std::cout << "Room ID: " << currentRoomId << '\n';
                std::cout << "1. Mark yourself Ready\n";
                std::cout << "2. Disconnect\n";
            }

            std::cout << "=====================================\n";

            auto choiceInput = readMenuInput(
                messageQueue,
                "\nEnter your choice: "
            );

            if (!choiceInput.has_value()) {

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

                        opponentLeft = true;
                    }
                }

                if (opponentLeft) {
                    inRoom = false;
                    currentRoomId = 0;

                    std::cout
                        << "\nOpponent left the room. You can create or join another room.\n";

                    continue;
                }

                running = false;
                break;
            }

            int choice = 0;

            const char* choiceBegin = choiceInput->data();
            const char* choiceEnd = choiceBegin + choiceInput->size();

            const auto choiceConversion = std::from_chars(
                choiceBegin,
                choiceEnd,
                choice
            );

            if (choiceInput->empty() ||
                choiceConversion.ec != std::errc{} ||
                choiceConversion.ptr != choiceEnd) {

                std::cout << "\nInvalid input. Please enter a number.\n";
                continue;
                }

            bool disconnectedAfterInput = false;

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.opponentDisconnected) {
                    messageQueue.opponentDisconnected = false;
                    messageQueue.gameStarted = false;
                    messageQueue.gameOver = false;
                    messageQueue.gameOverMessageReceived = false;

                    disconnectedAfterInput = true;
                }
            }

            if (disconnectedAfterInput) {
                inRoom = false;
                currentRoomId = 0;

                std::cout << "\nOpponent left the room. You can create or join another room.\n";
                continue;
            }

            if (!inRoom && choice == 3) {
                running = false;
                break;
            }

            if (inRoom && choice == 2) {
                running = false;
                break;
            }

            bingo::protocol::Message request;
            request.requestId = requestId++;

            if (!inRoom && choice == 1) {
                request.type =
                    bingo::protocol::MessageType::CREATE_ROOM;
            }
            else if (!inRoom && choice == 2) {
                auto roomIdInput = readMenuInput(
    messageQueue,
    "Enter room ID: "
);

                if (!roomIdInput.has_value()) {
                    running = false;
                    break;
                }

                std::uint64_t roomId = 0;

                const char* roomIdBegin = roomIdInput->data();
                const char* roomIdEnd = roomIdBegin + roomIdInput->size();

                const auto roomIdConversion = std::from_chars(
                    roomIdBegin,
                    roomIdEnd,
                    roomId
                );

                if (roomIdInput->empty() ||
                    roomIdConversion.ec != std::errc{} ||
                    roomIdConversion.ptr != roomIdEnd ||
                    roomId == 0) {

                    std::cout << "\nInvalid room ID.\n";
                    continue;
                }

                request.type =
                    bingo::protocol::MessageType::JOIN_ROOM;

                request.payload = {
                    {"room_id", roomId}
                };
            }
            else if (inRoom && choice == 1) {
                request.type =
                    bingo::protocol::MessageType::PLAYER_READY;
            }
            else {
                std::cout << "\nInvalid menu choice.\n";
                continue;
            }

            sendAsyncAndWait(connection, request);

            std::cout << "\nRequest sent to server.\n";
            std::cout << "Waiting for server response...\n";

            const auto response = waitForResponse(
                messageQueue,
                request.requestId
            );

            if (response.type ==
                bingo::protocol::MessageType::ERROR_MESSAGE) {

                std::cout << "\nRequest failed!\n";
                std::cout << "Reason: "
                          << response.payload.at("message")
                                 .get<std::string>()
                          << '\n';

                continue;
            }

            if (response.type ==
                bingo::protocol::MessageType::ROOM_CREATED) {

                inRoom = true;

                currentRoomId =
                    response.payload.at("room_id")
                        .get<std::uint64_t>();

                std::cout << "\nRoom created successfully!\n";
            }
            else if (response.type ==
                     bingo::protocol::MessageType::ROOM_JOINED) {

                inRoom = true;

                currentRoomId =
                    response.payload.at("room_id")
                        .get<std::uint64_t>();

                std::cout << "\nJoined room successfully!\n";
            }
            else if (response.type ==
                     bingo::protocol::MessageType::PLAYER_READY) {

                std::cout << "\nYou are READY!\n";
                std::cout << "Waiting for the other player...\n";

                std::unique_lock<std::mutex> lock(messageQueue.mutex);

                messageQueue.condition.wait(lock, [&]() {
                    return messageQueue.gameStarted ||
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

                    std::cout << "\nOpponent left the room. You can create or join another room.\n";
                }
                else if (messageQueue.stopped) {
                    running = false;
                }

                continue;
            }
            else {
                throw std::runtime_error(
                    "Unexpected response from server"
                );
            }

            std::cout << "Room ID: " << currentRoomId << '\n';

            std::cout << "Player count: "
                      << response.payload.at("player_count")
                             .get<std::size_t>()
                      << " / "
                      << response.payload.at("max_players")
                             .get<std::size_t>()
                      << '\n';
        }


        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);
            if (messageQueue.stopped) return RoomWorkflowResult::ConnectionStopped;
            if (messageQueue.gameStarted) return RoomWorkflowResult::StartGame;
        }
        return RoomWorkflowResult::Exit;
}
