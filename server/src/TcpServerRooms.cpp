#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"

#include <exception>
#include <iostream>
#include <thread>
#include <vector>

namespace bingo::server {

using Clock = std::chrono::steady_clock;

void TcpServer::setTimeouts(
    std::chrono::milliseconds turn,
    std::chrono::milliseconds idle
) {
    turnTimeout = turn;
    idleTimeout = idle;
}

TcpServer::LockedRoom TcpServer::lockRoomOf(std::uint64_t playerId) {
    while (true) {
        LockedRoom room;

        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);
            const auto it = playerRooms.find(playerId);

            if (it == playerRooms.end()) {
                return {};
            }

            room.id = it->second;
            room.sync = roomSync.at(room.id);
        }

        // Wait without holding the registry, then check nothing changed.
        room.lock = std::unique_lock<std::mutex>(room.sync->mutex);

        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto it = playerRooms.find(playerId);

        if (it != playerRooms.end() && it->second == room.id) {
            return room;
        }
    }
}

void TcpServer::restartTurnClock(const LockedRoom& room, bool running) {
    std::lock_guard<std::mutex> lock(roomMembershipMutex);
    room.sync->turnDeadline.reset();

    if (running) {
        room.sync->turnDeadline = Clock::now() + turnTimeout;
    }
}

void TcpServer::runTimers() {
    while (!stopping.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        try {
            skipExpiredTurns();
            closeIdleClients();
        }
        catch (const std::exception& exception) {
            std::lock_guard<std::mutex> lock(outputMutex);
            std::cerr << "Timer error: " << exception.what() << '\n';
        }
    }
}

void TcpServer::skipExpiredTurns() {
    std::vector<std::uint64_t> expiredPlayers;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto now = Clock::now();

        for (const auto& [roomId, game] : games) {
            const auto sync = roomSync.find(roomId);

            if (sync != roomSync.end() && sync->second->turnDeadline &&
                *sync->second->turnDeadline <= now) {
                expiredPlayers.push_back(game->getCurrentPlayerId());
            }
        }
    }

    for (const std::uint64_t playerId : expiredPlayers) {
        const LockedRoom room = lockRoomOf(playerId);

        if (room.id == 0) {
            continue;
        }

        std::vector<std::uint64_t> recipients;
        bingo::protocol::Message message;
        message.type = bingo::protocol::MessageType::TURN_SKIPPED;

        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);
            const auto game = games.find(room.id);

            // A move may have arrived while waiting for the room.
            if (game == games.end() || !room.sync->turnDeadline ||
                *room.sync->turnDeadline > Clock::now()) {
                continue;
            }

            game->second->skipTurn();
            room.sync->turnDeadline = Clock::now() + turnTimeout;

            message.payload = {
                {"room_id", room.id},
                {"skipped_player_id", playerId},
                {"next_player_id", game->second->getCurrentPlayerId()}
            };

            for (const auto& player : game->second->getPlayers()) {
                recipients.push_back(player.playerId);
            }
        }

        for (const std::uint64_t recipient : recipients) {
            sendToPlayer(recipient, message);
        }
    }
}

    void TcpServer::closeIdleClients() {
    // Players in a room with no game yet are waiting for each other,
    // so their silence does not count as being idle.
    std::unordered_set<std::uint64_t> waiting;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        for (const auto& [playerId, roomId] : playerRooms) {
            if (games.find(roomId) == games.end()) {
                waiting.insert(playerId);
            }
        }
    }

    std::vector<std::shared_ptr<ClientSession>> idle;

    {
        std::lock_guard<std::mutex> lock(playersMutex);
        const auto now = Clock::now();
        const auto limit = (now - idleTimeout).time_since_epoch().count();

        for (const auto& [playerId, session] : clientSessions) {
            if (waiting.count(playerId) != 0) {
                // The idle period starts again once the wait is over.
                session->lastActive.store(now.time_since_epoch().count());
            }
            else if (session->lastActive.load() < limit) {
                idle.push_back(session);
            }
        }
    }

    for (const auto& session : idle) {
        // The client's own thread sees the closed socket and cleans up.
        session->connection->shutdown();
    }
}

} // namespace bingo::server
