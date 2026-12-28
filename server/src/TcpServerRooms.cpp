#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"

#include <exception>
#include <iostream>
#include <vector>

namespace bingo::server {

using Clock = std::chrono::steady_clock;

TcpServer::LockedRoom TcpServer::lockRoomOf(std::uint64_t playerId) {
    while (true) {
        LockedRoom room;

        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);
            room.id = lobby.roomIdOf(playerId);

            if (room.id == 0) {
                return {};
            }

            room.state = lobby.find(room.id);
            if (!room.state) {
                return {};
            }
        }

        // Wait without holding the registry, then check nothing changed.
        room.lock = std::unique_lock<std::mutex>(room.state->mutex);

        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        if (lobby.roomIdOf(playerId) == room.id &&
            lobby.find(room.id) == room.state) {
            return room;
        }
    }
}

TcpServer::LockedRoom TcpServer::lockRoomById(std::uint64_t roomId) {
    if (roomId == 0) {
        return {};
    }

    while (true) {
        LockedRoom room;
        room.id = roomId;

        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);
            room.state = lobby.find(roomId);

            if (!room.state) {
                return {};
            }
        }

        // Joining a room must serialize with ready, leave, disconnect, move,
        // and rematch operations just like requests from existing members.
        room.lock = std::unique_lock<std::mutex>(room.state->mutex);

        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);

            if (lobby.find(roomId) == room.state) {
                return room;
            }
        }

        // The room was removed while this thread waited for its mutex.
        // Release the stale state lock and retry the lookup.
    }
}

void TcpServer::restartTurnClock(const LockedRoom& room, bool running) {
    std::lock_guard<std::mutex> lock(roomMembershipMutex);
    room.state->turnDeadline.reset();

    if (running) {
        room.state->turnDeadline = Clock::now() + turnTimeout;
    }
}

void TcpServer::skipExpiredTurns() {
    std::vector<std::uint64_t> expiredPlayers;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto now = Clock::now();

        for (const auto& [roomId, state] : lobby.rooms()) {
            (void)roomId;
            if (state->game && state->turnDeadline &&
                *state->turnDeadline <= now) {
                expiredPlayers.push_back(state->game->getCurrentPlayerId());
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
            const auto& game = room.state->game;

            // A move may have arrived while waiting for the room.
            if (!game || !room.state->turnDeadline ||
                *room.state->turnDeadline > Clock::now()) {
                continue;
            }

            game->skipTurn();
            room.state->turnDeadline = Clock::now() + turnTimeout;

            message.payload =
                bingo::protocol::TurnSkippedNotification{
                    game->getCurrentPlayerId()
                }.toJson();
            message.payload["room_id"] = room.id;
            message.payload["skipped_player_id"] = playerId;

            for (const auto& player : game->getPlayers()) {
                recipients.push_back(player.playerId);
            }
        }

        for (const std::uint64_t recipient : recipients) {
            sendToPlayer(recipient, message);
        }
    }
}

void TcpServer::closeIdleClients() {
    std::unordered_set<std::uint64_t> waiting;
    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        waiting = lobby.waitingPlayers();
    }

    std::vector<std::shared_ptr<ClientContext>> idle;
    {
        std::lock_guard<std::mutex> lock(playersMutex);
        const auto now = Clock::now().time_since_epoch();

        for (const auto& [playerId, session] : clientSessions) {
            const auto limit =
                waiting.count(playerId) != 0 ? waitingTimeout : idleTimeout;
            const Clock::duration lastActive{session->lastActive.load()};

            if (now - lastActive > limit) {
                const auto contextIt = playerContexts.find(playerId);
                if (contextIt != playerContexts.end()) {
                    if (auto context = contextIt->second.lock()) {
                        idle.push_back(std::move(context));
                    }
                }
            }
        }
    }

    for (const auto& context : idle) {
        closeClient(context, "idle timeout expired");
    }
}

} // namespace bingo::server
