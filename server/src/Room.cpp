
#include "bingo/server/Room.h"

namespace bingo::server {

Room::Room(std::uint64_t id)
    : roomId(id) {
}

std::uint64_t Room::getRoomId() const {
    return roomId;
}

bool Room::addPlayer(const RoomPlayer& player) {
    if (player.playerId == 0 || player.playerName.empty()) {
        return false;
    }

    if (isFull() || containsPlayer(player.playerId)) {
        return false;
    }

    players[playerCount] = player;
    players[playerCount].ready = false;
    ++playerCount;

    return true;
}

bool Room::removePlayer(std::uint64_t playerId) {
    for (std::size_t i = 0; i < playerCount; ++i) {
        if (players[i].playerId == playerId) {
            for (std::size_t j = i; j + 1 < playerCount; ++j) {
                players[j] = players[j + 1];
            }

            players[playerCount - 1] = RoomPlayer{};
            --playerCount;

            // A player's readiness applies only to the current room pairing.
            // If membership changes, every remaining player must ready up again.
            for (std::size_t j = 0; j < playerCount; ++j) {
                players[j].ready = false;
            }

            return true;
        }
    }

    return false;
}

bool Room::containsPlayer(std::uint64_t playerId) const {
    for (std::size_t i = 0; i < playerCount; ++i) {
        if (players[i].playerId == playerId) {
            return true;
        }
    }

    return false;
}

bool Room::isFull() const {
    return playerCount == MAX_PLAYERS;
}

bool Room::isEmpty() const {
    return playerCount == 0;
}

bool Room::setPlayerReady(std::uint64_t playerId) {
    if (!isFull()) {
        return false;
    }

    for (std::size_t i = 0; i < playerCount; ++i) {
        if (players[i].playerId == playerId) {
            if (players[i].ready) {
                return false;
            }

            players[i].ready = true;
            return true;
        }
    }

    return false;
}

bool Room::isPlayerReady(std::uint64_t playerId) const {
    for (std::size_t i = 0; i < playerCount; ++i) {
        if (players[i].playerId == playerId) {
            return players[i].ready;
        }
    }

    return false;
}

bool Room::areAllPlayersReady() const {
    if (!isFull()) {
        return false;
    }

    for (std::size_t i = 0; i < playerCount; ++i) {
        if (!players[i].ready) {
            return false;
        }
    }

    return true;
}

std::size_t Room::getPlayerCount() const {
    return playerCount;
}

const std::array<RoomPlayer, Room::MAX_PLAYERS>& Room::getPlayers() const {
    return players;
}

}
