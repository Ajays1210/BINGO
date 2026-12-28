#ifndef BINGO_LOBBY_PROTOCOL_ADAPTER_H
#define BINGO_LOBBY_PROTOCOL_ADAPTER_H

#include "bingo/protocol/Message.h"
#include "bingo/server/Lobby.h"

#include <cstdint>
#include <string>
#include <vector>

namespace bingo::server {

    // Keeps wire-format parsing and response serialization outside Lobby.
    class LobbyProtocolAdapter {
    public:
        struct OutgoingMessage {
            std::uint64_t recipientId = 0;
            bingo::protocol::Message message;
        };

        struct HandleResult {
            std::vector<OutgoingMessage> outgoingMessages;
            bool updateTurnClock = false;
            bool turnClockRunning = false;
            bool gameRestarted = false;
            std::uint64_t resetIdlePlayerId = 0;
        };

        static HandleResult handle(
            Lobby& lobby,
            std::uint64_t playerId,
            const std::string& playerName,
            const bingo::protocol::Message& request,
            std::int64_t turnSeconds
        );
    };

}

#endif
