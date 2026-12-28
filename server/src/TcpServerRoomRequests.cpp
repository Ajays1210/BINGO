#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Room.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bingo::server {

void TcpServer::handleCreateRoom(
    std::uint64_t playerId,
    const std::string& playerName,
    bingo::protocol::Message& result
) {
    std::uint64_t createdRoomId = 0;
    bool success = false;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        if (playerRooms.find(playerId) == playerRooms.end()) {
            success = roomManager.createRoom(
                RoomPlayer{playerId, playerName},
                createdRoomId
            );

            if (success) {
                playerRooms[playerId] = createdRoomId;
                roomStates[createdRoomId] = std::make_shared<RoomState>();
            }
        }
    }

    if (success) {
        result.type = bingo::protocol::MessageType::ROOM_CREATED;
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
                      << " created Room " << createdRoomId << ".\n";
        }
    }
    else {
        result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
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
                roomId = static_cast<std::uint64_t>(signedRoomId);
                success = true;
            }
        }
    }

    if (success) {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        if (playerRooms.find(playerId) != playerRooms.end()) {
            success = false;
        }
        else {
            success = roomManager.joinRoom(
                roomId,
                RoomPlayer{playerId, playerName}
            );

            if (success) {
                playerRooms[playerId] = roomId;

                const auto room = roomManager.getRoom(roomId);

                if (room.has_value()) {
                    playerCount = room->getPlayerCount();
                }
            }
        }
    }

    if (success) {
        result.type = bingo::protocol::MessageType::ROOM_JOINED;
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
                      << " joined Room " << roomId << ".\n";
        }

        // Tell the player who was already waiting. The room lock stops the
        // room changing between the lookup and the send.
        const LockedRoom locked = lockRoomOf(playerId);
        std::uint64_t waitingPlayerId = 0;

        if (locked.id == roomId) {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);

            if (const auto room = roomManager.getRoom(roomId)) {
                for (const auto& roomPlayer : room->getPlayers()) {
                    if (roomPlayer.playerId != playerId) {
                        waitingPlayerId = roomPlayer.playerId;
                    }
                }
            }
        }

        if (waitingPlayerId != 0) {
            bingo::protocol::Message notice;
            notice.type = bingo::protocol::MessageType::PLAYER_JOINED;
            notice.payload = {
                {"room_id", roomId},
                {"player_id", playerId},
                {"player_name", playerName}
            };
            sendToPlayer(waitingPlayerId, notice);
        }
    }
    else {
        result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
        result.payload = {
            {"message",
             "Invalid room ID, room full, or you are already in a room"}
        };
    }
}

} // namespace bingo::server
