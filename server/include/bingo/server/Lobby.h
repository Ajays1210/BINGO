#ifndef BINGO_LOBBY_H
#define BINGO_LOBBY_H

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Room.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace bingo::server {

    // Who is in which room, and the rules for getting in and out. It knows
    // nothing about sockets and is not thread safe: the caller locks it.
    class Lobby {
    public:
        using Rooms =
            std::unordered_map<std::uint64_t, std::shared_ptr<Room>>;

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

        // Returns the new room's ID, or nothing if the player is invalid or
        // already in a room.
        std::optional<std::uint64_t> createRoom(const RoomPlayer& player);

        // False if the room is unknown or full, or the player is invalid or
        // already in a room.
        bool joinRoom(std::uint64_t roomId, const RoomPlayer& player);

        // Marks the player ready, and starts the game once both are. False if
        // the room is not full or the player is already ready.
        bool setReady(std::uint64_t playerId);

        enum class RematchStatus {
            UNAVAILABLE,
            WAITING,
            ALREADY_WAITING,
            STARTED
        };

        // Nothing if the player is not in a started game.
        std::optional<Game::MoveResult> makeMove(
            std::uint64_t playerId,
            int number
        );

        // Records one vote per player. Duplicate requests remain waiting but
        // must not generate another notification to the opponent.
        RematchStatus requestRematch(std::uint64_t playerId);

        // Coordinates gameplay requests and returns messages for the
        // networking layer to deliver. The caller holds the room and lobby
        // locks while invoking this method.
        HandleResult handle(
            std::uint64_t playerId,
            const std::string& playerName,
            const bingo::protocol::Message& request,
            std::int64_t turnSeconds
        );

        // Closes the player's room, removing both players. Returns the other
        // player's ID, or 0 if there was none.
        std::uint64_t closeRoomOf(std::uint64_t playerId);

        // 0 if the player is not in a room.
        std::uint64_t roomIdOf(std::uint64_t playerId) const;

        // Null if there is no such room.
        std::shared_ptr<Room> find(std::uint64_t roomId) const;

        // Players in a room whose game has not started.
        std::unordered_set<std::uint64_t> waitingPlayers() const;

        const Rooms& rooms() const;

    private:
        std::uint64_t nextRoomId = 1001;
        Rooms roomsById;
        std::unordered_map<std::uint64_t, std::uint64_t> playerRooms;
    };

}

#endif
