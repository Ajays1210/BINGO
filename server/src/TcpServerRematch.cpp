#include "bingo/server/TcpServer.h"

#include "bingo/logging/Logger.h"
#include "bingo/protocol/Message.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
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

    if (result.gameRestarted) {
        bingo::logging::Logger::info(
            "Both players requested a rematch; new game started in room ",
            room.id, "."
        );
    }
    else if (notifiedOpponent) {
        bingo::logging::Logger::info(
            "Player ", playerId, " requested a rematch in room ", room.id, "."
        );
    }
}

} // namespace bingo::server
