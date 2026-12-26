
#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Room.h"

#include <nlohmann/json.hpp>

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
    std::lock_guard<std::mutex> publicationLock(rematchPublicationMutex);
    std::lock_guard<std::mutex> moveLock(movePublicationMutex);

    bingo::protocol::Message result;
    result.requestId = request.requestId;

    bool validRequest = false;
    bool gameRestarted = false;
    bool gameStarting = false;

    std::uint64_t roomId = 0;

    std::vector<
        std::pair<std::uint64_t, bingo::protocol::Message>
    > outgoingMessages;

    // Releases the startup marker whenever startup publication fails.
    const auto completeGameStartup = [this, &gameStarting, &roomId]() {
        if (!gameStarting) {
            return;
        }

        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);
            gamesStarting.erase(roomId);
        }

        gameStarting = false;
        gameStartupCondition.notify_all();
    };

    try {
        {
            std::lock_guard<std::mutex> lock(roomMembershipMutex);

            const auto membership = playerRooms.find(playerId);

            if (membership != playerRooms.end()) {
                roomId = membership->second;

                const auto gameIt = games.find(roomId);
                const auto room = roomManager.getRoom(roomId);

                if (gameIt != games.end() &&
                    room.has_value() &&
                    gameIt->second->isGameOver()) {

                    validRequest = true;

                    const auto& roomPlayers = room->getPlayers();

                    rematchRequests[roomId].insert(playerId);

                    if (rematchRequests[roomId].size() ==
                        Room::MAX_PLAYERS) {

                        const std::size_t nextStartingIndex =
                            (gameIt->second->getStartingPlayerIndex() + 1) %
                            Room::MAX_PLAYERS;

                        auto newGame = std::make_shared<Game>(
                            roomPlayers,
                            nextStartingIndex
                        );

                        result.type =
                            bingo::protocol::MessageType::REMATCH;

                        result.payload = {
                            {"status", "started"},
                            {"message", "Rematch started"},
                            {"room_id", roomId}
                        };

                        outgoingMessages.emplace_back(playerId, result);

                        nlohmann::json gamePlayers =
                            nlohmann::json::array();

                        for (const auto& roomPlayer : roomPlayers) {
                            gamePlayers.push_back({
                                {"player_id", roomPlayer.playerId},
                                {"player_name", roomPlayer.playerName}
                            });
                        }

                        // Prepare every GAME_START message before publishing
                        // the startup marker or replacing the active game.
                        for (const auto& roomPlayer : roomPlayers) {
                            const Game::Board* board =
                                newGame->getBoard(roomPlayer.playerId);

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

                        // All message preparation succeeded. Now publish
                        // the startup marker and commit the new game.
                        gamesStarting.insert(roomId);
                        gameStarting = true;

                        games[roomId] = newGame;
                        rematchRequests.erase(roomId);

                        gameRestarted = true;
                    }
                    else {
                        result.type =
                            bingo::protocol::MessageType::REMATCH;

                        result.payload = {
                            {"status", "waiting"},
                            {"message",
                             "Waiting for the other player..."},
                            {"room_id", roomId}
                        };

                        outgoingMessages.emplace_back(playerId, result);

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

        for (const auto& [recipientId, outgoingMessage] :
             outgoingMessages) {

            if (sendToPlayer(recipientId, outgoingMessage)) {
                continue;
            }

            // Release startup state before normal client cleanup runs.
            completeGameStartup();

            // A failed send to the requester means its own connection
            // is gone, so normal handler cleanup should run.
            if (recipientId == playerId) {
                throw std::runtime_error(
                    "Failed to send rematch response to requesting player"
                );
            }

            // The opponent is likely disconnecting. Do not disconnect
            // the healthy requester because of the opponent's failure.
            if (outgoingMessage.type ==
                bingo::protocol::MessageType::GAME_START) {
                return;
            }

            // A waiting notification to the opponent is nonessential.
        }

        completeGameStartup();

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
    }
    catch (...) {
        // Also handles exceptions during message construction and
        // game replacement, not just failures during network sends.
        completeGameStartup();
        throw;
    }
}

} // namespace bingo::server
