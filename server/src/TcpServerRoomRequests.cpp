#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"

#include <chrono>
#include <cstdint>
#include <iostream>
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
            // Keep the target room locked through membership updates and
            // notification delivery so a close cannot overtake the join.
            locked = lockRoomById(joinRequest->roomId);
        }
    }
    else if (request.type == bingo::protocol::MessageType::PLAYER_READY ||
             request.type == bingo::protocol::MessageType::LEAVE_ROOM) {
        locked = lockRoomOf(playerId);
    }

    LobbyProtocolAdapter::HandleResult result;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto turnSeconds =
            std::chrono::duration_cast<std::chrono::seconds>(
                turnTimeout
            ).count();

        result = LobbyProtocolAdapter::handle(lobby, 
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

        // The requesting player's failed response ends their connection.
        // A failed opponent notification must not punish the requester.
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

    std::lock_guard<std::mutex> lock(outputMutex);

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

        std::cout << "Player " << playerId
                  << (request.type == bingo::protocol::MessageType::CREATE_ROOM
                          ? " created Room "
                          : " joined Room ")
                  << summary->roomId << ".\n";
    }
    else if (request.type == bingo::protocol::MessageType::PLAYER_READY) {
        std::cout << "Player " << playerId << " is ready in Room "
                  << locked.id << ".\n";

        if (result.updateTurnClock) {
            std::cout << "Both players are ready. Game started in Room "
                      << locked.id << ".\n";
        }
    }
    else if (request.type == bingo::protocol::MessageType::LEAVE_ROOM) {
        std::cout << "Room " << locked.id << " closed: Player "
                  << playerId << " left the room.\n";
    }
}

} // namespace bingo::server
