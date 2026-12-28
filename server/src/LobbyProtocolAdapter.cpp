#include "bingo/server/LobbyProtocolAdapter.h"

#include "bingo/protocol/Payloads.h"

#include <stdexcept>
#include <utility>

namespace bingo::server {

namespace {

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

bingo::protocol::Message makeGameStartMessage(
    const Room& room,
    const RoomPlayer& recipient,
    const Game& game,
    std::int64_t turnSeconds
) {
    const Game::Board* board = game.getBoard(recipient.playerId);

    if (board == nullptr) {
        throw std::runtime_error("Failed to retrieve player board");
    }

    std::vector<bingo::protocol::PlayerIdentity> players;
    for (const auto& player : room.getPlayers()) {
        players.push_back({player.playerId, player.playerName});
    }

    std::vector<std::vector<int>> boardRows;
    boardRows.reserve(Game::BOARD_SIZE);
    for (const auto& row : *board) {
        boardRows.emplace_back(row.begin(), row.end());
    }

    bingo::protocol::Message message;
    message.type = bingo::protocol::MessageType::GAME_START;
    message.payload = bingo::protocol::GameStartNotification{
        recipient.playerId,
        game.getCurrentPlayerId(),
        std::move(players),
        std::move(boardRows),
        turnSeconds,
        room.getRoomId()
    }.toJson();

    return message;
}

} // namespace

LobbyProtocolAdapter::HandleResult LobbyProtocolAdapter::handle(
    Lobby& lobby,
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request,
    std::int64_t turnSeconds
) {
    HandleResult result;

    const auto appendError = [&](const std::string& message) {
        bingo::protocol::Message error;
        error.type = bingo::protocol::MessageType::ERROR_MESSAGE;
        error.requestId = request.requestId;
        error.payload = bingo::protocol::ErrorResponse{message}.toJson();
        result.outgoingMessages.push_back({playerId, std::move(error)});
    };

    if (request.type == bingo::protocol::MessageType::CREATE_ROOM) {
        const auto roomId = lobby.createRoom({playerId, playerName});

        if (!roomId) {
            appendError(
                "You are already in a room or room creation failed"
            );
            return result;
        }

        bingo::protocol::Message response;
        response.type = bingo::protocol::MessageType::ROOM_CREATED;
        response.requestId = request.requestId;
        response.payload =
            bingo::protocol::RoomSummaryResponse{
                *roomId, 1, Room::MAX_PLAYERS, playerId,
                "success", "Room created successfully"
            }.toJson();
        result.outgoingMessages.push_back({
            playerId, std::move(response)
        });
        return result;
    }

    if (request.type == bingo::protocol::MessageType::JOIN_ROOM) {
        const auto joinRequest =
            bingo::protocol::JoinRoomRequest::fromJson(request.payload);

        if (!joinRequest || !lobby.joinRoom(
                joinRequest->roomId, {playerId, playerName})) {
            appendError(
                "Invalid room ID, room full, or you are already in a room"
            );
            return result;
        }

        const auto joinedRoom = lobby.find(joinRequest->roomId);
        if (!joinedRoom) {
            appendError("The room is no longer available");
            return result;
        }

        bingo::protocol::Message response;
        response.type = bingo::protocol::MessageType::ROOM_JOINED;
        response.requestId = request.requestId;
        response.payload =
            bingo::protocol::RoomSummaryResponse{
                joinRequest->roomId,
                joinedRoom->getPlayerCount(),
                Room::MAX_PLAYERS,
                playerId,
                "success",
                "Joined room successfully"
            }.toJson();
        result.outgoingMessages.push_back({
            playerId, std::move(response)
        });

        for (const auto& roomPlayer : joinedRoom->getPlayers()) {
            if (roomPlayer.playerId == playerId) {
                continue;
            }

            bingo::protocol::Message notice;
            notice.type = bingo::protocol::MessageType::PLAYER_JOINED;
            notice.payload =
                bingo::protocol::PlayerJoinedNotification{
                    playerName, false, joinRequest->roomId, playerId
                }.toJson();
            result.outgoingMessages.push_back({
                roomPlayer.playerId, notice
            });

            notice.payload =
                bingo::protocol::PlayerJoinedNotification{
                    playerName, true, joinRequest->roomId, playerId
                }.toJson();
            result.outgoingMessages.push_back({
                playerId, std::move(notice)
            });
            break;
        }

        return result;
    }

    if (request.type == bingo::protocol::MessageType::PLAYER_READY) {
        if (!lobby.setReady(playerId)) {
            appendError(
                "Cannot mark ready: room missing, room not full, or already ready"
            );
            return result;
        }

        const auto readyRoom = lobby.find(lobby.roomIdOf(playerId));
        if (!readyRoom) {
            appendError("The room is no longer available");
            return result;
        }

        for (const auto& roomPlayer : readyRoom->getPlayers()) {
            bingo::protocol::Message readyMessage;
            readyMessage.type = bingo::protocol::MessageType::PLAYER_READY;
            readyMessage.requestId =
                roomPlayer.playerId == playerId ? request.requestId : 0;
            readyMessage.payload =
                bingo::protocol::PlayerReadyNotification{
                    playerName,
                    readyRoom->getRoomId(),
                    playerId,
                    true
                }.toJson();
            result.outgoingMessages.push_back({
                roomPlayer.playerId, std::move(readyMessage)
            });
        }

        if (readyRoom->game) {
            for (const auto& roomPlayer : readyRoom->getPlayers()) {
                result.outgoingMessages.push_back({
                    roomPlayer.playerId,
                    makeGameStartMessage(
                        *readyRoom, roomPlayer, *readyRoom->game, turnSeconds
                    )
                });
            }

            result.updateTurnClock = true;
            result.turnClockRunning = true;
        }

        return result;
    }

    if (request.type == bingo::protocol::MessageType::LEAVE_ROOM) {
        const auto room = lobby.find(lobby.roomIdOf(playerId));

        if (!room) {
            appendError("You are not in a room");
            return result;
        }

        const std::uint64_t roomId = room->getRoomId();
        const std::uint64_t otherPlayerId = lobby.closeRoomOf(playerId);

        if (otherPlayerId != 0) {
            bingo::protocol::Message notice;
            notice.type = bingo::protocol::MessageType::PLAYER_DISCONNECTED;
            notice.payload =
                bingo::protocol::PlayerDisconnectedNotification{
                    playerName + " left the room",
                    roomId,
                    playerId,
                    playerName
                }.toJson();
            result.outgoingMessages.push_back({
                otherPlayerId, std::move(notice)
            });
            result.resetIdlePlayerId = otherPlayerId;
        }

        bingo::protocol::Message response;
        response.type = bingo::protocol::MessageType::ROOM_LEFT;
        response.requestId = request.requestId;
        response.payload =
            bingo::protocol::StatusResponse{"success", std::nullopt}.toJson();
        result.outgoingMessages.push_back({
            playerId, std::move(response)
        });
        return result;
    }

    const auto state = lobby.find(lobby.roomIdOf(playerId));

    if (!state) {
        if (request.type == bingo::protocol::MessageType::MAKE_MOVE) {
            appendError("You are not in an active game");
        }
        else if (request.type == bingo::protocol::MessageType::REMATCH) {
            appendError("Rematch is unavailable. The game may not be over.");
        }
        else {
            appendError("You are not in an active room");
        }

        return result;
    }

    if (request.type == bingo::protocol::MessageType::MAKE_MOVE) {
        const auto moveRequest =
            bingo::protocol::MakeMoveRequest::fromJson(request.payload);

        if (!moveRequest) {
            appendError("Invalid number. Enter an integer.");
            return result;
        }

        if (!state->game) {
            appendError("You are not in an active game");
            return result;
        }

        const auto move = state->game->makeMove(
            playerId, moveRequest->number);

        if (move.status != Game::MoveStatus::ACCEPTED) {
            appendError(rejectionText(move.status));
            return result;
        }

        const Game& game = *state->game;
        const bool gameOver = game.isGameOver();

        bingo::protocol::Message moveResponse;
        moveResponse.type = bingo::protocol::MessageType::MOVE_RESULT;
        moveResponse.requestId = request.requestId;
        moveResponse.payload =
            bingo::protocol::MoveResultResponse{
                moveRequest->number,
                state->getRoomId(),
                move.nextPlayerId,
                gameOver,
                "success",
                "Move accepted"
            }.toJson();
        result.outgoingMessages.push_back({
            playerId, std::move(moveResponse)
        });

        for (const auto& player : game.getPlayers()) {
            bingo::protocol::Message gameState;
            gameState.type = bingo::protocol::MessageType::GAME_STATE;
            std::vector<std::vector<int>> boardRows;
            boardRows.reserve(Game::BOARD_SIZE);
            for (const auto& row : player.board) {
                boardRows.emplace_back(row.begin(), row.end());
            }

            gameState.payload =
                bingo::protocol::GameStateNotification{
                    playerId,
                    moveRequest->number,
                    move.nextPlayerId,
                    game.getCompletedLines(player.playerId),
                    gameOver,
                    std::move(boardRows),
                    game.getNumberHistory(),
                    state->getRoomId(),
                    player.playerId,
                    game.isTie(),
                    game.getWinnerId()
                }.toJson();
            result.outgoingMessages.push_back({
                player.playerId, std::move(gameState)
            });
        }

        if (gameOver) {
            bingo::protocol::Message gameOverMessage;
            gameOverMessage.type = bingo::protocol::MessageType::GAME_OVER;
            gameOverMessage.payload =
                bingo::protocol::GameOverNotification{
                    game.isTie(), game.getWinnerId(),
                    state->getRoomId(), true
                }.toJson();

            for (const auto& player : game.getPlayers()) {
                result.outgoingMessages.push_back({
                    player.playerId, gameOverMessage
                });
            }
        }

        result.updateTurnClock = true;
        result.turnClockRunning = !gameOver;
        return result;
    }

    if (request.type == bingo::protocol::MessageType::REMATCH) {
        if (request.payload.contains("room_id")) {
            const auto rematchRequest =
                bingo::protocol::RematchRequest::fromJson(request.payload);
            if (!rematchRequest ||
                rematchRequest->roomId != state->getRoomId()) {
                appendError("Invalid rematch room");
                return result;
            }
        }

        const RematchStatus status = lobby.requestRematch(playerId);

        if (status == Lobby::RematchStatus::UNAVAILABLE) {
            appendError("Rematch is unavailable. The game may not be over.");
            return result;
        }

        const bool started = status == Lobby::RematchStatus::STARTED;
        bingo::protocol::Message response;
        response.type = bingo::protocol::MessageType::REMATCH;
        response.requestId = request.requestId;
        response.payload =
            bingo::protocol::RematchNotification{
                started ? "started" : "waiting",
                started ? std::optional<std::string>("Rematch started")
                        : std::optional<std::string>(
                              "Waiting for the other player..."),
                state->getRoomId(), std::nullopt, std::nullopt
            }.toJson();
        result.outgoingMessages.push_back({
            playerId, std::move(response)
        });

        if (started) {
            const Game& game = *state->game;

            for (const auto& player : state->getPlayers()) {
                result.outgoingMessages.push_back({
                    player.playerId,
                    makeGameStartMessage(*state, player, game, turnSeconds)
                });
            }
        }
        else if (status == Lobby::RematchStatus::WAITING) {
            for (const auto& player : state->getPlayers()) {
                if (player.playerId == playerId) {
                    continue;
                }

                bingo::protocol::Message notice;
                notice.type = bingo::protocol::MessageType::REMATCH;
                notice.payload =
                    bingo::protocol::RematchNotification{
                        "waiting", std::nullopt, state->getRoomId(),
                        playerId, playerName
                    }.toJson();
                result.outgoingMessages.push_back({
                    player.playerId, std::move(notice)
                });
            }
        }

        result.gameRestarted = started;
        result.updateTurnClock = started;
        result.turnClockRunning = started;
        return result;
    }

    appendError("Unsupported lobby request");
    return result;
}

std::uint64_t Lobby::lobby.closeRoomOf(std::uint64_t playerId) {
    const std::uint64_t roomId = lobby.roomIdOf(playerId);
    const auto state = lobby.find(roomId);

    if (!state) {
        return 0;
    }

    std::uint64_t otherPlayerId = 0;

    // Unused seats have player ID 0.
    for (const auto& player : state->getPlayers()) {
        if (player.playerId != 0 && player.playerId != playerId) {
            otherPlayerId = player.playerId;
        }
    }

    playerRooms.erase(playerId);
    playerRooms.erase(otherPlayerId);
    roomsById.erase(roomId);

    return otherPlayerId;
}

std::uint64_t Lobby::lobby.roomIdOf(std::uint64_t playerId) const {
    const auto it = playerRooms.lobby.find(playerId);
    return it == playerRooms.end() ? 0 : it->second;
}

std::shared_ptr<Room> Lobby::lobby.find(std::uint64_t roomId) const {
    const auto it = roomsById.lobby.find(roomId);
    return it == roomsById.end() ? nullptr : it->second;
}

std::unordered_set<std::uint64_t> Lobby::waitingPlayers() const {
    std::unordered_set<std::uint64_t> waiting;

    for (const auto& [playerId, roomId] : playerRooms) {
        if (!roomsById.at(roomId)->game) {
            waiting.insert(playerId);
        }
    }

    return waiting;
}

const Lobby::Rooms& Lobby::rooms() const {
    return roomsById;
}

} // namespace bingo::server
