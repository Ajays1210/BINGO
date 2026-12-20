
#include "bingo/network/TcpConnection.h"
#include "bingo/platform/TerminalInput.h"
#include "bingo/protocol/Message.h"

#include <boost/asio.hpp>

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

struct ClientMessageQueue {
    std::deque<bingo::protocol::Message> messages;

    std::mutex mutex;
    std::condition_variable condition;

    bool gameStarted = false;
    bool gameOver = false;
    bool gameOverMessageReceived = false;
    bool opponentDisconnected = false;
    bool stopped = false;

    bool movePending = false;
    bool inputAvailable = false;

    std::string inputValue;
    std::string inputError;

    std::uint64_t currentPlayerId = 0;
    std::uint64_t stateVersion = 0;
};

void displayBoard(
    const nlohmann::json& board,
    const nlohmann::json& history
) {
    if (!board.is_array() || board.size() != 5) {
        throw std::runtime_error("Invalid BINGO board received");
    }

    std::set<int> calledNumbers;

    for (const auto& number : history) {
        calledNumbers.insert(number.get<int>());
    }

    std::cout << "\n========== YOUR BINGO BOARD ==========\n\n";
    std::cout << "       B      I      N      G      O\n";
    std::cout << "     -----------------------------------\n";

    for (std::size_t row = 0; row < 5; ++row) {
        if (!board.at(row).is_array() ||
            board.at(row).size() != 5) {
            throw std::runtime_error("Invalid BINGO board row");
        }

        std::cout << "  " << row + 1 << "  |";

        for (std::size_t column = 0; column < 5; ++column) {
            const int number =
                board.at(row).at(column).get<int>();

            if (calledNumbers.find(number) != calledNumbers.end()) {
                std::cout << " [" << std::setw(2) << number << "] ";
            }
            else {
                std::cout << "  " << std::setw(2) << number << "  ";
            }

            std::cout << "|";
        }

        std::cout << '\n';
        std::cout << "     -----------------------------------\n";
    }

    std::cout << "\nNumbers called: ";

    if (calledNumbers.empty()) {
        std::cout << "None";
    }
    else {
        for (int number : calledNumbers) {
            std::cout << number << " ";
        }
    }

    std::cout << "\n\n======================================\n";
}

void receiveMessages(
    bingo::network::TcpConnection& connection,
    ClientMessageQueue& messageQueue
) {
    try {
        while (true) {
            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.stopped) {
                    break;
                }
            }

            auto message = connection.receiveMessage();

            if (message.requestId == 0) {

                if (message.type ==
                    bingo::protocol::MessageType::PLAYER_READY) {

                    std::lock_guard<std::mutex> outputLock(
                    bingo::platform::TerminalInput::outputMutex()
                    );

                    std::cout << "\nPlayer "
                              << message.payload.at("player_name")
                                     .get<std::string>()
                              << " is ready!\n";
                }

                else if (message.type ==
                         bingo::protocol::MessageType::GAME_START) {

                    const std::uint64_t currentPlayerId =
                        message.payload.at("current_player_id")
                            .get<std::uint64_t>();

                    {
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout << "\n=====================================\n";
                        std::cout << "          BINGO GAME STARTED!\n";
                        std::cout << "=====================================\n";

                        const auto& players =
                            message.payload.at("players");

                        std::cout << "\nPlayers:\n";

                        for (const auto& player : players) {
                            std::cout << "Player "
                                      << player.at("player_id")
                                             .get<std::uint64_t>()
                                      << ": "
                                      << player.at("player_name")
                                             .get<std::string>()
                                      << '\n';
                        }

                        const std::uint64_t yourPlayerId =
                            message.payload.at("player_id")
                                .get<std::uint64_t>();

                        std::cout << "\nYour Player ID: "
                                  << yourPlayerId << '\n';

                        std::cout << "First turn belongs to Player "
                                  << currentPlayerId << ".\n";

                        if (yourPlayerId == currentPlayerId) {
                            std::cout << "You get the first turn!\n";
                        }
                        else {
                            std::cout << "Waiting for the other player's turn.\n";
                        }

                        displayBoard(
                            message.payload.at("board"),
                            nlohmann::json::array()
                        );

                        std::cout << "\nYour board is ready!\n";
                        std::cout << "=====================================\n";
                        std::cout.flush();
                    }

                    // Enable the game input only after the complete screen is printed.
                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.currentPlayerId = currentPlayerId;

                        messageQueue.gameStarted = true;
                        messageQueue.gameOver = false;
                        messageQueue.gameOverMessageReceived = false;
                        messageQueue.opponentDisconnected = false;

                        messageQueue.movePending = false;
                        messageQueue.inputAvailable = false;

                        messageQueue.inputValue.clear();
                        messageQueue.inputError.clear();

                        ++messageQueue.stateVersion;
                    }

                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
         bingo::protocol::MessageType::GAME_STATE) {

                    const std::uint64_t callerPlayerId =
                        message.payload.at("caller_player_id")
                            .get<std::uint64_t>();

                    const int calledNumber =
                        message.payload.at("called_number")
                            .get<int>();

                    const std::uint64_t nextPlayerId =
                        message.payload.at("next_player_id")
                            .get<std::uint64_t>();

                    const std::size_t completedLines =
                        message.payload.at("completed_lines")
                            .get<std::size_t>();

                    const bool gameOver =
                        message.payload.at("game_over")
                            .get<bool>();

                    // Print the complete game state before enabling the next turn.
                    {
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout << "\n=====================================\n";
                        std::cout << "          GAME STATE UPDATED\n";
                        std::cout << "=====================================\n";

                        std::cout << "Player "
                                  << callerPlayerId
                                  << " called number "
                                  << calledNumber << ".\n";

                        std::cout << "Your completed lines: "
                                  << completedLines << " / 5\n";

                        displayBoard(
                            message.payload.at("board"),
                            message.payload.at("number_history")
                        );

                        if (!gameOver) {
                            std::cout << "Next turn: Player "
                                      << nextPlayerId << ".\n";
                        }

                        std::cout << "=====================================\n";
                        std::cout.flush();
                    }

                    // Update shared state only after printing is complete.
                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.currentPlayerId = nextPlayerId;
                        messageQueue.gameOver = gameOver;

                        ++messageQueue.stateVersion;
                    }

                    messageQueue.condition.notify_all();
         }

                else if (message.type ==
         bingo::protocol::MessageType::GAME_OVER) {

                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        // Stop accepting game input immediately.
                        messageQueue.gameOver = true;

                        ++messageQueue.stateVersion;
                    }

                    const bool tie =
                        message.payload.at("tie").get<bool>();

                    {
                        // Print the complete GAME OVER screen first.
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout << "\n=====================================\n";
                        std::cout << "              GAME OVER\n";
                        std::cout << "=====================================\n";

                        if (tie) {
                            std::cout << "The game ended in a TIE!\n";
                        }
                        else if (!message.payload.at("winner_id").is_null()) {
                            const std::uint64_t winnerId =
                                message.payload.at("winner_id")
                                    .get<std::uint64_t>();

                            std::cout << "Congratulations!\n";
                            std::cout << "Player "
                                      << winnerId
                                      << " wins the game!\n";
                        }

                        std::cout << "=====================================\n";
                        std::cout.flush();
                    }

                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        // Notify the main thread only after printing is complete.
                        messageQueue.gameOverMessageReceived = true;
                    }

                    messageQueue.condition.notify_all();
                }


                else if (message.type ==
                         bingo::protocol::MessageType::PLAYER_DISCONNECTED) {

                    // Step 1: Print the complete disconnection screen first.
                    {
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout << "\n=====================================\n";
                        std::cout << "       OPPONENT DISCONNECTED\n";
                        std::cout << "=====================================\n";

                        if (message.payload.contains("message") &&
                            message.payload.at("message").is_string()) {

                            std::cout << message.payload.at("message")
                                             .get<std::string>() << '\n';
                            }
                        else {
                            std::cout << "The other player disconnected.\n";
                        }

                        std::cout << "The game session has ended.\n";
                        std::cout << "=====================================\n";

                        std::cout.flush();
                    }

                    // Step 2: Update shared state after printing is complete.
                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.opponentDisconnected = true;
                        messageQueue.gameOver = true;

                        ++messageQueue.stateVersion;
                    }

                    // Step 3: Wake up the main thread.
                    messageQueue.condition.notify_all();
                         }

                else if (message.type ==
                         bingo::protocol::MessageType::REMATCH) {

                    const std::string status =
                        message.payload.at("status")
                            .get<std::string>();

                    std::lock_guard<std::mutex> outputLock(
                        bingo::platform::TerminalInput::outputMutex()
                    );

                    if (status == "waiting") {
                        std::cout
                            << "\nA rematch has been requested!\n";
                    }
                }

                continue;
            }

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                messageQueue.messages.push_back(std::move(message));
            }

            messageQueue.condition.notify_all();
        }
    }
    catch (const std::exception& exception) {
        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            if (!messageQueue.stopped) {
                std::lock_guard<std::mutex> outputLock(
                    bingo::platform::TerminalInput::outputMutex()
                );

                std::cerr << "\nConnection receiver stopped: "
                          << exception.what() << '\n';
            }

            messageQueue.stopped = true;
        }

        messageQueue.condition.notify_all();
        return;
    }

    {
        std::lock_guard<std::mutex> lock(messageQueue.mutex);
        messageQueue.stopped = true;
    }

    messageQueue.condition.notify_all();
}

bingo::protocol::Message waitForResponse(
    ClientMessageQueue& messageQueue,
    std::uint64_t requestId
) {
    std::unique_lock<std::mutex> lock(messageQueue.mutex);

    messageQueue.condition.wait(lock, [&]() {
        for (const auto& message : messageQueue.messages) {
            if (message.requestId == requestId) {
                return true;
            }
        }

        return messageQueue.stopped ||
               messageQueue.opponentDisconnected;
    });

    for (auto it = messageQueue.messages.begin();
         it != messageQueue.messages.end();
         ++it) {

        if (it->requestId == requestId) {
            auto response = std::move(*it);
            messageQueue.messages.erase(it);
            return response;
        }
    }

    // Return an ERROR response when the connection or room session ends.
    bingo::protocol::Message disconnectedResponse;

    disconnectedResponse.type =
        bingo::protocol::MessageType::ERROR_MESSAGE;

    disconnectedResponse.requestId = requestId;

    if (messageQueue.opponentDisconnected) {
        disconnectedResponse.payload = {
            {"message", "Your opponent disconnected"}
        };
    }
    else {
        disconnectedResponse.payload = {
            {"message", "Connection to BINGO Server was lost"}
        };
    }

    return disconnectedResponse;
}


std::optional<std::string> readMenuInput(
    ClientMessageQueue& messageQueue,
    const std::string& prompt
) {
    bingo::platform::TerminalInput terminalInput;

    return terminalInput.readLine(
        prompt,
        [&]() {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            if (messageQueue.stopped ||
                messageQueue.opponentDisconnected) {
                return bingo::platform::InputState::STOP;
            }

            return bingo::platform::InputState::ENABLED;
        }
    );
}

void receiveKeyboardInput(
    ClientMessageQueue& messageQueue,
    std::uint64_t playerId
) {
    try {
        bingo::platform::TerminalInput terminalInput;

        while (true) {
            const auto input = terminalInput.readLine(
                "\nEnter a number between 1 and 25: ",
                [&]() {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);

                    if (messageQueue.stopped ||
                        messageQueue.gameOver) {
                        return bingo::platform::InputState::STOP;
                    }

                    if (!messageQueue.gameStarted ||
                        messageQueue.currentPlayerId != playerId ||
                        messageQueue.movePending ||
                        messageQueue.inputAvailable) {
                        return bingo::platform::InputState::DISABLED;
                    }

                    return bingo::platform::InputState::ENABLED;
                }
            );

            if (!input.has_value()) {
                break;
            }

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.stopped ||
                    messageQueue.gameOver) {
                    break;
                }

                if (messageQueue.currentPlayerId != playerId ||
                    messageQueue.movePending ||
                    messageQueue.inputAvailable) {
                    continue;
                }

                messageQueue.inputValue = *input;
                messageQueue.inputAvailable = true;
            }

            messageQueue.condition.notify_all();
        }
    }
    catch (const std::exception& exception) {
        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            messageQueue.inputError = exception.what();
            messageQueue.stopped = true;
        }

        messageQueue.condition.notify_all();
    }
}

int main(int argc, char* argv[]) {
    boost::asio::io_context ioContext;
    bingo::network::TcpConnection connection(ioContext);

    ClientMessageQueue messageQueue;

    std::thread receiverThread;
    std::thread inputThread;

    try {

        std::string playerName;

        std::cout << "Enter your player name: ";
        std::getline(std::cin, playerName);

        if (playerName.empty()) {
            throw std::runtime_error("Player name cannot be empty");
        }

        if (playerName.size() >
            bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
            throw std::runtime_error("Player name exceeds maximum length");
            }

        if (playerName.size() > bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
            std::cerr << "Player name cannot exceed 20 characters.\n";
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

        connection.connect(serverAddress, 4000);

        std::cout << "Connected to BINGO Server!\n";

        bingo::protocol::Message connectMessage;

        connectMessage.type =
            bingo::protocol::MessageType::CONNECT;

        connectMessage.requestId = 1;
        connectMessage.payload = {
            {"player_name", playerName}
        };

        connection.sendMessage(connectMessage);

        std::cout << "CONNECT message sent successfully!\n";
        std::cout << "\nWaiting for server response...\n";

        const auto connectResponse = connection.receiveMessage();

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

        receiverThread = std::thread(
            receiveMessages,
            std::ref(connection),
            std::ref(messageQueue)
        );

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

            connection.sendMessage(request);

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

                connection.sendMessage(moveRequest);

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

            connection.sendMessage(rematchRequest);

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

        connection.close();

        if (receiverThread.joinable()) {
            receiverThread.join();
        }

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

        connection.close();

        if (inputThread.joinable()) {
            inputThread.join();
        }

        if (receiverThread.joinable()) {
            receiverThread.join();
        }

        return 1;
    }

    return 0;
}
