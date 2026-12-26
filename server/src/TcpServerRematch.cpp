#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Room.h"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bingo::server {

void TcpServer::handleRematch(
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request
) {
    // Keep rematch state changes and their complete outgoing batch ordered.
    // Cleanup takes this mutex before movePublicationMutex and room state.
    std::lock_guard<std::mutex> publicationLock(rematchPublicationMutex);
    // A terminal move may have committed gameOver but still be publishing its
    // final GAME_STATE/GAME_OVER batch. Publish the rematch after that batch.
    std::lock_guard<std::mutex> moveLock(movePublicationMutex);

    bingo::protocol::Message result;
    result.requestId = request.requestId;


                bool validRequest = false;
                bool gameRestarted = false;
                bool gameStarting = false;

                std::uint64_t roomId = 0;

                std::vector<std::uint64_t> roomPlayerIds;

                std::vector<
                    std::pair<
                        std::uint64_t,
                        bingo::protocol::Message
                    >
                > outgoingMessages;

                {
                    std::lock_guard<std::mutex> lock(
                        roomMembershipMutex
                    );

                    const auto membership =
                        playerRooms.find(playerId);

                    if (membership != playerRooms.end()) {
                        roomId = membership->second;

                        const auto gameIt = games.find(roomId);
                        const auto room = roomManager.getRoom(roomId);

                        if (gameIt != games.end() &&
                            room.has_value() &&
                            gameIt->second->isGameOver()) {

                            validRequest = true;

                            const auto& roomPlayers = room->getPlayers();

                            for (const auto& roomPlayer : roomPlayers) {
                                roomPlayerIds.push_back(
                                    roomPlayer.playerId
                                );
                            }

                            // Register this player's rematch request.
                            rematchRequests[roomId].insert(playerId);

                            // Check whether both players requested a rematch.
                            if (rematchRequests[roomId].size() ==
                                Room::MAX_PLAYERS) {

                                const std::size_t nextStartingIndex =
                                    (gameIt->second->getStartingPlayerIndex()
                                     + 1) % Room::MAX_PLAYERS;

                                // Create a fresh game with new boards.
                                auto newGame = std::make_shared<Game>(
                                    roomPlayers,
                                    nextStartingIndex
                                );

                                games[roomId] = newGame;
                                gamesStarting.insert(roomId);
                                gameStarting = true;

                                // Clear the requests for this room.
                                rematchRequests.erase(roomId);

                                gameRestarted = true;

                                // Acknowledge the second rematch request.
                                result.type =
                                    bingo::protocol::MessageType::REMATCH;

                                result.payload = {
                                    {"status", "started"},
                                    {"message", "Rematch started"},
                                    {"room_id", roomId}
                                };

                                outgoingMessages.emplace_back(
                                    playerId,
                                    result
                                );

                                // Prepare the new game player list.
                                nlohmann::json gamePlayers =
                                    nlohmann::json::array();

                                for (const auto& roomPlayer : roomPlayers) {
                                    gamePlayers.push_back({
                                        {"player_id", roomPlayer.playerId},
                                        {"player_name", roomPlayer.playerName}
                                    });
                                }

                                // Prepare a fresh GAME_START for each player.
                                for (const auto& roomPlayer : roomPlayers) {
                                    const Game::Board* board =
                                        newGame->getBoard(
                                            roomPlayer.playerId
                                        );

                                    if (board == nullptr) {
                                        throw std::runtime_error(
                                            "Failed to retrieve rematch board"
                                        );
                                    }

                                    bingo::protocol::Message startMessage;

                                    startMessage.type =
                                        bingo::protocol::MessageType::GAME_START;

                                    startMessage.requestId = 0;

                                    startMessage.payload = {
                                        {"room_id", roomId},
                                        {"player_id", roomPlayer.playerId},
                                        {"players", gamePlayers},
                                        {"board", *board},
                                        {"current_player_id",
                                         newGame->getCurrentPlayerId()}
                                    };

                                    outgoingMessages.emplace_back(
                                        roomPlayer.playerId,
                                        std::move(startMessage)
                                    );
                                }
                            }
                            else {
                                // Only one player has requested a rematch.
                                result.type =
                                    bingo::protocol::MessageType::REMATCH;

                                result.payload = {
                                    {"status", "waiting"},
                                    {"message",
                                     "Waiting for the other player..."},
                                    {"room_id", roomId}
                                };

                                outgoingMessages.emplace_back(
                                    playerId,
                                    result
                                );

                                // Notify both players about the request.
                                bingo::protocol::Message waitingMessage;

                                waitingMessage.type =
                                    bingo::protocol::MessageType::REMATCH;

                                waitingMessage.requestId = 0;

                                waitingMessage.payload = {
                                    {"status", "waiting"},
                                    {"player_id", playerId},
                                    {"player_name", playerName},
                                    {"room_id", roomId}
                                };

                                for (const auto& roomPlayer : roomPlayers) {
                                    outgoingMessages.emplace_back(
                                        roomPlayer.playerId,
                                        waitingMessage
                                    );
                                }
                            }
                        }
                    }
                }

                if (!validRequest) {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message",
                         "Rematch is unavailable. The game may not be over."}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send rematch error"
                        );
                    }

                    return;
                }

                // Send all prepared messages outside the room lock.
                for (const auto& [recipientId, outgoingMessage] :
                     outgoingMessages) {

                    if (!sendToPlayer(recipientId, outgoingMessage)) {
                        throw std::runtime_error(
                            "Failed to send rematch message"
                        );
                    }
                }

                if (gameStarting) {
                    {
                        std::lock_guard<std::mutex> lock(
                            roomMembershipMutex
                        );
                        gamesStarting.erase(roomId);
                    }

                    gameStartupCondition.notify_all();
                }

                {
                    std::lock_guard<std::mutex> lock(outputMutex);

                    if (gameRestarted) {
                        std::cout << "Both players requested a rematch. "
                                  << "New game started in Room "
                                  << roomId << ".\n";
                    }
                    else {
                        std::cout << "Player " << playerId
                                  << " requested a rematch in Room "
                                  << roomId << ".\n";
                    }
                }

                return;
            
}

} // namespace bingo::server
