#include "bingo/server/Lobby.h"

namespace bingo::server {

std::optional<std::uint64_t> Lobby::createRoom(const RoomPlayer& player) {
    if (roomIdOf(player.playerId) != 0) {
        return std::nullopt;
    }

    auto state = std::make_shared<RoomState>(nextRoomId);

    if (!state->room.addPlayer(player)) {
        return std::nullopt;
    }

    roomsById.emplace(nextRoomId, std::move(state));
    playerRooms[player.playerId] = nextRoomId;

    return nextRoomId++;
}

bool Lobby::joinRoom(std::uint64_t roomId, const RoomPlayer& player) {
    const auto state = find(roomId);

    if (!state || roomIdOf(player.playerId) != 0 ||
        !state->room.addPlayer(player)) {
        return false;
    }

    playerRooms[player.playerId] = roomId;
    return true;
}

bool Lobby::setReady(std::uint64_t playerId) {
    const auto state = find(roomIdOf(playerId));

    if (!state || !state->room.setPlayerReady(playerId)) {
        return false;
    }

    if (state->room.areAllPlayersReady()) {
        state->game = std::make_shared<Game>(state->room.getPlayers());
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
        state->room.getPlayers(), nextStartingIndex);
    state->rematchVotes.clear();

    return RematchStatus::STARTED;
}

std::uint64_t Lobby::closeRoomOf(std::uint64_t playerId) {
    const std::uint64_t roomId = roomIdOf(playerId);
    const auto state = find(roomId);

    if (!state) {
        return 0;
    }

    std::uint64_t otherPlayerId = 0;

    // Unused seats have player ID 0.
    for (const auto& player : state->room.getPlayers()) {
        if (player.playerId != 0 && player.playerId != playerId) {
            otherPlayerId = player.playerId;
        }
    }

    playerRooms.erase(playerId);
    playerRooms.erase(otherPlayerId);
    roomsById.erase(roomId);

    return otherPlayerId;
}

std::uint64_t Lobby::roomIdOf(std::uint64_t playerId) const {
    const auto it = playerRooms.find(playerId);
    return it == playerRooms.end() ? 0 : it->second;
}

std::shared_ptr<RoomState> Lobby::find(std::uint64_t roomId) const {
    const auto it = roomsById.find(roomId);
    return it == roomsById.end() ? nullptr : it->second;
}

std::unordered_set<std::uint64_t> Lobby::waitingPlayers() const {
    std::unordered_set<std::uint64_t> waiting;

    for (const auto& [playerId, roomId] : playerRooms) {
        if (!roomsById.at(roomId)->game) {
            waiting.insert(playerId);
        }
    }

    return waiting;
}

const Lobby::Rooms& Lobby::rooms() const {
    return roomsById;
}

} // namespace bingo::server
