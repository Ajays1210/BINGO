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
// Step 4: Notify the remaining player and clean up the room.
if (playerId != 0) {
    // A move publishes its result after releasing roomMembershipMutex. Join
    // that publication sequence before removing room state, then retain the
    // ordering lock through PLAYER_DISCONNECTED so no stale GAME_STATE can
    // appear after the terminal room notification.
    // Lock order shared with the request handlers is rematch -> move -> room.
    std::unique_lock<std::mutex> rematchPublicationLock(rematchPublicationMutex);
    std::unique_lock<std::mutex> movePublicationLock(movePublicationMutex);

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

            // Get the room before removing the disconnected player.
            const auto room = roomManager.getRoom(roomId);

            if (room.has_value()) {
                for (const auto& roomPlayer : room->getPlayers()) {
                    if (roomPlayer.playerId != playerId) {
                        remainingPlayerId = roomPlayer.playerId;
                    }
                }
            }

            // Remove the disconnected player from the room.
            disconnectedPlayerRemoved =
                roomManager.removePlayerFromRoom(roomId, playerId);

            playerRooms.erase(it);

            // Also release the remaining player's room membership.
            if (remainingPlayerId != 0) {
                remainingPlayerRemoved =
                    roomManager.removePlayerFromRoom(
                        roomId,
                        remainingPlayerId
                    );

                playerRooms.erase(remainingPlayerId);
            }

            // Remove the game associated with this room.
            erasedGameCount = games.erase(roomId);

            // Wake any move handler waiting for GAME_START publication.
            gamesStarting.erase(roomId);

            // Clear any pending rematch requests.
            erasedRematchCount = rematchRequests.erase(roomId);

            // Confirm whether RoomManager deleted the empty room.
            roomDeleted = !roomManager.getRoom(roomId).has_value();
        }
    }

    gameStartupCondition.notify_all();

    // Notify the remaining player only during normal operation.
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

    // Print room and game cleanup results.
    {
        std::lock_guard<std::mutex> lock(outputMutex);

        if (roomId != 0) {
            std::cout << "\n========== ROOM CLEANUP ==========\n";

            std::cout << "Room ID: " << roomId << '\n';

            if (disconnectedPlayerRemoved) {
                std::cout << "Player " << playerId
                          << " removed from room successfully.\n";
            } else {
                std::cout << "WARNING: Could not remove Player "
                          << playerId << " from room.\n";
            }

            if (remainingPlayerId != 0) {
                if (remainingPlayerRemoved) {
                    std::cout << "Player " << remainingPlayerId
                              << " released from room successfully.\n";
                } else {
                    std::cout << "WARNING: Could not release Player "
                              << remainingPlayerId << " from room.\n";
                }
            }

            if (roomDeleted) {
                std::cout << "Room " << roomId
                          << " deleted successfully.\n";
            } else {
                std::cout << "WARNING: Room " << roomId
                          << " still exists.\n";
            }

            if (erasedGameCount > 0) {
                std::cout << "Game state removed successfully.\n";
            } else {
                std::cout << "No active game state found to remove.\n";
            }

            if (erasedRematchCount > 0) {
                std::cout << "Pending rematch requests cleared.\n";
            } else {
                std::cout << "No pending rematch requests found.\n";
            }

            std::cout << "==================================\n\n";
        }
    }

    std::shared_ptr<ClientSession> session;
    std::size_t remainingPlayers;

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
} else {
    client->close();
}

// Remove the connection from the active set after all handler cleanup.
{
    std::lock_guard<std::mutex> lock(activeConnectionsMutex);
    activeConnections.erase(client);
}

}

} // namespace bingo::server
