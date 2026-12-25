#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Room.h"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>

namespace bingo::server {

void TcpServer::handleCreateRoom(
    std::uint64_t playerId,
    const std::string& playerName,
    bingo::protocol::Message& result
) {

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

void TcpServer::handleJoinRoom(
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request,
    bingo::protocol::Message& result
) {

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

void TcpServer::handlePlayerReady(
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request
) {
    bingo::protocol::Message result;
    result.requestId = request.requestId;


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

                    return;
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

                return;
            
}

} // namespace bingo::server
