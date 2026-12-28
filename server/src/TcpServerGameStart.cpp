#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Room.h"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bingo::server {

bingo::protocol::Message TcpServer::makeGameStart(
    const std::array<RoomPlayer, Room::MAX_PLAYERS>& players,
    std::uint64_t roomId,
    std::uint64_t recipientId,
    const Game::Board& board,
    std::uint64_t currentPlayerId
) const {
    nlohmann::json gamePlayers = nlohmann::json::array();

    for (const auto& roomPlayer : players) {
        gamePlayers.push_back({
            {"player_id", roomPlayer.playerId},
            {"player_name", roomPlayer.playerName}
        });
    }

    bingo::protocol::Message message;
    message.type = bingo::protocol::MessageType::GAME_START;
    message.payload = {
        {"room_id", roomId},
        {"player_id", recipientId},
        {"players", gamePlayers},
        {"board", board},
        {"current_player_id", currentPlayerId},
        {"turn_seconds",
         std::chrono::duration_cast<std::chrono::seconds>(
             turnTimeout
         ).count()}
    };

    return message;
}

void TcpServer::handlePlayerReady(
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request
) {
    const LockedRoom locked = lockRoomOf(playerId);

    bingo::protocol::Message result;
    result.requestId = request.requestId;

    bool success = false;
    bool gameStarting = false;
    const std::uint64_t roomId = locked.id;
    std::uint64_t currentPlayerId = 0;
    std::optional<std::array<RoomPlayer, Room::MAX_PLAYERS>> roomPlayers;
    std::array<Game::Board, Room::MAX_PLAYERS> boards{};

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);

        if (roomId != 0) {
            success = lobby.setReady(playerId);
        }

        if (success) {
            roomPlayers = locked.state->getPlayers();

            if (const auto& game = locked.state->game) {
                currentPlayerId = game->getCurrentPlayerId();

                for (std::size_t i = 0; i < Room::MAX_PLAYERS; ++i) {
                    const Game::Board* board =
                        game->getBoard(roomPlayers->at(i).playerId);

                    if (board == nullptr) {
                        throw std::runtime_error(
                            "Failed to retrieve player board"
                        );
                    }

                    boards[i] = *board;
                }

                gameStarting = true;
            }
        }
    }

    if (!success || !roomPlayers.has_value()) {
        result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
        result.payload = {
            {"message",
             "Cannot mark ready: room missing, room not full, or already ready"}
        };

        if (!sendToPlayer(playerId, result)) {
            throw std::runtime_error("Failed to send READY error response");
        }

        return;
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Player " << playerId
                  << " is ready in Room " << roomId << ".\n";
    }

    std::vector<std::pair<std::uint64_t, bingo::protocol::Message>>
        readyMessages;

    // Publish both READY notifications before any GAME_START messages.
    for (const auto& roomPlayer : *roomPlayers) {
        bingo::protocol::Message readyMessage;
        readyMessage.type = bingo::protocol::MessageType::PLAYER_READY;
        readyMessage.requestId =
            roomPlayer.playerId == playerId ? request.requestId : 0;
        readyMessage.payload = {
            {"room_id", roomId},
            {"player_id", playerId},
            {"player_name", playerName},
            {"ready", true}
        };

        readyMessages.emplace_back(
            roomPlayer.playerId,
            std::move(readyMessage)
        );
    }

    for (const auto& [recipientId, readyMessage] : readyMessages) {
        sendToPlayer(recipientId, readyMessage);
    }

    if (gameStarting) {
        for (std::size_t i = 0; i < Room::MAX_PLAYERS; ++i) {
            const std::uint64_t recipientId = roomPlayers->at(i).playerId;

            // A failed send means that player is disconnecting; their
            // cleanup removes the room. The healthy requester stays.
            sendToPlayer(recipientId, makeGameStart(
                *roomPlayers, roomId, recipientId, boards[i], currentPlayerId));
        }

        restartTurnClock(locked, true);
    }

    if (gameStarting) {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Both players are ready. "
                  << "Game started in Room " << roomId << ".\n";
        std::cout << "Game boards sent to both players.\n";
    }
}

} // namespace bingo::server