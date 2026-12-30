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
        bool retainedForReconnect = false;
        std::size_t connectedPlayers = 0;
        {
            std::lock_guard<std::mutex> lock(playersMutex);
            clientSessions.erase(playerId);
            playerContexts.erase(playerId);
            disconnectedPlayers.insert(playerId);

            const auto tokenIt = resumeTokens.find(context->resumeToken);
            if (tokenIt != resumeTokens.end()) {
                tokenIt->second.expiresAt =
                    std::chrono::steady_clock::now() +
                    config.reconnectGracePeriod;
                retainedForReconnect = true;
            }
            connectedPlayers = clientSessions.size();
        }

        if (retainedForReconnect) {
            const LockedRoom room = lockRoomOf(playerId);
            if (room.id != 0) {
                // A vote from before the drop must not start a new game
                // while this player is away.
                {
                    std::lock_guard<std::mutex> lock(roomMembershipMutex);
                    room.state->rematchVotes.erase(playerId);
                }

                for (const auto& other : room.state->getPlayers()) {
                    if (other.playerId == 0 || other.playerId == playerId) continue;
                    bingo::protocol::Message notice;
                    notice.type =
                        bingo::protocol::MessageType::PLAYER_CONNECTION_LOST;
                    notice.payload =
                        bingo::protocol::PlayerDisconnectedNotification{
                            playerName +
                                " temporarily disconnected. Waiting for reconnection.",
                            room.id,
                            playerId,
                            playerName
                        }.toJson();
                    sendToPlayer(other.playerId, notice);
                    break;
                }
            }
            bingo::logging::Logger::info(
                "Player ", playerId,
                " disconnected; session retained for reconnect grace period."
            );
        } else {
            releaseRoom(playerId, playerName, "disconnected from the game");
            std::lock_guard<std::mutex> lock(playersMutex);
            players.erase(playerId);
            disconnectedPlayers.erase(playerId);
        }

        bingo::logging::Logger::info(
            "Connected players after disconnect: ", connectedPlayers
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
