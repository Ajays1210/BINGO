#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"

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
    if (request.type == bingo::protocol::MessageType::CREATE_ROOM ||
        request.type == bingo::protocol::MessageType::JOIN_ROOM ||
        request.type == bingo::protocol::MessageType::PLAYER_READY) {
        handleLobbyRequest(playerId, playerName, request);
        return;
    }

    bingo::protocol::Message result;
    result.requestId = request.requestId;

    if (request.type == bingo::protocol::MessageType::REMATCH) {
        handleRematch(playerId, playerName, request);
        return;
    }
    else if (request.type == bingo::protocol::MessageType::MAKE_MOVE) {
        handleMove(playerId, request);
        return;
    }
    else if (request.type == bingo::protocol::MessageType::LEAVE_ROOM) {
        handleLobbyRequest(playerId, playerName, request);
        return;
    }
    else {
        result.type = bingo::protocol::MessageType::ERROR_MESSAGE;
        result.payload = bingo::protocol::ErrorResponse{
            "Unsupported request"
        }.toJson();
    }

    if (!sendToPlayer(playerId, result)) {
        throw std::runtime_error("Failed to send response to client");
    }
}

} // namespace bingo::server
