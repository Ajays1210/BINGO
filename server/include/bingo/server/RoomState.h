#ifndef BINGO_ROOM_STATE_H
#define BINGO_ROOM_STATE_H

#include "bingo/server/Game.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_set>

namespace bingo::server {

    // Everything the server keeps for one room besides its player list.
    struct RoomState {
        // Keeps one room's state changes and the messages that announce
        // them in the same order. Acquire before roomMembershipMutex.
        std::mutex mutex;

        // The members below are guarded by TcpServer::roomMembershipMutex.

        // Empty until both players are ready.
        std::shared_ptr<Game> game;
        // Players who have asked for a rematch.
        std::unordered_set<std::uint64_t> rematchVotes;
        // Set while a turn is running.
        std::optional<std::chrono::steady_clock::time_point> turnDeadline;
    };

}

#endif