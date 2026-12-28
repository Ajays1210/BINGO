#ifndef BINGO_MESSAGE_TYPES_H
#define BINGO_MESSAGE_TYPES_H

#include <optional>
#include <string>
#include <string_view>

namespace bingo::protocol {

    enum class MessageType {
        CONNECT,
        CONNECTED,
        CREATE_ROOM,
        JOIN_ROOM,
        PLAYER_JOINED,
        ROOM_CREATED,
        ROOM_JOINED,
        PLAYER_READY,
        GAME_START,
        GAME_STATE,
        MAKE_MOVE,
        MOVE_RESULT,
        PLAYER_DISCONNECTED,
        PLAYER_CONNECTION_LOST,
        PLAYER_RECONNECTED,
        GAME_OVER,
        REMATCH,
        LEAVE_ROOM,
        ROOM_LEFT,
        TURN_SKIPPED,
        ERROR_MESSAGE
    };

    std::string_view toString(MessageType type);

    std::optional<MessageType> messageTypeFromString(
        const std::string& value
    );

}

#endif
