#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <iostream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bingo::server {

void TcpServer::handleMove(
    std::uint64_t playerId,
    const bingo::protocol::Message& request
) {
    // Game history is mutated under roomMembershipMutex, but the corresponding
    // notifications are sent after releasing it. Serialize the whole operation
    // so a later move cannot publish a newer snapshot before this one publishes.
    std::lock_guard<std::mutex> publicationLock(movePublicationMutex);

    bingo::protocol::Message result;
    result.requestId = request.requestId;


                bool validNumber = false;
                int calledNumber = 0;

                if (request.payload.contains("number")) {
                    const auto& numberValue =
                        request.payload["number"];

                    if (numberValue.is_number_unsigned()) {
                        const std::uint64_t value =
                            numberValue.get<std::uint64_t>();

                        if (value <=
                            static_cast<std::uint64_t>(
                                std::numeric_limits<int>::max()
                            )) {

                            calledNumber = static_cast<int>(value);
                            validNumber = true;
                        }
                    }
                    else if (numberValue.is_number_integer()) {
                        const std::int64_t value =
                            numberValue.get<std::int64_t>();

                        if (value >=
                                std::numeric_limits<int>::min() &&
                            value <=
                                std::numeric_limits<int>::max()) {

                            calledNumber = static_cast<int>(value);
                            validNumber = true;
                        }
                    }
                }

                if (!validNumber) {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message", "Invalid number. Enter an integer."}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send invalid move response"
                        );
                    }

                    return;
                }

                bool gameFound = false;
                bool moveAccepted = false;

                std::uint64_t roomId = 0;
                Game::MoveResult moveResult;

                std::vector<
                    std::pair<
                        std::uint64_t,
                        bingo::protocol::Message
                    >
                > stateMessages;

                {
                    // Wait for both GAME_START messages to be sent before
                    // admitting a move. The condition wait releases this
                    // mutex so startup and disconnect cleanup can proceed.
                    std::unique_lock<std::mutex> lock(roomMembershipMutex);

                    const auto membership = playerRooms.find(playerId);

                    if (membership != playerRooms.end()) {
                        roomId = membership->second;

                        gameStartupCondition.wait(lock, [this, roomId]() {
                            return gamesStarting.find(roomId) ==
                                       gamesStarting.end() ||
                                   stopping.load();
                        });

                        if (stopping.load()) {
                            return;
                        }

                        const auto currentMembership =
                            playerRooms.find(playerId);
                        const auto gameIt = games.find(roomId);

                        if (currentMembership != playerRooms.end() &&
                            currentMembership->second == roomId &&
                            gameIt != games.end()) {
                            gameFound = true;

                            moveResult = gameIt->second->makeMove(
                                playerId,
                                calledNumber
                            );

                            if (moveResult.status ==
                                Game::MoveStatus::ACCEPTED) {

                                const auto room =
                                    roomManager.getRoom(roomId);

                                if (room.has_value()) {
                                    moveAccepted = true;

                                    const auto& history =
                                        gameIt->second->getNumberHistory();

                                    for (const auto& roomPlayer :
                                         room->getPlayers()) {

                                        const Game::Board* board =
                                            gameIt->second->getBoard(
                                                roomPlayer.playerId
                                            );

                                        if (board == nullptr) {
                                            throw std::runtime_error(
                                                "Failed to retrieve board after move"
                                            );
                                        }

                                        bingo::protocol::Message stateMessage;

                                        stateMessage.type =
                                            bingo::protocol::MessageType::GAME_STATE;

                                        stateMessage.requestId = 0;

                                        const auto completedLines =
                                            gameIt->second->getCompletedLines(
                                                roomPlayer.playerId
                                            );

                                        stateMessage.payload = {
                                            {"room_id", roomId},
                                            {"player_id", roomPlayer.playerId},
                                            {"caller_player_id", playerId},
                                            {"called_number", calledNumber},
                                            {"number_history", history},
                                            {"board", *board},
                                            {"completed_lines", completedLines},
                                            {"next_player_id",
                                             moveResult.nextPlayerId},
                                            {"game_over", moveResult.gameOver},
                                            {"tie", moveResult.tie},
                                            {"winner_id",
                                             moveResult.winnerId.has_value()
                                                 ? nlohmann::json(
                                                       *moveResult.winnerId
                                                   )
                                                 : nlohmann::json(nullptr)}
                                        };

                                        stateMessages.emplace_back(
                                            roomPlayer.playerId,
                                            std::move(stateMessage)
                                        );
                                    }
                                }
                            }
                        }
                    }
                }

                if (!gameFound) {
                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message", "You are not in an active game"}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send move error response"
                        );
                    }

                    return;
                }

                if (!moveAccepted) {
                    std::string errorMessage;

                    switch (moveResult.status) {
                        case Game::MoveStatus::GAME_ALREADY_OVER:
                            errorMessage = "The game is already over";
                            break;

                        case Game::MoveStatus::UNKNOWN_PLAYER:
                            errorMessage = "Unknown player";
                            break;

                        case Game::MoveStatus::NOT_YOUR_TURN:
                            errorMessage = "It is not your turn";
                            break;

                        case Game::MoveStatus::INVALID_NUMBER:
                            errorMessage =
                                "Invalid number. Enter a number from 1 to 25";
                            break;

                        case Game::MoveStatus::NUMBER_ALREADY_CALLED:
                            errorMessage = "That number has already been called";
                            break;

                        case Game::MoveStatus::ACCEPTED:
                            errorMessage = "Move could not be processed";
                            break;
                    }

                    result.type =
                        bingo::protocol::MessageType::ERROR_MESSAGE;

                    result.payload = {
                        {"message", errorMessage}
                    };

                    if (!sendToPlayer(playerId, result)) {
                        throw std::runtime_error(
                            "Failed to send move rejection response"
                        );
                    }

                    return;
                }

                // First acknowledge the accepted move to its sender.
                result.type =
                    bingo::protocol::MessageType::MOVE_RESULT;

                result.payload = {
                    {"status", "success"},
                    {"message", "Move accepted"},
                    {"room_id", roomId},
                    {"called_number", calledNumber},
                    {"next_player_id", moveResult.nextPlayerId},
                    {"game_over", moveResult.gameOver}
                };

                if (!sendToPlayer(playerId, result)) {
                    throw std::runtime_error(
                        "Failed to send MOVE_RESULT"
                    );
                }

                // Broadcast the updated state to both players.
                for (const auto& [recipientId, stateMessage] :
                     stateMessages) {

                    if (!sendToPlayer(recipientId, stateMessage)) {
                        throw std::runtime_error(
                            "Failed to broadcast GAME_STATE"
                        );
                    }
                }

                // Broadcast the final result if the game has ended.
                if (moveResult.gameOver) {
                    bingo::protocol::Message gameOverMessage;

                    gameOverMessage.type =
                        bingo::protocol::MessageType::GAME_OVER;

                    gameOverMessage.requestId = 0;

                    gameOverMessage.payload = {
                        {"room_id", roomId},
                        {"game_over", true},
                        {"tie", moveResult.tie},
                        {"winner_id",
                         moveResult.winnerId.has_value()
                             ? nlohmann::json(*moveResult.winnerId)
                             : nlohmann::json(nullptr)}
                    };

                    for (const auto& [recipientId, stateMessage] :
                         stateMessages) {

                        (void)stateMessage;

                        if (!sendToPlayer(
                            recipientId,
                            gameOverMessage
                        )) {
                            throw std::runtime_error(
                                "Failed to broadcast GAME_OVER"
                            );
                        }
                    }
                }

                {
                    std::lock_guard<std::mutex> lock(outputMutex);

                    std::cout << "Player " << playerId
                              << " called number "
                              << calledNumber
                              << " in Room " << roomId << ".\n";

                    if (moveResult.gameOver) {
                        if (moveResult.tie) {
                            std::cout << "Game ended in a tie.\n";
                        }
                        else {
                            std::cout << "Player "
                                      << *moveResult.winnerId
                                      << " won the game!\n";
                        }
                    }
                    else {
                        std::cout << "Next turn: Player "
                                  << moveResult.nextPlayerId
                                  << ".\n";
                    }
                }

                return;
            
}

} // namespace bingo::server
