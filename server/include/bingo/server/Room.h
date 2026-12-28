#ifndef BINGO_ROOM_H
#define BINGO_ROOM_H

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>

namespace bingo::server {

    class Game;

    struct RoomPlayer {
        std::uint64_t playerId = 0;
        std::string playerName;
        bool ready = false;
    };

    // A room owns its membership and every piece of state associated with
    // that pairing. The server locks mutex before accessing mutable state.
    class Room {
    public:
        static constexpr std::size_t MAX_PLAYERS = 2;

        // Serializes changes to this room and publication of their messages.
        std::mutex mutex;

        // Empty until both players are ready.
        std::shared_ptr<Game> game;

        // Players who have asked for a rematch.
        std::unordered_set<std::uint64_t> rematchVotes;

        // Set while a turn is running.
        std::optional<std::chrono::steady_clock::time_point> turnDeadline;

    private:
        std::uint64_t roomId;
        std::array<RoomPlayer, MAX_PLAYERS> players{};
        std::size_t playerCount = 0;

    public:
        explicit Room(std::uint64_t id);

        std::uint64_t getRoomId() const;

        bool addPlayer(const RoomPlayer& player);
        bool removePlayer(std::uint64_t playerId);

        bool containsPlayer(std::uint64_t playerId) const;
        bool isFull() const;
        bool isEmpty() const;

        bool setPlayerReady(std::uint64_t playerId);
        bool isPlayerReady(std::uint64_t playerId) const;
        bool areAllPlayersReady() const;

        std::size_t getPlayerCount() const;
        const std::array<RoomPlayer, MAX_PLAYERS>& getPlayers() const;
    };

}

#endif
