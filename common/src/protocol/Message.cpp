#include "bingo/protocol/Message.h"

#include <stdexcept>

namespace bingo::protocol {

namespace {

// Copying or serializing a JSON value recurses once per nesting level, so a
// small but deeply nested message could otherwise overflow the stack.
constexpr std::size_t MAX_NESTING_DEPTH = 32;

bool exceedsNestingDepth(const std::string& data) {
    std::size_t depth = 0;
    bool inString = false;
    bool escaped = false;

    for (const char character : data) {
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (character == '\\') {
                escaped = true;
            } else if (character == '"') {
                inString = false;
            }
        } else if (character == '"') {
            inString = true;
        } else if (character == '{' || character == '[') {
            if (++depth > MAX_NESTING_DEPTH) {
                return true;
            }
        } else if ((character == '}' || character == ']') && depth > 0) {
            --depth;
        }
    }

    return false;
}

} // namespace

std::string_view toString(MessageType type) {
    switch (type) {
        case MessageType::CONNECT: return "CONNECT";
        case MessageType::CONNECTED: return "CONNECTED";
        case MessageType::CREATE_ROOM: return "CREATE_ROOM";
        case MessageType::JOIN_ROOM: return "JOIN_ROOM";
    case MessageType::PLAYER_JOINED: return "PLAYER_JOINED";
        case MessageType::ROOM_CREATED: return "ROOM_CREATED";
        case MessageType::ROOM_JOINED: return "ROOM_JOINED";
        case MessageType::PLAYER_READY: return "PLAYER_READY";
        case MessageType::GAME_START: return "GAME_START";
        case MessageType::GAME_STATE: return "GAME_STATE";
        case MessageType::MAKE_MOVE: return "MAKE_MOVE";
        case MessageType::MOVE_RESULT: return "MOVE_RESULT";
        case MessageType::PLAYER_DISCONNECTED: return "PLAYER_DISCONNECTED";
        case MessageType::PLAYER_CONNECTION_LOST: return "PLAYER_CONNECTION_LOST";
        case MessageType::PLAYER_RECONNECTED: return "PLAYER_RECONNECTED";
        case MessageType::GAME_OVER: return "GAME_OVER";
        case MessageType::REMATCH: return "REMATCH";
        case MessageType::LEAVE_ROOM: return "LEAVE_ROOM";
        case MessageType::ROOM_LEFT: return "ROOM_LEFT";
        case MessageType::TURN_SKIPPED: return "TURN_SKIPPED";
        case MessageType::ERROR_MESSAGE: return "ERROR";
    }

    throw std::invalid_argument("Unknown message type");
}

std::optional<MessageType> messageTypeFromString(
    const std::string& value
) {
    if (value == "CONNECT") return MessageType::CONNECT;
    if (value == "CONNECTED") return MessageType::CONNECTED;
    if (value == "CREATE_ROOM") return MessageType::CREATE_ROOM;
    if (value == "JOIN_ROOM") return MessageType::JOIN_ROOM;
    if (value == "PLAYER_JOINED") return MessageType::PLAYER_JOINED;
    if (value == "ROOM_CREATED") return MessageType::ROOM_CREATED;
    if (value == "ROOM_JOINED") return MessageType::ROOM_JOINED;
    if (value == "PLAYER_READY") return MessageType::PLAYER_READY;
    if (value == "GAME_START") return MessageType::GAME_START;
    if (value == "GAME_STATE") return MessageType::GAME_STATE;
    if (value == "MAKE_MOVE") return MessageType::MAKE_MOVE;
    if (value == "MOVE_RESULT") return MessageType::MOVE_RESULT;
    if (value == "PLAYER_DISCONNECTED") return MessageType::PLAYER_DISCONNECTED;
    if (value == "PLAYER_CONNECTION_LOST") return MessageType::PLAYER_CONNECTION_LOST;
    if (value == "PLAYER_RECONNECTED") return MessageType::PLAYER_RECONNECTED;
    if (value == "GAME_OVER") return MessageType::GAME_OVER;
    if (value == "REMATCH") return MessageType::REMATCH;
    if (value == "LEAVE_ROOM") return MessageType::LEAVE_ROOM;
    if (value == "ROOM_LEFT") return MessageType::ROOM_LEFT;
    if (value == "TURN_SKIPPED") return MessageType::TURN_SKIPPED;
    if (value == "ERROR") return MessageType::ERROR_MESSAGE;

    return std::nullopt;
}

nlohmann::json Message::toJson() const {
    return {
        {"version", version},
        {"type", toString(type)},
        {"request_id", requestId},
        {"payload", payload}
    };
}

std::string Message::serialize() const {
    return toJson().dump();
}


std::optional<Message> Message::fromJson(
    const nlohmann::json& json,
    std::string& error
) {
    error.clear();

    if (!json.is_object()) {
        error = "Message must be a JSON object";
        return std::nullopt;
    }

    if (!json.contains("version") ||
        (!json["version"].is_number_unsigned() &&
         !json["version"].is_number_integer())) {
        error = "Missing or invalid protocol version";
        return std::nullopt;
    }

    if (!json.contains("type") || !json["type"].is_string()) {
        error = "Missing or invalid message type";
        return std::nullopt;
    }

    if (!json.contains("request_id") ||
        (!json["request_id"].is_number_unsigned() &&
         !json["request_id"].is_number_integer())) {
        error = "Missing or invalid request ID";
        return std::nullopt;
    }

    if (!json.contains("payload") || !json["payload"].is_object()) {
        error = "Missing or invalid message payload";
        return std::nullopt;
    }

    try {
        std::uint64_t versionValue = 0;
        std::uint64_t requestIdValue = 0;

        if (json["version"].is_number_unsigned()) {
            versionValue = json["version"].get<std::uint64_t>();
        } else {
            const auto value = json["version"].get<std::int64_t>();

            if (value < 0) {
                error = "Protocol version cannot be negative";
                return std::nullopt;
            }

            versionValue = static_cast<std::uint64_t>(value);
        }

        if (versionValue != CURRENT_VERSION) {
            error = "Unsupported protocol version";
            return std::nullopt;
        }

        if (json["request_id"].is_number_unsigned()) {
            requestIdValue = json["request_id"].get<std::uint64_t>();
        } else {
            const auto value = json["request_id"].get<std::int64_t>();

            if (value < 0) {
                error = "Request ID cannot be negative";
                return std::nullopt;
            }

            requestIdValue = static_cast<std::uint64_t>(value);
        }

        const auto messageType =
            messageTypeFromString(json["type"].get<std::string>());

        if (!messageType.has_value()) {
            error = "Unknown message type";
            return std::nullopt;
        }

        Message message;
        message.version = static_cast<std::uint32_t>(versionValue);
        message.type = *messageType;
        message.requestId = requestIdValue;
        message.payload = json["payload"];

        return message;
    }
    catch (const nlohmann::json::exception&) {
        error = "Invalid message field value";
        return std::nullopt;
    }
}

std::optional<Message> Message::deserialize(
    const std::string& data,
    std::string& error
) {
    error.clear();

    if (exceedsNestingDepth(data)) {
        error = "Message is nested too deeply";
        return std::nullopt;
    }

    try {
        const auto json = nlohmann::json::parse(data);
        return fromJson(json, error);
    }
    catch (const nlohmann::json::parse_error&) {
        error = "Invalid JSON data";
        return std::nullopt;
    }
}

}
