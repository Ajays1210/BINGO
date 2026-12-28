#ifndef BINGO_ROOM_STATE_H
#define BINGO_ROOM_STATE_H

#include "bingo/server/Game.h"
#include "bingo/server/Room.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_set>

namespace bingo::server {

    // Everything the server keeps for one room.
    struct RoomState {
        explicit RoomState(std::uint64_t id) : room(id) {}

        // Keeps one room's state changes and the messages that announce
        // them in the same order. Acquire before roomMembershipMutex.
        std::mutex mutex;

        // The members below are guarded by TcpServer::roomMembershipMutex.

        // Who is in the room, and who is ready.
        Room room;
        // Empty until both players are ready.
        std::shared_ptr<Game> game;
        // Players who have asked for a rematch.
        std::unordered_set<std::uint64_t> rematchVotes;
        // Set while a turn is running.
        std::optional<std::chrono::steady_clock::time_point> turnDeadline;
    };

}

#endif