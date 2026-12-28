
#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/Room.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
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

        if (const auto room = roomManager.getRoom(roomId)) {
            for (const auto& roomPlayer : room->getPlayers()) {
                if (roomPlayer.playerId != playerId) {
                    remainingPlayerId = roomPlayer.playerId;
                }
            }
        }

        roomManager.removePlayerFromRoom(roomId, playerId);
        playerRooms.erase(playerId);

        if (remainingPlayerId != 0) {
            roomManager.removePlayerFromRoom(roomId, remainingPlayerId);
            playerRooms.erase(remainingPlayerId);
        }

        games.erase(roomId);
        rematchRequests.erase(roomId);
        roomSync.erase(roomId);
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
        notice.payload = {
            {"room_id", roomId},
            {"player_id", playerId},
            {"player_name", playerName},
            {"message", playerName + " " + reason}
        };

        if (!sendToPlayer(remainingPlayerId, notice) && !stopping.load()) {
            std::cerr << "Could not notify Player " << remainingPlayerId
                      << " that the room closed.\n";
        }
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Room " << roomId << " closed: Player " << playerId
                  << " " << reason << ".\n";
    }

    return true;
}

void TcpServer::cleanupClient(
    std::uint64_t playerId,
    const std::string& playerName,
    const std::shared_ptr<bingo::network::TcpConnection>& client
) {
    if (playerId != 0) {
        releaseRoom(playerId, playerName, "disconnected from the game");

        std::shared_ptr<ClientSession> session;
        std::size_t remainingPlayers = 0;

        {
            std::lock_guard<std::mutex> lock(playersMutex);

            players.erase(playerId);

            const auto it = clientSessions.find(playerId);

            if (it != clientSessions.end()) {
                session = it->second;
                clientSessions.erase(it);
            }

            remainingPlayers = players.size();
        }

        if (session) {
            std::lock_guard<std::mutex> lock(session->sendMutex);
            session->connection->close();
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);

            std::cout << "Player " << playerId
                      << " removed from player registry.\n";

            std::cout << "Remaining connected players: "
                      << remainingPlayers << '\n';
        }
    }
    else {
        client->close();
    }

    {
        std::lock_guard<std::mutex> lock(activeConnectionsMutex);
        activeConnections.erase(client);
    }
}

} // namespace bingo::server
