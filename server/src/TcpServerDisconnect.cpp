#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/logging/Logger.h"
#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"
#include "bingo/server/Room.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

namespace bingo::server {

bool TcpServer::releaseRoom(
    std::uint64_t playerId,
    const std::string& playerName,
    const std::string& reason
) {
    const LockedRoom locked = lockRoomOf(playerId);
    const std::uint64_t roomId = locked.id;

    if (roomId == 0) {
        return false;
    }

    std::uint64_t remainingPlayerId = 0;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        remainingPlayerId = lobby.closeRoomOf(playerId);
    }

    // The opponent may have been waiting a long time. Start their idle
    // period again so that they are not dropped as soon as the room closes.
    if (remainingPlayerId != 0) {
        std::lock_guard<std::mutex> lock(playersMutex);
        const auto it = clientSessions.find(remainingPlayerId);

        if (it != clientSessions.end()) {
            it->second->lastActive.store(
                std::chrono::steady_clock::now().time_since_epoch().count()
            );
        }
    }

    if (remainingPlayerId != 0 && !stopping.load()) {
        bingo::protocol::Message notice;
        notice.type = bingo::protocol::MessageType::PLAYER_DISCONNECTED;
        notice.requestId = 0;
        notice.payload =
            bingo::protocol::PlayerDisconnectedNotification{
                playerName + " " + reason,
                roomId,
                playerId,
                playerName
            }.toJson();

        if (!sendToPlayer(remainingPlayerId, notice) && !stopping.load()) {
            bingo::logging::Logger::warning(
                "Could not notify player ", remainingPlayerId,
                " that room ", roomId, " closed."
            );
        }
    }

    bingo::logging::Logger::info(
        "Room ", roomId, " closed: player ", playerId, " ", reason, "."
    );

    return true;
}

void TcpServer::cleanupClient(
    const std::shared_ptr<ClientContext>& context
) {
    const auto playerId = context->playerId;
    const auto playerName = context->playerName;
    const auto client = context->connection;

    context->handshakeTimer.cancel();

    if (playerId != 0) {
        releaseRoom(playerId, playerName, "disconnected from the game");

        std::size_t remainingPlayers = 0;
        {
            std::lock_guard<std::mutex> lock(playersMutex);
            players.erase(playerId);
            clientSessions.erase(playerId);
            playerContexts.erase(playerId);
            remainingPlayers = players.size();
        }

        bingo::logging::Logger::info(
            "Player ", playerId,
            " removed from registry; connected_players=", remainingPlayers
        );
    }

    clientContexts.erase(client);

    {
        std::lock_guard<std::mutex> lock(activeConnectionsMutex);
        activeConnections.erase(client);
    }

    client->asyncClose();
}

} // namespace bingo::server
