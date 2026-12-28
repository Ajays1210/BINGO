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
    const LockedRoom locked = lockRoomOf(playerId);

    bingo::protocol::Message result;
    result.requestId = request.requestId;

    bool validRequest = false;
    bool gameRestarted = false;

    const std::uint64_t roomId = locked.id;

    std::vector<
        std::pair<std::uint64_t, bingo::protocol::Message>
    > outgoingMessages;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        if (roomId != 0) {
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

                    // Prepare every GAME_START message before replacing
                    // the active game.
                    for (const auto& roomPlayer : roomPlayers) {
                        const Game::Board* board =
                            newGame->getBoard(roomPlayer.playerId);

                        if (board == nullptr) {
                            throw std::runtime_error(
                                "Failed to retrieve rematch board"
                            );
                        }

                        outgoingMessages.emplace_back(
                            roomPlayer.playerId,
                            makeGameStart(*room, roomPlayer.playerId, *board,
                                          newGame->getCurrentPlayerId())
                        );
                    }

                    // All message preparation succeeded. Commit.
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

                    // Only the opponent: the requester already has a reply.
                    for (const auto& roomPlayer : roomPlayers) {
                        if (roomPlayer.playerId != playerId) {
                            outgoingMessages.emplace_back(
                                roomPlayer.playerId,
                                waitingMessage
                            );
                        }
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

    if (gameRestarted) {
        restartTurnClock(locked, true);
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
}

} // namespace bingo::server