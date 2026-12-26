
#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/Room.h"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>

namespace bingo::server {

void TcpServer::cleanupClient(
    std::uint64_t playerId,
    const std::string& playerName,
    const std::shared_ptr<bingo::network::TcpConnection>& client
) {
    if (playerId != 0) {
        // Serialize disconnect cleanup after any active READY publication.
        // The complete lock order is:
        // ready -> rematch -> move -> room membership.
        std::unique_lock<std::mutex> readyPublicationLock(
            readyPublicationMutex
        );
        std::unique_lock<std::mutex> rematchPublicationLock(
            rematchPublicationMutex
        );
        std::unique_lock<std::mutex> movePublicationLock(
            movePublicationMutex
        );

        std::uint64_t roomId = 0;
        std::uint64_t remainingPlayerId = 0;

        bool disconnectedPlayerRemoved = false;
        bool remainingPlayerRemoved = false;
        bool roomDeleted = false;

        std::size_t erasedGameCount = 0;
        std::size_t erasedRematchCount = 0;

        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);

            const auto it = playerRooms.find(playerId);

            if (it != playerRooms.end()) {
                roomId = it->second;

                const auto room = roomManager.getRoom(roomId);

                if (room.has_value()) {
                    for (const auto& roomPlayer : room->getPlayers()) {
                        if (roomPlayer.playerId != playerId) {
                            remainingPlayerId = roomPlayer.playerId;
                        }
                    }
                }

                disconnectedPlayerRemoved =
                    roomManager.removePlayerFromRoom(roomId, playerId);

                playerRooms.erase(it);

                if (remainingPlayerId != 0) {
                    remainingPlayerRemoved =
                        roomManager.removePlayerFromRoom(
                            roomId,
                            remainingPlayerId
                        );

                    playerRooms.erase(remainingPlayerId);
                }

                erasedGameCount = games.erase(roomId);
                gamesStarting.erase(roomId);
                erasedRematchCount = rematchRequests.erase(roomId);

                roomDeleted = !roomManager.getRoom(roomId).has_value();
            }
        }

        gameStartupCondition.notify_all();

        if (remainingPlayerId != 0 && !stopping.load()) {
            bingo::protocol::Message disconnectMessage;
            disconnectMessage.type =
                bingo::protocol::MessageType::PLAYER_DISCONNECTED;
            disconnectMessage.requestId = 0;
            disconnectMessage.payload = {
                {"room_id", roomId},
                {"player_id", playerId},
                {"player_name", playerName},
                {"message", playerName + " disconnected from the game"}
            };

            if (!sendToPlayer(remainingPlayerId, disconnectMessage) &&
                !stopping.load()) {
                std::cerr << "Could not notify Player "
                          << remainingPlayerId
                          << " about the disconnection.\n";
            }
        }

        movePublicationLock.unlock();
        rematchPublicationLock.unlock();
        readyPublicationLock.unlock();

        {
            std::lock_guard<std::mutex> lock(outputMutex);

            if (roomId != 0) {
                std::cout << "\n========== ROOM CLEANUP ==========\n";
                std::cout << "Room ID: " << roomId << '\n';

                if (disconnectedPlayerRemoved) {
                    std::cout << "Player " << playerId
                              << " removed from room successfully.\n";
                }
                else {
                    std::cout << "WARNING: Could not remove Player "
                              << playerId << " from room.\n";
                }

                if (remainingPlayerId != 0) {
                    if (remainingPlayerRemoved) {
                        std::cout << "Player " << remainingPlayerId
                                  << " released from room successfully.\n";
                    }
                    else {
                        std::cout << "WARNING: Could not release Player "
                                  << remainingPlayerId << " from room.\n";
                    }
                }

                if (roomDeleted) {
                    std::cout << "Room " << roomId
                              << " deleted successfully.\n";
                }
                else {
                    std::cout << "WARNING: Room " << roomId
                              << " still exists.\n";
                }

                if (erasedGameCount > 0) {
                    std::cout << "Game state removed successfully.\n";
                }
                else {
                    std::cout << "No active game state found to remove.\n";
                }

                if (erasedRematchCount > 0) {
                    std::cout << "Pending rematch requests cleared.\n";
                }
                else {
                    std::cout << "No pending rematch requests found.\n";
                }

                std::cout << "==================================\n\n";
            }
        }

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
