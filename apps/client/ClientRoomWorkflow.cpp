#include "ClientRoomWorkflow.h"
#include "bingo/protocol/Payloads.h"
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

                if (messageQueue.isOpponentDisconnected()) {
                    messageQueue.acknowledgeOpponentDisconnect();

                    opponentLeft = true;
                }

                if (messageQueue.resumedRoom) {
                    inRoom = true;
                    currentRoomId = messageQueue.currentRoomId;
                    messageQueue.resumedRoom = false;
                }

                if (messageQueue.isGameStarted()) {
                    inRoom = true;
                    currentRoomId = messageQueue.currentRoomId;
                    break;
                }
                if (messageQueue.isStopped()) {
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
                std::cout << "2. Leave room\n";
                std::cout << "3. Disconnect\n";
            }

            std::cout << "=====================================\n";

            auto choiceInput = readMenuInput(
                messageQueue,
                "\nEnter your choice: ",
                true
            );

            // A restored room or game can arrive while the menu is waiting.
            const auto restored = [&] {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);
                return !messageQueue.isStopped() &&
                       (messageQueue.resumedRoom || messageQueue.isGameStarted());
            };
            if (restored()) {
                continue;
            }

            if (!choiceInput.has_value()) {

                {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);

                    if (messageQueue.isOpponentDisconnected()) {
                        messageQueue.acknowledgeOpponentDisconnect();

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

                if (messageQueue.isOpponentDisconnected()) {
                    messageQueue.acknowledgeOpponentDisconnect();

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

            if (inRoom && choice == 3) {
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
    "Enter room ID: ",
    true
);

                if (restored()) {
                    continue;
                }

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

                request.payload =
                    bingo::protocol::JoinRoomRequest{roomId}.toJson();
            }
            else if (inRoom && choice == 1) {
                request.type =
                    bingo::protocol::MessageType::PLAYER_READY;
            }
            else if (inRoom && choice == 2) {
                request.type =
                    bingo::protocol::MessageType::LEAVE_ROOM;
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

                const auto error =
                    bingo::protocol::ErrorResponse::fromJson(
                        response.payload
                    );

                std::cout << "\nRequest failed!\n";
                std::cout << "Reason: "
                          << (error ? error->message
                                    : "Invalid error response")
                          << '\n';

                continue;
            }

            if (response.type ==
                bingo::protocol::MessageType::ROOM_LEFT) {

                inRoom = false;
                currentRoomId = 0;
                {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);
                    messageQueue.setPhase(ClientPhase::Connected);
                }
                std::cout << "\nYou left the room.\n";
                continue;
            }

            if (response.type ==
                bingo::protocol::MessageType::ROOM_CREATED) {

                inRoom = true;
                {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);
                    messageQueue.setPhase(ClientPhase::InRoom);
                }

                std::cout << "\nRoom created successfully!\n";
            }
            else if (response.type ==
                     bingo::protocol::MessageType::ROOM_JOINED) {

                inRoom = true;
                {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);
                    messageQueue.setPhase(ClientPhase::InRoom);
                }

                std::cout << "\nJoined room successfully!\n";
            }
            else if (response.type ==
                     bingo::protocol::MessageType::PLAYER_READY) {

                std::cout << "\nYou are READY!\n";
                std::cout << "Waiting for the other player...\n";

                waitForClientState(messageQueue, [](const auto& state) {
                    return state.isGameStarted() || state.isOpponentDisconnected() ||
                           state.isStopped();
                });

                std::unique_lock<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.isOpponentDisconnected()) {
                    messageQueue.acknowledgeOpponentDisconnect();

                    inRoom = false;
                    currentRoomId = 0;

                    std::cout << "\nOpponent left the room. You can create or join another room.\n";
                }
                else if (messageQueue.isStopped()) {
                    running = false;
                }

                continue;
            }
            else {
                throw std::runtime_error(
                    "Unexpected response from server"
                );
            }

            const auto roomSummary =
                bingo::protocol::RoomSummaryResponse::fromJson(
                    response.payload
                );

            if (!roomSummary) {
                throw std::runtime_error(
                    "Invalid room summary response from server"
                );
            }

            currentRoomId = roomSummary->roomId;

            std::cout << "Room ID: " << currentRoomId << '\n';
            std::cout << "Player count: "
                      << roomSummary->playerCount << " / "
                      << roomSummary->maxPlayers << '\n';
        }


        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);
            if (messageQueue.isStopped()) return RoomWorkflowResult::ConnectionStopped;
            if (messageQueue.isGameStarted()) return RoomWorkflowResult::StartGame;
        }
        return RoomWorkflowResult::Exit;
}
