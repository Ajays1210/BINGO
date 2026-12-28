#include "bingo/server/Lobby.h"

#include <stdexcept>
#include <utility>

namespace bingo::server {



std::optional<std::uint64_t> Lobby::createRoom(const RoomPlayer& player) {
    if (roomIdOf(player.playerId) != 0) {
        return std::nullopt;
    }

    auto state = std::make_shared<Room>(nextRoomId);

    if (!state->addPlayer(player)) {
        return std::nullopt;
    }

    roomsById.emplace(nextRoomId, std::move(state));
    playerRooms[player.playerId] = nextRoomId;

    return nextRoomId++;
}

bool Lobby::joinRoom(std::uint64_t roomId, const RoomPlayer& player) {
    const auto state = find(roomId);

    if (!state || roomIdOf(player.playerId) != 0 ||
        !state->addPlayer(player)) {
        return false;
    }

    playerRooms[player.playerId] = roomId;
    return true;
}

bool Lobby::setReady(std::uint64_t playerId) {
    const auto state = find(roomIdOf(playerId));

    if (!state || !state->setPlayerReady(playerId)) {
        return false;
    }

    if (state->areAllPlayersReady()) {
        state->game = std::make_shared<Game>(state->getPlayers());
    }

    return true;
}

std::optional<Game::MoveResult> Lobby::makeMove(
    std::uint64_t playerId,
    int number
) {
    const auto state = find(roomIdOf(playerId));

    if (!state || !state->game) {
        return std::nullopt;
    }

    return state->game->makeMove(playerId, number);
}

Lobby::RematchStatus Lobby::requestRematch(std::uint64_t playerId) {
    const auto state = find(roomIdOf(playerId));

    if (!state || !state->game || !state->game->isGameOver()) {
        return RematchStatus::UNAVAILABLE;
    }

    const auto [vote, inserted] = state->rematchVotes.insert(playerId);
    (void)vote;

    if (!inserted) {
        return RematchStatus::ALREADY_WAITING;
    }

    if (state->rematchVotes.size() < Room::MAX_PLAYERS) {
        return RematchStatus::WAITING;
    }

    const std::size_t nextStartingIndex =
        (state->game->getStartingPlayerIndex() + 1) % Room::MAX_PLAYERS;

    state->game = std::make_shared<Game>(
        state->getPlayers(), nextStartingIndex);
    state->rematchVotes.clear();

    return RematchStatus::STARTED;
}

} // namespace bingo::server
