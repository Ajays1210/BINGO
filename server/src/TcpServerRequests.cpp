#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace bingo::server {

void TcpServer::processClientRequest(
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request
) {
    if (request.requestId == 0) {
        throw std::runtime_error(
            "Client request ID cannot be zero"
        );
    }
    bingo::protocol::Message result;
    result.requestId = request.requestId;

    if (request.type == bingo::protocol::MessageType::CREATE_ROOM) {
        handleCreateRoom(playerId, playerName, result);
    }
    else if (request.type == bingo::protocol::MessageType::JOIN_ROOM) {
        handleJoinRoom(playerId, playerName, request, result);
        return;
    }
    else if (request.type == bingo::protocol::MessageType::PLAYER_READY) {
        handlePlayerReady(playerId, playerName, request);
        return;
    }
    else if (request.type == bingo::protocol::MessageType::REMATCH) {
        handleRematch(playerId, playerName, request);
        return;
    }
    else if (request.type == bingo::protocol::MessageType::MAKE_MOVE) {
        handleMove(playerId, request);
        return;
    }
    else if (request.type == bingo::protocol::MessageType::LEAVE_ROOM) {
        if (releaseRoom(playerId, playerName, "left the room")) {
            result.type = bingo::protocol::MessageType::ROOM_LEFT;
            result.payload = {{"status", "success"}};
        }
        else {
            result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
            result.payload = {{"message", "You are not in a room"}};
        }
    }
    else {
        result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
        result.payload = {{"message", "Unsupported request"}};
    }

    if (!sendToPlayer(playerId, result)) {
        throw std::runtime_error("Failed to send response to client");
    }
}

} // namespace bingo::server
