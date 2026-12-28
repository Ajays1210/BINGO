#ifndef BINGO_PROTOCOL_PAYLOADS_H
#define BINGO_PROTOCOL_PAYLOADS_H

#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace bingo::protocol {

namespace detail {

inline std::optional<std::uint64_t> readUnsigned(
    const nlohmann::json& object,
    const char* key
) {
    if (!object.is_object() || !object.contains(key)) {
        return std::nullopt;
    }

    const auto& value = object.at(key);

    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>();
    }

    if (!value.is_number_integer()) {
        return std::nullopt;
    }

    const auto signedValue = value.get<std::int64_t>();

    if (signedValue < 0) {
        return std::nullopt;
    }

    return static_cast<std::uint64_t>(signedValue);
}

} // namespace detail

// Typed payloads keep protocol validation out of networking handlers.
struct ConnectRequest {
    std::string playerName;

    static std::optional<ConnectRequest> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("player_name") ||
            !payload.at("player_name").is_string()) {
            return std::nullopt;
        }

        return ConnectRequest{
            payload.at("player_name").get<std::string>()
        };
    }

    nlohmann::json toJson() const {
        return {{"player_name", playerName}};
    }
};

struct JoinRoomRequest {
    std::uint64_t roomId = 0;

    static std::optional<JoinRoomRequest> fromJson(
        const nlohmann::json& payload
    ) {
        const auto roomId = detail::readUnsigned(payload, "room_id");

        if (!roomId || *roomId == 0) {
            return std::nullopt;
        }

        return JoinRoomRequest{*roomId};
    }

    nlohmann::json toJson() const {
        return {{"room_id", roomId}};
    }
};

struct MakeMoveRequest {
    int number = 0;

    static std::optional<MakeMoveRequest> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("number") ||
            !payload.at("number").is_number_integer()) {
            return std::nullopt;
        }

        const auto& value = payload.at("number");

        if (value.is_number_unsigned()) {
            const auto unsignedValue = value.get<std::uint64_t>();

            if (unsignedValue >
                static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
                return std::nullopt;
            }

            return MakeMoveRequest{static_cast<int>(unsignedValue)};
        }

        const auto signedValue = value.get<std::int64_t>();

        if (signedValue < std::numeric_limits<int>::min() ||
            signedValue > std::numeric_limits<int>::max()) {
            return std::nullopt;
        }

        return MakeMoveRequest{static_cast<int>(signedValue)};
    }

    nlohmann::json toJson() const {
        return {{"number", number}};
    }
};

struct ConnectedResponse {
    std::uint64_t playerId = 0;
    std::string playerName;

    static std::optional<ConnectedResponse> fromJson(
        const nlohmann::json& payload
    ) {
        const auto playerId = detail::readUnsigned(payload, "player_id");

        if (!playerId || *playerId == 0 ||
            !payload.contains("player_name") ||
            !payload.at("player_name").is_string()) {
            return std::nullopt;
        }

        return ConnectedResponse{
            *playerId,
            payload.at("player_name").get<std::string>()
        };
    }

    nlohmann::json toJson() const {
        return {
            {"player_id", playerId},
            {"player_name", playerName}
        };
    }
};


struct PlayerJoinedNotification {
    std::string playerName;
    bool isSelf = false;

    static std::optional<PlayerJoinedNotification> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("player_name") ||
            !payload.at("player_name").is_string()) {
            return std::nullopt;
        }

        if (payload.contains("is_self") &&
            !payload.at("is_self").is_boolean()) {
            return std::nullopt;
        }

        return PlayerJoinedNotification{
            payload.at("player_name").get<std::string>(),
            payload.value("is_self", false)
        };
    }

    nlohmann::json toJson() const {
        return {
            {"player_name", playerName},
            {"is_self", isSelf}
        };
    }
};

struct PlayerReadyNotification {
    std::string playerName;

    static std::optional<PlayerReadyNotification> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("player_name") ||
            !payload.at("player_name").is_string()) {
            return std::nullopt;
        }

        return PlayerReadyNotification{
            payload.at("player_name").get<std::string>()
        };
    }

    nlohmann::json toJson() const {
        return {{"player_name", playerName}};
    }
};


struct RoomSummaryResponse {
    std::uint64_t roomId = 0;
    std::size_t playerCount = 0;
    std::size_t maxPlayers = 0;

    static std::optional<RoomSummaryResponse> fromJson(
        const nlohmann::json& payload
    ) {
        const auto roomId = detail::readUnsigned(payload, "room_id");
        const auto playerCount = detail::readUnsigned(payload, "player_count");
        const auto maxPlayers = detail::readUnsigned(payload, "max_players");

        if (!roomId || *roomId == 0 || !playerCount || !maxPlayers ||
            *playerCount > *maxPlayers) {
            return std::nullopt;
        }

        if (*playerCount > std::numeric_limits<std::size_t>::max() ||
            *maxPlayers > std::numeric_limits<std::size_t>::max()) {
            return std::nullopt;
        }

        return RoomSummaryResponse{
            *roomId,
            static_cast<std::size_t>(*playerCount),
            static_cast<std::size_t>(*maxPlayers)
        };
    }

    nlohmann::json toJson() const {
        return {
            {"room_id", roomId},
            {"player_count", playerCount},
            {"max_players", maxPlayers}
        };
    }
};

struct ErrorResponse {
    std::string message;

    static std::optional<ErrorResponse> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("message") ||
            !payload.at("message").is_string()) {
            return std::nullopt;
        }

        return ErrorResponse{payload.at("message").get<std::string>()};
    }

    nlohmann::json toJson() const {
        return {{"message", message}};
    }
};


struct MoveResultResponse {
    int calledNumber = 0;

    static std::optional<MoveResultResponse> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("called_number") ||
            !payload.at("called_number").is_number_integer()) {
            return std::nullopt;
        }

        const auto& value = payload.at("called_number");

        if (value.is_number_unsigned()) {
            const auto number = value.get<std::uint64_t>();
            if (number > static_cast<std::uint64_t>(
                             std::numeric_limits<int>::max())) {
                return std::nullopt;
            }
            return MoveResultResponse{static_cast<int>(number)};
        }

        const auto number = value.get<std::int64_t>();
        if (number < std::numeric_limits<int>::min() ||
            number > std::numeric_limits<int>::max()) {
            return std::nullopt;
        }

        return MoveResultResponse{static_cast<int>(number)};
    }

    nlohmann::json toJson() const {
        return {{"called_number", calledNumber}};
    }
};

} // namespace bingo::protocol

#endif
