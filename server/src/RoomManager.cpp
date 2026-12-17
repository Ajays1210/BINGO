
#include "bingo/server/RoomManager.h"

#include <utility>

namespace bingo::server {

bool RoomManager::createRoom(
    const RoomPlayer& player,
    std::uint64_t& createdRoomId
) {
    std::lock_guard<std::mutex> lock(roomsMutex);

    auto room = std::make_unique<Room>(nextRoomId);

    if (!room->addPlayer(player)) {
        return false;
    }

    createdRoomId = nextRoomId;

    rooms.emplace(nextRoomId, std::move(room));
    ++nextRoomId;

    return true;
}

bool RoomManager::joinRoom(
    std::uint64_t roomId,
    const RoomPlayer& player
) {
    std::lock_guard<std::mutex> lock(roomsMutex);

    const auto it = rooms.find(roomId);

    if (it == rooms.end()) {
        return false;
    }

    return it->second->addPlayer(player);
}

std::optional<Room> RoomManager::getRoom(
    std::uint64_t roomId
) const {
    std::lock_guard<std::mutex> lock(roomsMutex);

    const auto it = rooms.find(roomId);

    if (it == rooms.end()) {
        return std::nullopt;
    }

    return *it->second;
}

bool RoomManager::setPlayerReady(
    std::uint64_t roomId,
    std::uint64_t playerId
) {
    std::lock_guard<std::mutex> lock(roomsMutex);

    const auto it = rooms.find(roomId);

    if (it == rooms.end()) {
        return false;
    }

    return it->second->setPlayerReady(playerId);
}

bool RoomManager::isPlayerReady(
    std::uint64_t roomId,
    std::uint64_t playerId
) const {
    std::lock_guard<std::mutex> lock(roomsMutex);

    const auto it = rooms.find(roomId);

    if (it == rooms.end()) {
        return false;
    }

    return it->second->isPlayerReady(playerId);
}

bool RoomManager::areAllPlayersReady(
    std::uint64_t roomId
) const {
    std::lock_guard<std::mutex> lock(roomsMutex);

    const auto it = rooms.find(roomId);

    if (it == rooms.end()) {
        return false;
    }

    return it->second->areAllPlayersReady();
}

bool RoomManager::removePlayerFromRoom(
    std::uint64_t roomId,
    std::uint64_t playerId
) {
    std::lock_guard<std::mutex> lock(roomsMutex);

    const auto it = rooms.find(roomId);

    if (it == rooms.end()) {
        return false;
    }

    if (!it->second->removePlayer(playerId)) {
        return false;
    }

    if (it->second->isEmpty()) {
        rooms.erase(it);
    }

    return true;
}

bool RoomManager::deleteRoom(std::uint64_t roomId) {
    std::lock_guard<std::mutex> lock(roomsMutex);

    return rooms.erase(roomId) > 0;
}

std::size_t RoomManager::getRoomCount() const {
    std::lock_guard<std::mutex> lock(roomsMutex);

    return rooms.size();
}

}
