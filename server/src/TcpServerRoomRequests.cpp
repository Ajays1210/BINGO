#include "bingo/server/TcpServer.h"

#include "bingo/logging/Logger.h"
#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <stdexcept>

namespace bingo::server {

void TcpServer::handleLobbyRequest(
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request
) {
    LockedRoom locked;

    if (request.type == bingo::protocol::MessageType::JOIN_ROOM) {
        const auto joinRequest =
            bingo::protocol::JoinRoomRequest::fromJson(request.payload);

        if (joinRequest) {
            locked = lockRoomById(joinRequest->roomId);
        }
    }
    else if (request.type == bingo::protocol::MessageType::PLAYER_READY ||
             request.type == bingo::protocol::MessageType::LEAVE_ROOM) {
        locked = lockRoomOf(playerId);
    }

    if (request.type == bingo::protocol::MessageType::JOIN_ROOM &&
        locked.id != 0) {
        bool roomHasDisconnectedPlayer = false;
        {
            std::lock_guard<std::mutex> lock(playersMutex);
            for (const auto& roomPlayer : locked.state->getPlayers()) {
                if (roomPlayer.playerId != 0 &&
                    disconnectedPlayers.count(roomPlayer.playerId) != 0) {
                    roomHasDisconnectedPlayer = true;
                    break;
                }
            }
        }

        if (roomHasDisconnectedPlayer) {
            bingo::protocol::Message error;
            error.type = bingo::protocol::MessageType::ERROR_MESSAGE;
            error.requestId = request.requestId;
            error.payload = bingo::protocol::ErrorResponse{
                "The room is temporarily unavailable while a player reconnects"
            }.toJson();
            sendToPlayer(playerId, error);
            return;
        }
    }

    if (request.type == bingo::protocol::MessageType::PLAYER_READY &&
        locked.id != 0) {
        bool playerOffline = false;
        {
            std::lock_guard<std::mutex> lock(playersMutex);
            for (const auto& roomPlayer : locked.state->getPlayers()) {
                if (roomPlayer.playerId != 0 &&
                    disconnectedPlayers.count(roomPlayer.playerId) != 0) {
                    playerOffline = true;
                    break;
                }
            }
        }

        if (playerOffline) {
            bingo::protocol::Message error;
            error.type = bingo::protocol::MessageType::ERROR_MESSAGE;
            error.requestId = request.requestId;
            error.payload = bingo::protocol::ErrorResponse{
                "The room is paused while the other player reconnects"
            }.toJson();
            sendToPlayer(playerId, error);
            return;
        }
    }

    LobbyProtocolAdapter::HandleResult result;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto turnSeconds =
            std::chrono::duration_cast<std::chrono::seconds>(
                config.turnTimeout
            ).count();

        result = LobbyProtocolAdapter::handle(
            lobby,
            playerId,
            playerName,
            request,
            static_cast<std::int64_t>(turnSeconds)
        );
    }

    const bool succeeded =
        !result.outgoingMessages.empty() &&
        result.outgoingMessages.front().message.type !=
            bingo::protocol::MessageType::ERROR_MESSAGE;

    for (const auto& outgoing : result.outgoingMessages) {
        if (sendToPlayer(outgoing.recipientId, outgoing.message)) {
            continue;
        }

        if (outgoing.recipientId == playerId) {
            throw std::runtime_error("Failed to send lobby response");
        }
    }

    if (result.updateTurnClock && locked.id != 0) {
        restartTurnClock(locked, result.turnClockRunning);
    }

    if (result.resetIdlePlayerId != 0) {
        std::lock_guard<std::mutex> lock(playersMutex);
        const auto it = clientSessions.find(result.resetIdlePlayerId);

        if (it != clientSessions.end()) {
            it->second->lastActive.store(
                std::chrono::steady_clock::now().time_since_epoch().count()
            );
        }
    }

    if (!succeeded) {
        return;
    }

    if (request.type == bingo::protocol::MessageType::CREATE_ROOM ||
        request.type == bingo::protocol::MessageType::JOIN_ROOM) {
        const auto summary =
            bingo::protocol::RoomSummaryResponse::fromJson(
                result.outgoingMessages.front().message.payload
            );
        if (!summary) {
            throw std::runtime_error(
                "Lobby generated an invalid room summary response"
            );
        }

        bingo::logging::Logger::info(
            "Player ", playerId,
            (request.type == bingo::protocol::MessageType::CREATE_ROOM
                ? " created room "
                : " joined room "),
            summary->roomId, "."
        );
    }
    else if (request.type == bingo::protocol::MessageType::PLAYER_READY) {
        bingo::logging::Logger::info(
            "Player ", playerId, " is ready in room ", locked.id, "."
        );

        if (result.updateTurnClock) {
            bingo::logging::Logger::info(
                "Both players are ready; game started in room ", locked.id, "."
            );
        }
    }
    else if (request.type == bingo::protocol::MessageType::LEAVE_ROOM) {
        bingo::logging::Logger::info(
            "Room ", locked.id, " closed: player ", playerId, " left."
        );
    }
}

} // namespace bingo::server
