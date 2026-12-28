#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Room.h"

#include <cstddef>
#include <cstdint>
#include <iostream>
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
    bool newVote = false;

    const std::uint64_t roomId = locked.id;

    std::vector<
        std::pair<std::uint64_t, bingo::protocol::Message>
    > outgoingMessages;

    if (locked.id != 0) {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto status = lobby.requestRematch(playerId);

        validRequest = status != Lobby::RematchStatus::UNAVAILABLE;
        gameRestarted = status == Lobby::RematchStatus::STARTED;
        newVote = status == Lobby::RematchStatus::WAITING;

        if (validRequest) {
            const Room& room = *locked.state;

            result.type = bingo::protocol::MessageType::REMATCH;
            result.payload = {
                {"status", gameRestarted ? "started" : "waiting"},
                {"message", gameRestarted
                    ? "Rematch started"
                    : "Waiting for the other player..."},
                {"room_id", roomId}
            };
            outgoingMessages.emplace_back(playerId, result);

            for (const auto& roomPlayer : room.getPlayers()) {
                if (gameRestarted) {
                    const auto& game = locked.state->game;
                    const Game::Board* board =
                        game->getBoard(roomPlayer.playerId);

                    if (board == nullptr) {
                        throw std::runtime_error(
                            "Failed to retrieve rematch board");
                    }

                    outgoingMessages.emplace_back(
                        roomPlayer.playerId,
                        makeGameStart(
                            room.getPlayers(),
                            room.getRoomId(),
                            roomPlayer.playerId,
                            *board,
                            game->getCurrentPlayerId()
                        ));
                }
                else if (newVote && roomPlayer.playerId != playerId) {
                    // Only the first vote from a player notifies the opponent.
                    bingo::protocol::Message notice;
                    notice.type = bingo::protocol::MessageType::REMATCH;
                    notice.payload = {
                        {"status", "waiting"},
                        {"player_id", playerId},
                        {"player_name", playerName},
                        {"room_id", roomId}
                    };
                    outgoingMessages.emplace_back(roomPlayer.playerId, notice);
                }
            }
        }
    }

    if (!validRequest) {
        result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
        result.payload = {
            {"message",
             "Rematch is unavailable. The game may not be over."}
        };

        if (!sendToPlayer(playerId, result)) {
            throw std::runtime_error("Failed to send rematch error");
        }

        return;
    }

    for (const auto& [recipientId, outgoingMessage] :
         outgoingMessages) {
        if (sendToPlayer(recipientId, outgoingMessage)) {
            continue;
        }

        // A failed send to the requester means its own connection is gone,
        // so normal handler cleanup should run.
        if (recipientId == playerId) {
            throw std::runtime_error(
                "Failed to send rematch response to requesting player");
        }

        // The opponent is likely disconnecting. Do not disconnect the
        // healthy requester because of the opponent's failed notification.
        if (outgoingMessage.type ==
            bingo::protocol::MessageType::GAME_START) {
            return;
        }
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
        else if (newVote) {
            std::cout << "Player " << playerId
                      << " requested a rematch in Room "
                      << roomId << ".\n";
        }
    }
}

} // namespace bingo::server
