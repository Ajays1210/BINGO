
#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <unordered_set>
#include <vector>

namespace bingo::server {

TcpServer::TcpServer(
    boost::asio::io_context& ioContext,
    std::uint16_t port
)
    : acceptor(
        ioContext,
        boost::asio::ip::tcp::endpoint(
            boost::asio::ip::tcp::v4(),
            port
        )
    ) {
}

std::uint16_t TcpServer::getPort() const {
    return acceptor.local_endpoint().port();
}

void TcpServer::stop() {
    // Prevent multiple shutdown attempts.
    if (stopping.exchange(true)) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "\nShutting down BINGO Server...\n";
    }

    // Stop accepting new connections.
    boost::system::error_code error;
    acceptor.close(error);

    if (error) {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cerr << "Error closing server acceptor: "
                  << error.message() << '\n';
    }

    // Take snapshots while holding the registry locks.
    // Never close sockets while holding these registry locks.
    std::vector<std::shared_ptr<ClientSession>> sessions;
    std::vector<std::shared_ptr<bingo::network::TcpConnection>>
        connections;

    {
        std::lock_guard<std::mutex> lock(playersMutex);

        sessions.reserve(clientSessions.size());

        for (const auto& [playerId, session] : clientSessions) {
            (void)playerId;
            sessions.push_back(session);
        }
    }

    {
        std::lock_guard<std::mutex> lock(activeConnectionsMutex);

        connections.reserve(activeConnections.size());

        for (const auto& connection : activeConnections) {
            connections.push_back(connection);
        }
    }

    // Close registered player connections while holding their send mutex.
    // This prevents shutdown from racing with sendToPlayer().
    std::unordered_set<
        std::shared_ptr<bingo::network::TcpConnection>
    > registeredConnections;

    for (const auto& session : sessions) {
        if (!session || !session->connection) {
            continue;
        }

        registeredConnections.insert(session->connection);

        std::lock_guard<std::mutex> lock(session->sendMutex);
        session->connection->close();
    }

    // Also close connections that have not completed the CONNECT handshake.
    for (const auto& connection : connections) {
        if (registeredConnections.find(connection) ==
            registeredConnections.end()) {
            connection->close();
        }
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Server shutdown initiated.\n";
    }
}

bool TcpServer::sendToPlayer(
    std::uint64_t playerId,
    const bingo::protocol::Message& message
) {
    std::shared_ptr<ClientSession> session;

    {
        std::lock_guard<std::mutex> lock(playersMutex);

        const auto it = clientSessions.find(playerId);

        if (it == clientSessions.end()) {
            return false;
        }

        session = it->second;
    }

    try {
        std::lock_guard<std::mutex> lock(session->sendMutex);

        // Do not send messages while the server is shutting down.
        if (stopping.load()) {
            return false;
        }

        session->connection->sendMessage(message);
        return true;
    }
    catch (const std::exception& exception) {
        std::lock_guard<std::mutex> lock(outputMutex);

        std::cerr << "Failed to send message to Player "
                  << playerId << ": "
                  << exception.what() << '\n';

        return false;
    }
}

void TcpServer::run() {
    std::cout << "BINGO Server is listening on port "
              << acceptor.local_endpoint().port()
              << '\n';

    // Allow the accept loop to periodically check the shutdown flag.
    boost::system::error_code error;
    acceptor.non_blocking(true, error);

    if (error) {
        throw std::runtime_error(
            "Failed to enable non-blocking accept: " + error.message()
        );
    }

    while (!stopping.load()) {
        // Reap client threads whose handlers have finished.
        std::vector<ClientThread> finishedThreads;

        {
            std::lock_guard<std::mutex> lock(clientThreadsMutex);

            auto it = clientThreads.begin();

            while (it != clientThreads.end()) {
                if (it->finished && it->finished->load()) {
                    finishedThreads.push_back(std::move(*it));
                    it = clientThreads.erase(it);
                }
                else {
                    ++it;
                }
            }
        }

        // Join outside the mutex.
        for (auto& clientThread : finishedThreads) {
            if (clientThread.thread.joinable()) {
                clientThread.thread.join();
            }
        }

        bingo::network::TcpConnection::TcpSocket socket(
            acceptor.get_executor()
        );

        boost::system::error_code acceptError;
        acceptor.accept(socket, acceptError);

        if (acceptError) {
            if (stopping.load()) {
                break;
            }

            if (acceptError == boost::asio::error::would_block ||
                acceptError == boost::asio::error::try_again) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(100)
                );
                continue;
            }

            std::lock_guard<std::mutex> lock(outputMutex);
            std::cerr << "Accept error: "
                      << acceptError.message() << '\n';
            continue;
        }

        auto client = std::make_shared<bingo::network::TcpConnection>(
            std::move(socket)
        );

        // Register the connection before starting its handler.
        {
            std::lock_guard<std::mutex> lock(activeConnectionsMutex);

            if (stopping.load()) {
                client->close();
                break;
            }

            activeConnections.insert(client);
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);
            std::cout << "\nNew client connection accepted.\n";
        }

        // Store the thread and track when its handler finishes.
        try {
            auto finished = std::make_shared<std::atomic<bool>>(false);

            std::lock_guard<std::mutex> lock(clientThreadsMutex);

            clientThreads.emplace_back();

            auto& clientThread = clientThreads.back();
            clientThread.finished = finished;

            clientThread.thread = std::thread(
                [this, client, finished]() {
                    struct CompletionGuard {
                        std::shared_ptr<std::atomic<bool>> flag;

                        ~CompletionGuard() {
                            flag->store(true);
                        }
                    };

                    CompletionGuard guard{finished};

                    handleClient(client);
                }
            );
        }
        catch (...) {
            {
                std::lock_guard<std::mutex> lock(clientThreadsMutex);

                if (!clientThreads.empty() &&
                    !clientThreads.back().thread.joinable()) {
                    clientThreads.pop_back();
                }
            }

            {
                std::lock_guard<std::mutex> lock(activeConnectionsMutex);
                activeConnections.erase(client);
            }

            client->close();
            throw;
        }
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Waiting for client threads to finish...\n";
    }

    // Move remaining threads out of the shared list.
    std::vector<ClientThread> threadsToJoin;

    {
        std::lock_guard<std::mutex> lock(clientThreadsMutex);
        threadsToJoin.swap(clientThreads);
    }

    // Join remaining client handlers outside the mutex.
    for (auto& clientThread : threadsToJoin) {
        if (clientThread.thread.joinable()) {
            clientThread.thread.join();
        }
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "All client threads have finished.\n";
    }
}

void TcpServer::handleClient(
    std::shared_ptr<bingo::network::TcpConnection> client
) {
    std::uint64_t playerId = 0;
    std::string playerName;

    try {
        // Step 1: Receive CONNECT.
        const auto message = client->receiveMessage();

        if (message.type != bingo::protocol::MessageType::CONNECT) {
            throw std::runtime_error("Expected CONNECT message");
        }

        if (!message.payload.contains("player_name") ||
            !message.payload["player_name"].is_string()) {
            throw std::runtime_error("Invalid player name");
        }

        playerName = message.payload["player_name"].get<std::string>();

        if (playerName.empty()) {
            throw std::runtime_error("Player name cannot be empty");
        }

        if (playerName.size() >
            bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
            throw std::runtime_error("Player name exceeds maximum length");
        }

        playerId = nextPlayerId.fetch_add(1);

        auto session = std::make_shared<ClientSession>();
        session->connection = client;

        std::size_t connectedPlayers;

        {
            std::lock_guard<std::mutex> lock(playersMutex);

            // Do not register a player after shutdown has started.
            if (stopping.load()) {
                throw std::runtime_error(
                    "Server is shutting down"
                );
            }

            players[playerId] = playerName;
            clientSessions[playerId] = session;

            connectedPlayers = players.size();
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);

            std::cout << "\nPlayer connected!\n";
            std::cout << "Player ID: " << playerId << '\n';
            std::cout << "Player name: " << playerName << '\n';
            std::cout << "Connected players: "
                      << connectedPlayers << '\n';
        }

        // Step 2: Send CONNECTED.
        bingo::protocol::Message response;

        response.type = bingo::protocol::MessageType::CONNECTED;
        response.requestId = message.requestId;

        response.payload = {
            {"status", "success"},
            {"message", "Connected to BINGO Server"},
            {"player_id", playerId},
            {"player_name", playerName}
        };

        if (!sendToPlayer(playerId, response)) {
            throw std::runtime_error(
                "Failed to send CONNECTED response"
            );
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);

            std::cout << "CONNECTED response sent to Player "
                      << playerId << ".\n";
        }

        // Step 3: Process requests until the client disconnects.
        while (true) {
            const auto request = client->receiveMessage();

            bingo::protocol::Message result;
            result.requestId = request.requestId;

            if (request.type ==
                bingo::protocol::MessageType::CREATE_ROOM) {

                std::uint64_t createdRoomId = 0;
                bool success = false;

                {
                    std::lock_guard<std::mutex> lock(
                        roomMembershipMutex
                    );

                    if (playerRooms.find(playerId) ==
                        playerRooms.end()) {

                        success = roomManager.createRoom(
                            RoomPlayer{playerId, playerName},
                            createdRoomId
                        );

                        if (success) {
                            playerRooms[playerId] = createdRoomId;
                        }
                    }
                }

                if (success) {
                    result.type =
                        bingo::protocol::MessageType::ROOM_CREATED;

                    result.payload = {
                        {"status", "success"},
                        {"message", "Room created successfully"},
                        {"room_id", createdRoomId},
                        {"player_id", playerId},
                        {"player_count", 1},
                        {"max_players", Room::MAX_PLAYERS}
                    };

                    {
                        std::lock_guard<std::mutex> lock(outputMutex);

                        std::cout << "Player " << playerId
                                  << " created Room "
                                  << createdRoomId << ".\n";
                    }
                }
                else {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message",
                         "You are already in a room or room creation failed"}
                    };
                }
            }
            else if (request.type ==
                     bingo::protocol::MessageType::JOIN_ROOM) {

                bool success = false;
                std::uint64_t roomId = 0;
                std::size_t playerCount = 0;

                if (request.payload.contains("room_id") &&
                    (request.payload["room_id"].is_number_unsigned() ||
                     request.payload["room_id"].is_number_integer())) {

                    const auto& roomValue = request.payload["room_id"];

                    if (roomValue.is_number_unsigned()) {
                        roomId = roomValue.get<std::uint64_t>();
                        success = roomId > 0;
                    }
                    else {
                        const std::int64_t signedRoomId =
                            roomValue.get<std::int64_t>();

                        if (signedRoomId > 0) {
                            roomId =
                                static_cast<std::uint64_t>(signedRoomId);

                            success = true;
                        }
                    }
                }

                if (success) {
                    std::lock_guard<std::mutex> lock(
                        roomMembershipMutex
                    );

                    if (playerRooms.find(playerId) !=
                        playerRooms.end()) {

                        success = false;
                    }
                    else {
                        success = roomManager.joinRoom(
                            roomId,
                            RoomPlayer{playerId, playerName}
                        );

                        if (success) {
                            playerRooms[playerId] = roomId;

                            const auto room =
                                roomManager.getRoom(roomId);

                            if (room.has_value()) {
                                playerCount = room->getPlayerCount();
                            }
                        }
                    }
                }

                if (success) {
                    result.type =
                        bingo::protocol::MessageType::ROOM_JOINED;

                    result.payload = {
                        {"status", "success"},
                        {"message", "Joined room successfully"},
                        {"room_id", roomId},
                        {"player_id", playerId},
                        {"player_count", playerCount},
                        {"max_players", Room::MAX_PLAYERS}
                    };

                    {
                        std::lock_guard<std::mutex> lock(outputMutex);

                        std::cout << "Player " << playerId
                                  << " joined Room "
                                  << roomId << ".\n";
                    }
                }
                else {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message",
                         "Invalid room ID, room full, or you are already in a room"}
                    };
                }
            }
            else if (request.type ==
                     bingo::protocol::MessageType::PLAYER_READY) {

                bool success = false;
                std::uint64_t roomId = 0;
                std::optional<Room> room;
                std::shared_ptr<Game> game;

                {
                    std::lock_guard<std::mutex> lock(
                        roomMembershipMutex
                    );

                    const auto it = playerRooms.find(playerId);

                    if (it != playerRooms.end()) {
                        roomId = it->second;

                        success = roomManager.setPlayerReady(
                            roomId,
                            playerId
                        );

                        if (success) {
                            room = roomManager.getRoom(roomId);
                        }

                        // Create the game when both players are ready.
                        if (success &&
                            room.has_value() &&
                            room->areAllPlayersReady()) {

                            game = std::make_shared<Game>(
                                room->getPlayers()
                            );

                            games[roomId] = game;
                        }
                    }
                }

                if (!success || !room.has_value()) {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message",
                         "Cannot mark ready: room missing, room not full, or already ready"}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send READY error response"
                        );
                    }

                    continue;
                }

                {
                    std::lock_guard<std::mutex> lock(outputMutex);

                    std::cout << "Player " << playerId
                              << " is ready in Room "
                              << roomId << ".\n";
                }

                // Notify both players that this player is ready.
                for (const auto& roomPlayer : room->getPlayers()) {
                    bingo::protocol::Message readyMessage;

                    readyMessage.type =
                        bingo::protocol::MessageType::PLAYER_READY;

                    readyMessage.requestId =
                        roomPlayer.playerId == playerId
                            ? request.requestId
                            : 0;

                    readyMessage.payload = {
                        {"room_id", roomId},
                        {"player_id", playerId},
                        {"player_name", playerName},
                        {"ready", true}
                    };

                    sendToPlayer(roomPlayer.playerId, readyMessage);
                }

                // Start the game when both players are ready.
                if (game) {
                    nlohmann::json gamePlayers =
                        nlohmann::json::array();

                    for (const auto& player : room->getPlayers()) {
                        gamePlayers.push_back({
                            {"player_id", player.playerId},
                            {"player_name", player.playerName}
                        });
                    }

                    for (const auto& roomPlayer : room->getPlayers()) {
                        const Game::Board* board =
                            game->getBoard(roomPlayer.playerId);

                        if (board == nullptr) {
                            throw std::runtime_error(
                                "Failed to retrieve player board"
                            );
                        }

                        bingo::protocol::Message startMessage;

                        startMessage.type =
                            bingo::protocol::MessageType::GAME_START;

                        startMessage.requestId = 0;

                        startMessage.payload = {
                            {"room_id", roomId},
                            {"player_id", roomPlayer.playerId},
                            {"players", gamePlayers},
                            {"board", *board},
                            {"current_player_id",
                             game->getCurrentPlayerId()}
                        };

                        if (!sendToPlayer(
                            roomPlayer.playerId,
                            startMessage
                        )) {
                            throw std::runtime_error(
                                "Failed to send GAME_START to player"
                            );
                        }
                    }

                    {
                        std::lock_guard<std::mutex> lock(outputMutex);

                        std::cout << "Both players are ready. "
                                  << "Game started in Room "
                                  << roomId << ".\n";

                        std::cout << "Game boards sent to both players.\n";
                    }
                }

                continue;
            }

            else if (request.type ==
                     bingo::protocol::MessageType::REMATCH) {

                bool validRequest = false;
                bool gameRestarted = false;

                std::uint64_t roomId = 0;

                std::vector<std::uint64_t> roomPlayerIds;

                std::vector<
                    std::pair<
                        std::uint64_t,
                        bingo::protocol::Message
                    >
                > outgoingMessages;

                {
                    std::lock_guard<std::mutex> lock(
                        roomMembershipMutex
                    );

                    const auto membership =
                        playerRooms.find(playerId);

                    if (membership != playerRooms.end()) {
                        roomId = membership->second;

                        const auto gameIt = games.find(roomId);
                        const auto room = roomManager.getRoom(roomId);

                        if (gameIt != games.end() &&
                            room.has_value() &&
                            gameIt->second->isGameOver()) {

                            validRequest = true;

                            const auto& roomPlayers = room->getPlayers();

                            for (const auto& roomPlayer : roomPlayers) {
                                roomPlayerIds.push_back(
                                    roomPlayer.playerId
                                );
                            }

                            // Register this player's rematch request.
                            rematchRequests[roomId].insert(playerId);

                            // Check whether both players requested a rematch.
                            if (rematchRequests[roomId].size() ==
                                Room::MAX_PLAYERS) {

                                const std::size_t nextStartingIndex =
                                    (gameIt->second->getStartingPlayerIndex()
                                     + 1) % Room::MAX_PLAYERS;

                                // Create a fresh game with new boards.
                                auto newGame = std::make_shared<Game>(
                                    roomPlayers,
                                    nextStartingIndex
                                );

                                games[roomId] = newGame;

                                // Clear the requests for this room.
                                rematchRequests.erase(roomId);

                                gameRestarted = true;

                                // Acknowledge the second rematch request.
                                result.type =
                                    bingo::protocol::MessageType::REMATCH;

                                result.payload = {
                                    {"status", "started"},
                                    {"message", "Rematch started"},
                                    {"room_id", roomId}
                                };

                                outgoingMessages.emplace_back(
                                    playerId,
                                    result
                                );

                                // Prepare the new game player list.
                                nlohmann::json gamePlayers =
                                    nlohmann::json::array();

                                for (const auto& roomPlayer : roomPlayers) {
                                    gamePlayers.push_back({
                                        {"player_id", roomPlayer.playerId},
                                        {"player_name", roomPlayer.playerName}
                                    });
                                }

                                // Prepare a fresh GAME_START for each player.
                                for (const auto& roomPlayer : roomPlayers) {
                                    const Game::Board* board =
                                        newGame->getBoard(
                                            roomPlayer.playerId
                                        );

                                    if (board == nullptr) {
                                        throw std::runtime_error(
                                            "Failed to retrieve rematch board"
                                        );
                                    }

                                    bingo::protocol::Message startMessage;

                                    startMessage.type =
                                        bingo::protocol::MessageType::GAME_START;

                                    startMessage.requestId = 0;

                                    startMessage.payload = {
                                        {"room_id", roomId},
                                        {"player_id", roomPlayer.playerId},
                                        {"players", gamePlayers},
                                        {"board", *board},
                                        {"current_player_id",
                                         newGame->getCurrentPlayerId()}
                                    };

                                    outgoingMessages.emplace_back(
                                        roomPlayer.playerId,
                                        std::move(startMessage)
                                    );
                                }
                            }
                            else {
                                // Only one player has requested a rematch.
                                result.type =
                                    bingo::protocol::MessageType::REMATCH;

                                result.payload = {
                                    {"status", "waiting"},
                                    {"message",
                                     "Waiting for the other player..."},
                                    {"room_id", roomId}
                                };

                                outgoingMessages.emplace_back(
                                    playerId,
                                    result
                                );

                                // Notify both players about the request.
                                bingo::protocol::Message waitingMessage;

                                waitingMessage.type =
                                    bingo::protocol::MessageType::REMATCH;

                                waitingMessage.requestId = 0;

                                waitingMessage.payload = {
                                    {"status", "waiting"},
                                    {"player_id", playerId},
                                    {"player_name", playerName},
                                    {"room_id", roomId}
                                };

                                for (const auto& roomPlayer : roomPlayers) {
                                    outgoingMessages.emplace_back(
                                        roomPlayer.playerId,
                                        waitingMessage
                                    );
                                }
                            }
                        }
                    }
                }

                if (!validRequest) {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message",
                         "Rematch is unavailable. The game may not be over."}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send rematch error"
                        );
                    }

                    continue;
                }

                // Send all prepared messages outside the room lock.
                for (const auto& [recipientId, outgoingMessage] :
                     outgoingMessages) {

                    if (!sendToPlayer(recipientId, outgoingMessage)) {
                        throw std::runtime_error(
                            "Failed to send rematch message"
                        );
                    }
                }

                {
                    std::lock_guard<std::mutex> lock(outputMutex);

                    if (gameRestarted) {
                        std::cout << "Both players requested a rematch. "
                                  << "New game started in Room "
                                  << roomId << ".\n";
                    }
                    else {
                        std::cout << "Player " << playerId
                                  << " requested a rematch in Room "
                                  << roomId << ".\n";
                    }
                }

                continue;
            }

            else if (request.type ==
                     bingo::protocol::MessageType::MAKE_MOVE) {

                bool validNumber = false;
                int calledNumber = 0;

                if (request.payload.contains("number")) {
                    const auto& numberValue =
                        request.payload["number"];

                    if (numberValue.is_number_unsigned()) {
                        const std::uint64_t value =
                            numberValue.get<std::uint64_t>();

                        if (value <=
                            static_cast<std::uint64_t>(
                                std::numeric_limits<int>::max()
                            )) {

                            calledNumber = static_cast<int>(value);
                            validNumber = true;
                        }
                    }
                    else if (numberValue.is_number_integer()) {
                        const std::int64_t value =
                            numberValue.get<std::int64_t>();

                        if (value >=
                                std::numeric_limits<int>::min() &&
                            value <=
                                std::numeric_limits<int>::max()) {

                            calledNumber = static_cast<int>(value);
                            validNumber = true;
                        }
                    }
                }

                if (!validNumber) {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message", "Invalid number. Enter an integer."}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send invalid move response"
                        );
                    }

                    continue;
                }

                bool gameFound = false;
                bool moveAccepted = false;

                std::uint64_t roomId = 0;
                Game::MoveResult moveResult;

                std::vector<
                    std::pair<
                        std::uint64_t,
                        bingo::protocol::Message
                    >
                > stateMessages;

                {
                    // Protect room membership and the Game object
                    // while validating and applying the move.
                    std::lock_guard<std::mutex> lock(
                        roomMembershipMutex
                    );

                    const auto membership =
                        playerRooms.find(playerId);

                    if (membership != playerRooms.end()) {
                        roomId = membership->second;

                        const auto gameIt = games.find(roomId);

                        if (gameIt != games.end()) {
                            gameFound = true;

                            moveResult = gameIt->second->makeMove(
                                playerId,
                                calledNumber
                            );

                            if (moveResult.status ==
                                Game::MoveStatus::ACCEPTED) {

                                const auto room =
                                    roomManager.getRoom(roomId);

                                if (room.has_value()) {
                                    moveAccepted = true;

                                    const auto& history =
                                        gameIt->second->getNumberHistory();

                                    for (const auto& roomPlayer :
                                         room->getPlayers()) {

                                        const Game::Board* board =
                                            gameIt->second->getBoard(
                                                roomPlayer.playerId
                                            );

                                        if (board == nullptr) {
                                            throw std::runtime_error(
                                                "Failed to retrieve board after move"
                                            );
                                        }

                                        bingo::protocol::Message stateMessage;

                                        stateMessage.type =
                                            bingo::protocol::MessageType::GAME_STATE;

                                        stateMessage.requestId = 0;

                                        const auto completedLines =
                                            gameIt->second->getCompletedLines(
                                                roomPlayer.playerId
                                            );

                                        stateMessage.payload = {
                                            {"room_id", roomId},
                                            {"player_id", roomPlayer.playerId},
                                            {"caller_player_id", playerId},
                                            {"called_number", calledNumber},
                                            {"number_history", history},
                                            {"board", *board},
                                            {"completed_lines", completedLines},
                                            {"next_player_id",
                                             moveResult.nextPlayerId},
                                            {"game_over", moveResult.gameOver},
                                            {"tie", moveResult.tie},
                                            {"winner_id",
                                             moveResult.winnerId.has_value()
                                                 ? nlohmann::json(
                                                       *moveResult.winnerId
                                                   )
                                                 : nlohmann::json(nullptr)}
                                        };

                                        stateMessages.emplace_back(
                                            roomPlayer.playerId,
                                            std::move(stateMessage)
                                        );
                                    }
                                }
                            }
                        }
                    }
                }

                if (!gameFound) {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message", "You are not in an active game"}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send move error response"
                        );
                    }

                    continue;
                }

                if (!moveAccepted) {
                    std::string errorMessage;

                    switch (moveResult.status) {
                        case Game::MoveStatus::GAME_ALREADY_OVER:
                            errorMessage = "The game is already over";
                            break;

                        case Game::MoveStatus::UNKNOWN_PLAYER:
                            errorMessage = "Unknown player";
                            break;

                        case Game::MoveStatus::NOT_YOUR_TURN:
                            errorMessage = "It is not your turn";
                            break;

                        case Game::MoveStatus::INVALID_NUMBER:
                            errorMessage =
                                "Invalid number. Enter a number from 1 to 25";
                            break;

                        case Game::MoveStatus::NUMBER_ALREADY_CALLED:
                            errorMessage = "That number has already been called";
                            break;

                        case Game::MoveStatus::ACCEPTED:
                            errorMessage = "Move could not be processed";
                            break;
                    }

                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message", errorMessage}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send move rejection response"
                        );
                    }

                    continue;
                }

                // First acknowledge the accepted move to its sender.
                result.type =
                    bingo::protocol::MessageType::MOVE_RESULT;

                result.payload = {
                    {"status", "success"},
                    {"message", "Move accepted"},
                    {"room_id", roomId},
                    {"called_number", calledNumber},
                    {"next_player_id", moveResult.nextPlayerId},
                    {"game_over", moveResult.gameOver}
                };

                if (!sendToPlayer(playerId, result)) {
                    throw std::runtime_error(
                        "Failed to send MOVE_RESULT"
                    );
                }

                // Broadcast the updated state to both players.
                for (const auto& [recipientId, stateMessage] :
                     stateMessages) {

                    if (!sendToPlayer(recipientId, stateMessage)) {
                        throw std::runtime_error(
                            "Failed to broadcast GAME_STATE"
                        );
                    }
                }

                // Broadcast the final result if the game has ended.
                if (moveResult.gameOver) {
                    bingo::protocol::Message gameOverMessage;

                    gameOverMessage.type =
                        bingo::protocol::MessageType::GAME_OVER;

                    gameOverMessage.requestId = 0;

                    gameOverMessage.payload = {
                        {"room_id", roomId},
                        {"game_over", true},
                        {"tie", moveResult.tie},
                        {"winner_id",
                         moveResult.winnerId.has_value()
                             ? nlohmann::json(*moveResult.winnerId)
                             : nlohmann::json(nullptr)}
                    };

                    for (const auto& [recipientId, stateMessage] :
                         stateMessages) {

                        (void)stateMessage;

                        if (!sendToPlayer(
                            recipientId,
                            gameOverMessage
                        )) {
                            throw std::runtime_error(
                                "Failed to broadcast GAME_OVER"
                            );
                        }
                    }
                }

                {
                    std::lock_guard<std::mutex> lock(outputMutex);

                    std::cout << "Player " << playerId
                              << " called number "
                              << calledNumber
                              << " in Room " << roomId << ".\n";

                    if (moveResult.gameOver) {
                        if (moveResult.tie) {
                            std::cout << "Game ended in a tie.\n";
                        }
                        else {
                            std::cout << "Player "
                                      << *moveResult.winnerId
                                      << " won the game!\n";
                        }
                    }
                    else {
                        std::cout << "Next turn: Player "
                                  << moveResult.nextPlayerId
                                  << ".\n";
                    }
                }

                continue;
            }
            else {
                result.type =
                    bingo::protocol::MessageType::ERROR_MESSAGE;

                result.payload = {
                    {"message", "Unsupported request"}
                };
            }

            if (!sendToPlayer(playerId, result)) {
                throw std::runtime_error(
                    "Failed to send response to client"
                );
            }
        }
    }
    catch (const std::exception& exception) {
        {
            std::lock_guard<std::mutex> lock(outputMutex);

            if (playerId != 0) {
                std::cout << "\nPlayer " << playerId
                          << " disconnected.\n";
            }
            else {
                std::cout << "\nClient connection rejected or closed.\n";
            }

            std::cout << "Reason: " << exception.what() << '\n';
        }
    }

// Step 4: Notify the remaining player and clean up the room.
if (playerId != 0) {
    std::uint64_t roomId = 0;
    std::uint64_t remainingPlayerId = 0;

    bool disconnectedPlayerRemoved = false;
    bool remainingPlayerRemoved = false;
    bool roomDeleted = false;

    std::size_t erasedGameCount = 0;
    std::size_t erasedRematchCount = 0;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        const auto it = playerRooms.find(playerId);

        if (it != playerRooms.end()) {
            roomId = it->second;

            // Get the room before removing the disconnected player.
            const auto room = roomManager.getRoom(roomId);

            if (room.has_value()) {
                for (const auto& roomPlayer : room->getPlayers()) {
                    if (roomPlayer.playerId != playerId) {
                        remainingPlayerId = roomPlayer.playerId;
                    }
                }
            }

            // Remove the disconnected player from the room.
            disconnectedPlayerRemoved =
                roomManager.removePlayerFromRoom(roomId, playerId);

            playerRooms.erase(it);

            // Also release the remaining player's room membership.
            if (remainingPlayerId != 0) {
                remainingPlayerRemoved =
                    roomManager.removePlayerFromRoom(
                        roomId,
                        remainingPlayerId
                    );

                playerRooms.erase(remainingPlayerId);
            }

            // Remove the game associated with this room.
            erasedGameCount = games.erase(roomId);

            // Clear any pending rematch requests.
            erasedRematchCount = rematchRequests.erase(roomId);

            // Confirm whether RoomManager deleted the empty room.
            roomDeleted = !roomManager.getRoom(roomId).has_value();
        }
    }

    // Notify the remaining player only during normal operation.
    if (remainingPlayerId != 0 && !stopping.load()) {
        bingo::protocol::Message disconnectMessage;
        disconnectMessage.type =
            bingo::protocol::MessageType::PLAYER_DISCONNECTED;
        disconnectMessage.requestId = 0;
        disconnectMessage.payload = {
            {"room_id", roomId},
            {"player_id", playerId},
            {"player_name", playerName},
            {"message", playerName + " disconnected from the game"}
        };

        if (!sendToPlayer(remainingPlayerId, disconnectMessage) &&
            !stopping.load()) {
            std::cerr << "Could not notify Player "
                      << remainingPlayerId
                      << " about the disconnection.\n";
        }
    }

    // Print room and game cleanup results.
    {
        std::lock_guard<std::mutex> lock(outputMutex);

        if (roomId != 0) {
            std::cout << "\n========== ROOM CLEANUP ==========\n";

            std::cout << "Room ID: " << roomId << '\n';

            if (disconnectedPlayerRemoved) {
                std::cout << "Player " << playerId
                          << " removed from room successfully.\n";
            } else {
                std::cout << "WARNING: Could not remove Player "
                          << playerId << " from room.\n";
            }

            if (remainingPlayerId != 0) {
                if (remainingPlayerRemoved) {
                    std::cout << "Player " << remainingPlayerId
                              << " released from room successfully.\n";
                } else {
                    std::cout << "WARNING: Could not release Player "
                              << remainingPlayerId << " from room.\n";
                }
            }

            if (roomDeleted) {
                std::cout << "Room " << roomId
                          << " deleted successfully.\n";
            } else {
                std::cout << "WARNING: Room " << roomId
                          << " still exists.\n";
            }

            if (erasedGameCount > 0) {
                std::cout << "Game state removed successfully.\n";
            } else {
                std::cout << "No active game state found to remove.\n";
            }

            if (erasedRematchCount > 0) {
                std::cout << "Pending rematch requests cleared.\n";
            } else {
                std::cout << "No pending rematch requests found.\n";
            }

            std::cout << "==================================\n\n";
        }
    }

    std::shared_ptr<ClientSession> session;
    std::size_t remainingPlayers;

    {
        std::lock_guard<std::mutex> lock(playersMutex);

        players.erase(playerId);

        const auto it = clientSessions.find(playerId);

        if (it != clientSessions.end()) {
            session = it->second;
            clientSessions.erase(it);
        }

        remainingPlayers = players.size();
    }

    if (session) {
        std::lock_guard<std::mutex> lock(session->sendMutex);
        session->connection->close();
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);

        std::cout << "Player " << playerId
                  << " removed from player registry.\n";

        std::cout << "Remaining connected players: "
                  << remainingPlayers << '\n';
    }
} else {
    client->close();
}

// Remove the connection from the active set after all handler cleanup.
{
    std::lock_guard<std::mutex> lock(activeConnectionsMutex);
    activeConnections.erase(client);
}

}

}
