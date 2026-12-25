#include "ClientInput.h"
#include "ClientReceiver.h"
#include "ClientState.h"
#include "bingo/network/TcpConnection.h"
#include "bingo/platform/TerminalInput.h"
#include "bingo/protocol/Message.h"
#include <boost/asio.hpp>
#include <charconv>
#include <chrono>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

int main(int argc, char* argv[]) {
    boost::asio::io_context ioContext;
    auto connection =
        std::make_shared<bingo::network::TcpConnection>(ioContext);
    using IoWork = boost::asio::executor_work_guard<
        boost::asio::io_context::executor_type>;
    std::optional<IoWork> ioWork;
    std::thread ioThread;
    bool asyncStarted = false;

    auto messageQueueOwner = std::make_shared<ClientMessageQueue>();
    auto& messageQueue = *messageQueueOwner;

    std::thread inputThread;
    std::shared_ptr<ClientReceiveLoop> receiver;

    auto stopNetworking = [&]() {
        if (asyncStarted && ioThread.joinable()) {
            auto closePromise = std::make_shared<
                std::promise<boost::system::error_code>>();
            auto closeFuture = closePromise->get_future();
            const auto requestError = connection->asyncClose(
                [closePromise](const boost::system::error_code& error) {
                    closePromise->set_value(error);
                });

            if (requestError) {
                // TcpConnection reports immediate mode/ownership errors by
                // invoking the handler synchronously and posting no close work.
                std::cerr << "Connection close completed with an error: "
                          << requestError.message() << '\n';
            } else {
                if (closeFuture.wait_for(std::chrono::seconds(5)) !=
                    std::future_status::ready) {
                    std::cerr << "Connection close is taking longer than expected; "
                                 "keeping the I/O worker alive until cancellation completes.\n";
                }

                // asyncClose completion follows the canceled receive
                // callback. Keep io_context running until the receive loop
                // has processed cancellation and stopped scheduling reads.
                const auto closeError = closeFuture.get();
                if (closeError) {
                    std::cerr << "Connection close completed with an error: "
                              << closeError.message() << '\n';
                }
            }

            ioWork.reset();
            ioThread.join();
        }
    };

    try {

        std::string playerName;

        std::cout << "Enter your player name: ";
        std::getline(std::cin, playerName);

        if (playerName.empty()) {
            throw std::runtime_error("Player name cannot be empty");
        }

        if (playerName.size() >
            bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
            std::cerr << "Player name cannot exceed "
                      << bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH
                      << " characters.\n";
            return 1;
        }

        std::cout << "\nConnecting to BINGO Server...\n";


        std::string serverAddress;

        if (argc > 2) {
            std::cerr << "Usage: bingo_client [SERVER_IP]\n";
            return 1;
        }

        if (argc == 2) {
            serverAddress = argv[1];
        }
        else {
            std::cout << "\nEnter BINGO Server IP address";
            std::cout << " (press Enter for localhost): ";

            std::getline(std::cin, serverAddress);

            if (serverAddress.empty()) {
                serverAddress = "127.0.0.1";
            }
        }

        std::cout << "\nConnecting to BINGO Server at "
                  << serverAddress << ":4000...\n";

        ioWork.emplace(boost::asio::make_work_guard(ioContext));
        ioThread = std::thread([&ioContext]() { ioContext.run(); });
        asyncStarted = true;

        auto connectPromise = std::make_shared<
            std::promise<boost::system::error_code>>();
        auto connectFuture = connectPromise->get_future();
        connection->asyncConnect(serverAddress, 4000,
            [connectPromise](const boost::system::error_code& error) {
                connectPromise->set_value(error);
            });
        if (connectFuture.wait_for(std::chrono::seconds(15)) !=
            std::future_status::ready) {
            throw std::runtime_error("Timed out connecting to BINGO Server");
        }
        const auto connectError = connectFuture.get();
        if (connectError) {
            throw boost::system::system_error(connectError);
        }

        std::cout << "Connected to BINGO Server!\n";

        bingo::protocol::Message connectMessage;

        connectMessage.type =
            bingo::protocol::MessageType::CONNECT;

        connectMessage.requestId = 1;
        connectMessage.payload = {
            {"player_name", playerName}
        };

        auto sendAsyncAndWait = [&connection](
            const bingo::protocol::Message& message) {
            auto promise = std::make_shared<
                std::promise<boost::system::error_code>>();
            auto future = promise->get_future();
            connection->asyncSendMessage(message,
                [promise](const boost::system::error_code& error) {
                    promise->set_value(error);
                });
            if (future.wait_for(std::chrono::seconds(10)) !=
                std::future_status::ready) {
                throw std::runtime_error("Timed out sending message");
            }
            const auto error = future.get();
            if (error) throw boost::system::system_error(error);
        };

        sendAsyncAndWait(connectMessage);

        std::cout << "CONNECT message sent successfully!\n";
        std::cout << "\nWaiting for server response...\n";

        receiver = makeClientReceiveLoop(
            connection, messageQueueOwner);
        startClientReceiveLoop(receiver);

        const auto connectResponse = waitForResponse(messageQueue, 1);

        if (connectResponse.type !=
            bingo::protocol::MessageType::CONNECTED) {
            throw std::runtime_error(
                "Server did not send CONNECTED response"
            );
        }

        const std::uint64_t playerId =
            connectResponse.payload.at("player_id")
                .get<std::uint64_t>();

        std::cout << "\nSuccessfully connected to BINGO Server!\n";
        std::cout << "Player ID: " << playerId << '\n';
        std::cout << "Player name: "
                  << connectResponse.payload.at("player_name")
                         .get<std::string>()
                  << '\n';

        std::uint64_t requestId = 2;
        bool inRoom = false;
        std::uint64_t currentRoomId = 0;
        bool running = true;

        // ==========================================
        // ROOM MENU
        // ==========================================

    ROOM_MENU:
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

            sendAsyncAndWait(request);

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

        // ==========================================
        // GAME AND REMATCH LOOP
        // ==========================================

        while (running) {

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

                sendAsyncAndWait(moveRequest);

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

                goto ROOM_MENU;
            }

            if (!running) {
                break;
            }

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
                goto ROOM_MENU;
            }

            if (!running) {
                break;
            }

            // ======================================
            // REMATCH MENU
            // ======================================

            std::cout << "\n========== GAME FINISHED ==========\n";
            std::cout << "1. Rematch\n";
            std::cout << "2. Exit\n";
            std::cout << "===================================\n";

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
                    goto ROOM_MENU;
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

                std::cout << "\nInvalid input. Disconnecting.\n";
                running = false;
                break;
            }

            if (choice == 2) {
                running = false;
                break;
            }

            if (choice != 1) {
                std::cout << "\nInvalid menu choice. Disconnecting.\n";
                running = false;
                break;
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

            sendAsyncAndWait(rematchRequest);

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
                    goto ROOM_MENU;
                }

                std::cout << "\nRematch failed: "
                          << rematchResponse.payload.at("message")
                                 .get<std::string>()
                          << '\n';

                running = false;
                break;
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
                std::unique_lock<std::mutex> lock(
                    messageQueue.mutex
                );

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
                    inRoom = false;
                    currentRoomId = 0;

                    std::cout
                        << "\nOpponent left while waiting for a rematch. Returning to the room menu.\n";
                }
                else if (messageQueue.stopped) {
                    running = false;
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
                    goto ROOM_MENU;
                }
            }

            // If the next game started, the outer loop creates
            // a fresh keyboard thread and starts the new game.
        }

        // ==========================================
        // CLIENT SHUTDOWN
        // ==========================================

        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            messageQueue.stopped = true;
            messageQueue.inputAvailable = false;
        }

        messageQueue.condition.notify_all();

        stopNetworking();

        std::cout << "\nDisconnected from BINGO Server.\n";
    }
    catch (const std::exception& exception) {
        std::cerr << "Client error: "
                  << exception.what()
                  << '\n';

        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);
            messageQueue.stopped = true;
            messageQueue.inputAvailable = false;
        }

        messageQueue.condition.notify_all();

        stopNetworking();

        if (inputThread.joinable()) {
            inputThread.join();
        }

        return 1;
    }

    return 0;
}
