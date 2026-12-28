#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Room.h"

#include <cstdint>
#include <iostream>
#include <nlohmann/json.hpp>
#include <mutex>
#include <string>
#include <stdexcept>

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

        if (const auto roomId =
                lobby.createRoom(RoomPlayer{playerId, playerName})) {
            createdRoomId = *roomId;
            success = true;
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
    bool validRoomId = false;
    std::uint64_t roomId = 0;

    if (request.payload.contains("room_id") &&
        (request.payload["room_id"].is_number_unsigned() ||
         request.payload["room_id"].is_number_integer())) {
        const auto& roomValue = request.payload["room_id"];

        if (roomValue.is_number_unsigned()) {
            roomId = roomValue.get<std::uint64_t>();
            validRoomId = roomId != 0;
        }
        else {
            const std::int64_t signedRoomId =
                roomValue.get<std::int64_t>();

            if (signedRoomId > 0) {
                roomId = static_cast<std::uint64_t>(signedRoomId);
                validRoomId = true;
            }
        }
    }

    bool success = false;
    std::size_t playerCount = 0;
    std::uint64_t waitingPlayerId = 0;
    LockedRoom locked;

    if (validRoomId) {
        // Keep the target room locked through notification publication. This
        // preserves the same room-mutex -> registry-mutex order used by leave,
        // ready, disconnect, gameplay, and rematch handlers.
        locked = lockRoomById(roomId);

        if (locked.id == roomId) {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);
            success = lobby.joinRoom(
                roomId, RoomPlayer{playerId, playerName});

            if (success) {
                playerCount = locked.state->room.getPlayerCount();

                for (const auto& roomPlayer :
                     locked.state->room.getPlayers()) {
                    if (roomPlayer.playerId != playerId) {
                        waitingPlayerId = roomPlayer.playerId;
                        break;
                    }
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

        // Deliver the joiner's correlated response before releasing the room
        // lock. A concurrent room close must not overtake this response.
        if (!sendToPlayer(playerId, result)) {
            throw std::runtime_error("Failed to send room-join response");
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);
            std::cout << "Player " << playerId
                      << " joined Room " << roomId << ".\n";
        }

        // Publish the same membership event to both room members. The
        // recipient-specific flag lets the joining client avoid announcing
        // that another player joined its room when it was the player joining.
        bingo::protocol::Message notice;
        notice.type = bingo::protocol::MessageType::PLAYER_JOINED;
        notice.payload = {
            {"room_id", roomId},
            {"player_id", playerId},
            {"player_name", playerName}
        };

        if (waitingPlayerId != 0) {
            notice.payload["is_self"] = false;
            sendToPlayer(waitingPlayerId, notice);

            notice.payload["is_self"] = true;
            sendToPlayer(playerId, notice);
        }
    }
    else {
        result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
        result.payload = {
            {"message",
             "Invalid room ID, room full, or you are already in a room"}
        };

        if (!sendToPlayer(playerId, result)) {
            throw std::runtime_error("Failed to send room-join error response");
        }
    }
}

} // namespace bingo::server
