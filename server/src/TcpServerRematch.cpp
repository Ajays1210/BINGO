#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <stdexcept>

namespace bingo::server {

void TcpServer::handleRematch(
    std::uint64_t playerId,
    const std::string& playerName,
    const bingo::protocol::Message& request
) {
    const LockedRoom room = lockRoomOf(playerId);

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

    const bool validRequest =
        !result.outgoingMessages.empty() &&
        result.outgoingMessages.front().message.type ==
            bingo::protocol::MessageType::REMATCH;

    const bool notifiedOpponent = std::any_of(
        result.outgoingMessages.begin(),
        result.outgoingMessages.end(),
        [playerId](const LobbyProtocolAdapter::OutgoingMessage& outgoing) {
            return outgoing.recipientId != playerId &&
                   outgoing.message.type ==
                       bingo::protocol::MessageType::REMATCH;
        }
    );

    for (const auto& outgoing : result.outgoingMessages) {
        if (sendToPlayer(outgoing.recipientId, outgoing.message)) {
            continue;
        }

        if (outgoing.recipientId == playerId) {
            throw std::runtime_error(
                "Failed to send rematch response to requesting player"
            );
        }
    }

    if (!validRequest) {
        return;
    }

    if (result.updateTurnClock && room.id != 0) {
        restartTurnClock(room, result.turnClockRunning);
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);

        if (result.gameRestarted) {
            std::cout << "Both players requested a rematch. "
                      << "New game started in Room "
                      << room.id << ".\n";
        }
        else if (notifiedOpponent) {
            std::cout << "Player " << playerId
                      << " requested a rematch in Room "
                      << room.id << ".\n";
        }
    }
}

} // namespace bingo::server
