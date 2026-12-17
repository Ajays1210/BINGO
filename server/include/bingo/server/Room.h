
#ifndef BINGO_ROOM_H
#define BINGO_ROOM_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace bingo::server {

    struct RoomPlayer {
        std::uint64_t playerId = 0;
        std::string playerName;
        bool ready = false;
    };

    class Room {
    public:
        static constexpr std::size_t MAX_PLAYERS = 2;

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
