
#ifndef BINGO_ROOM_MANAGER_H
#define BINGO_ROOM_MANAGER_H

#include "bingo/server/Room.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace bingo::server {

    class RoomManager {
    private:
        std::uint64_t nextRoomId = 1001;

        std::unordered_map<std::uint64_t, std::unique_ptr<Room>> rooms;

        // Protects rooms and nextRoomId. TcpServer may hold its
        // roomMembershipMutex while calling this class; RoomManager never
        // calls back into TcpServer, so the lock order is one-way.
        mutable std::mutex roomsMutex;

    public:
        bool createRoom(
            const RoomPlayer& player,
            std::uint64_t& createdRoomId
        );

        bool joinRoom(
            std::uint64_t roomId,
            const RoomPlayer& player
        );

        std::optional<Room> getRoom(std::uint64_t roomId) const;

        bool setPlayerReady(
            std::uint64_t roomId,
            std::uint64_t playerId
        );

        bool isPlayerReady(
            std::uint64_t roomId,
            std::uint64_t playerId
        ) const;

        bool areAllPlayersReady(std::uint64_t roomId) const;

        bool removePlayerFromRoom(
            std::uint64_t roomId,
            std::uint64_t playerId
        );

        bool deleteRoom(std::uint64_t roomId);

        std::size_t getRoomCount() const;
    };

}

#endif
