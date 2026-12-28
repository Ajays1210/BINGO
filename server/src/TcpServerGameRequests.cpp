#include "bingo/server/TcpServer.h"

#include "bingo/protocol/Message.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <stdexcept>

namespace bingo::server {

void TcpServer::handleMove(
    std::uint64_t playerId,
    const bingo::protocol::Message& request
) {
    // Keep the room locked while Lobby updates the game and creates the
    // ordered outgoing messages for this move.
    const LockedRoom room = lockRoomOf(playerId);

    Lobby::HandleResult result;

    {
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
        const auto turnSeconds =
            std::chrono::duration_cast<std::chrono::seconds>(
                turnTimeout
            ).count();

        result = lobby.handle(
            playerId,
            {},
            request,
            static_cast<std::int64_t>(turnSeconds)
        );
    }

    bool moveAccepted = false;
    int calledNumber = 0;

    for (const auto& outgoing : result.outgoingMessages) {
        if (outgoing.message.type ==
            bingo::protocol::MessageType::MOVE_RESULT) {
            moveAccepted = true;
            calledNumber =
                outgoing.message.payload.at("called_number").get<int>();
        }

        if (sendToPlayer(outgoing.recipientId, outgoing.message)) {
            continue;
        }

        // A failed send to the requester ends that connection. A failed send
        // to the opponent must not disconnect the healthy requester.
        if (outgoing.recipientId == playerId) {
            throw std::runtime_error("Failed to send move response");
        }
    }

    if (result.updateTurnClock && room.id != 0) {
        restartTurnClock(room, result.turnClockRunning);
    }

    if (moveAccepted) {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Player " << playerId << " called number "
                  << calledNumber << " in Room " << room.id << ".\n";
    }
}

} // namespace bingo::server
