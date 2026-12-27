#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <iostream>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bingo::server {

namespace {

std::optional<int> readNumber(const nlohmann::json& payload) {
    if (!payload.contains("number") ||
        !payload["number"].is_number_integer()) {
        return std::nullopt;
    }

    const auto& value = payload["number"];

    if (value.is_number_unsigned() &&
        value.get<std::uint64_t>() > static_cast<std::uint64_t>(
            std::numeric_limits<int>::max())) {
        return std::nullopt;
    }

    const auto number = value.get<std::int64_t>();

    if (number < std::numeric_limits<int>::min() ||
        number > std::numeric_limits<int>::max()) {
        return std::nullopt;
    }

    return static_cast<int>(number);
}

const char* rejectionText(Game::MoveStatus status) {
    switch (status) {
        case Game::MoveStatus::GAME_ALREADY_OVER:
            return "The game is already over";
        case Game::MoveStatus::UNKNOWN_PLAYER:
            return "Unknown player";
        case Game::MoveStatus::NOT_YOUR_TURN:
            return "It is not your turn";
        case Game::MoveStatus::INVALID_NUMBER:
            return "Invalid number. Enter a number from 1 to 25";
        case Game::MoveStatus::NUMBER_ALREADY_CALLED:
            return "That number has already been called";
        case Game::MoveStatus::ACCEPTED:
            break;
    }

    return "Move could not be processed";
}

nlohmann::json winnerOf(const Game& game) {
    const auto winner = game.getWinnerId();
    return winner ? nlohmann::json(*winner) : nlohmann::json(nullptr);
}

} // namespace

void TcpServer::sendError(
    std::uint64_t playerId,
    std::uint64_t requestId,
    const std::string& text
) {
    bingo::protocol::Message error;
    error.type = bingo::protocol::MessageType::ERROR_MESSAGE;
    error.requestId = requestId;
    error.payload = {{"message", text}};

    if (!sendToPlayer(playerId, error)) {
        throw std::runtime_error("Failed to send error response");
    }
}

void TcpServer::handleMove(
    std::uint64_t playerId,
    const bingo::protocol::Message& request
) {
    const auto number = readNumber(request.payload);

    if (!number) {
        sendError(playerId, request.requestId,
                  "Invalid number. Enter an integer.");
        return;
    }

    const LockedRoom room = lockRoomOf(playerId);
    std::optional<Game::MoveResult> move;

    if (room.id != 0) {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto game = games.find(room.id);

        if (game != games.end()) {
            move = game->second->makeMove(playerId, *number);
        }
    }

    if (!move) {
        sendError(playerId, request.requestId,
                  "You are not in an active game");
        return;
    }

    if (move->status != Game::MoveStatus::ACCEPTED) {
        sendError(playerId, request.requestId, rejectionText(move->status));
        return;
    }

    publishMove(room, playerId, *number, request.requestId,
                move->nextPlayerId);
    restartTurnClock(room, !move->gameOver);
}

void TcpServer::publishMove(
    const LockedRoom& room,
    std::uint64_t callerId,
    int calledNumber,
    std::uint64_t requestId,
    std::uint64_t nextTurnId
) {
    bingo::protocol::Message result;
    bingo::protocol::Message gameOverMessage;
    std::vector<std::pair<std::uint64_t, bingo::protocol::Message>> states;
    bool gameOver = false;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const Game& game = *games.at(room.id);
        gameOver = game.isGameOver();

        result.type = bingo::protocol::MessageType::MOVE_RESULT;
        result.requestId = requestId;
        result.payload = {
            {"status", "success"},
            {"message", "Move accepted"},
            {"room_id", room.id},
            {"called_number", calledNumber},
            {"next_player_id", nextTurnId},
            {"game_over", gameOver}
        };

        for (const auto& player : game.getPlayers()) {
            bingo::protocol::Message state;
            state.type = bingo::protocol::MessageType::GAME_STATE;
            state.payload = {
                {"room_id", room.id},
                {"player_id", player.playerId},
                {"caller_player_id", callerId},
                {"called_number", calledNumber},
                {"number_history", game.getNumberHistory()},
                {"board", player.board},
                {"completed_lines", game.getCompletedLines(player.playerId)},
                {"next_player_id", nextTurnId},
                {"game_over", gameOver},
                {"tie", game.isTie()},
                {"winner_id", winnerOf(game)}
            };
            states.emplace_back(player.playerId, std::move(state));
        }

        gameOverMessage.type = bingo::protocol::MessageType::GAME_OVER;
        gameOverMessage.payload = {
            {"room_id", room.id},
            {"game_over", true},
            {"tie", game.isTie()},
            {"winner_id", winnerOf(game)}
        };
    }

    // A failed send to the caller ends the caller's connection. A failed send
    // to the opponent must not.
    const auto deliver = [this, callerId](
        std::uint64_t recipient,
        const bingo::protocol::Message& message
    ) {
        if (!sendToPlayer(recipient, message) && recipient == callerId) {
            throw std::runtime_error("Failed to send move to its caller");
        }
    };

    deliver(callerId, result);

    for (const auto& [recipient, state] : states) {
        deliver(recipient, state);
    }

    if (gameOver) {
        for (const auto& entry : states) {
            deliver(entry.first, gameOverMessage);
        }
    }

    std::lock_guard<std::mutex> lock(outputMutex);
    std::cout << "Player " << callerId << " called number " << calledNumber
              << " in Room " << room.id << ".\n";
}

} // namespace bingo::server
