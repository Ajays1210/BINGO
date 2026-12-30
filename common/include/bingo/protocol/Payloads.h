#ifndef BINGO_PROTOCOL_PAYLOADS_H
#define BINGO_PROTOCOL_PAYLOADS_H

#include <cstddef>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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
    std::string playerName{};
    std::optional<std::string> resumeToken{};

    static std::optional<ConnectRequest> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("player_name") ||
            !payload.at("player_name").is_string()) {
            return std::nullopt;
        }

        std::optional<std::string> token;
        if (payload.contains("resume_token")) {
            if (!payload.at("resume_token").is_string()) {
                return std::nullopt;
            }
            const auto value = payload.at("resume_token").get<std::string>();
            if (value.empty() || value.size() > 256) {
                return std::nullopt;
            }
            token = value;
        }

        return ConnectRequest{
            payload.at("player_name").get<std::string>(),
            std::move(token)
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {{"player_name", playerName}};
        if (resumeToken) payload["resume_token"] = *resumeToken;
        return payload;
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


struct RematchRequest {
    std::optional<std::uint64_t> roomId{};

    static std::optional<RematchRequest> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object()) {
            return std::nullopt;
        }

        std::optional<std::uint64_t> roomId;
        if (payload.contains("room_id")) {
            roomId = detail::readUnsigned(payload, "room_id");
            if (!roomId || *roomId == 0) {
                return std::nullopt;
            }
        }

        return RematchRequest{roomId};
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = nlohmann::json::object();
        if (roomId) {
            payload["room_id"] = *roomId;
        }
        return payload;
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
    std::string playerName{};
    std::string status{};
    std::string message{};
    std::optional<std::string> resumeToken{};
    bool resumed = false;

    static std::optional<ConnectedResponse> fromJson(
        const nlohmann::json& payload
    ) {
        const auto playerId = detail::readUnsigned(payload, "player_id");

        if (!playerId || *playerId == 0 ||
            !payload.contains("player_name") ||
            !payload.at("player_name").is_string()) {
            return std::nullopt;
        }

        std::optional<std::string> token;
        if (payload.contains("resume_token")) {
            if (!payload.at("resume_token").is_string()) {
                return std::nullopt;
            }
            const auto value = payload.at("resume_token").get<std::string>();
            if (value.empty() || value.size() > 256) {
                return std::nullopt;
            }
            token = value;
        }

        if (payload.contains("resumed") &&
            !payload.at("resumed").is_boolean()) {
            return std::nullopt;
        }

        return ConnectedResponse{
            *playerId,
            payload.at("player_name").get<std::string>(),
            {},
            {},
            std::move(token),
            payload.value("resumed", false)
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {
            {"player_id", playerId},
            {"player_name", playerName}
        };
        if (!status.empty()) payload["status"] = status;
        if (!message.empty()) payload["message"] = message;
        if (resumeToken) payload["resume_token"] = *resumeToken;
        if (resumed) payload["resumed"] = true;
        return payload;
    }
};


struct PlayerJoinedNotification {
    std::string playerName{};
    bool isSelf = false;
    std::optional<std::uint64_t> roomId{};
    std::optional<std::uint64_t> playerId{};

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

        std::optional<std::uint64_t> roomId;
        if (payload.contains("room_id")) {
            roomId = detail::readUnsigned(payload, "room_id");
            if (!roomId || *roomId == 0) {
                return std::nullopt;
            }
        }

        std::optional<std::uint64_t> playerId;
        if (payload.contains("player_id")) {
            playerId = detail::readUnsigned(payload, "player_id");
            if (!playerId || *playerId == 0) {
                return std::nullopt;
            }
        }

        return PlayerJoinedNotification{
            payload.at("player_name").get<std::string>(),
            payload.value("is_self", false),
            roomId,
            playerId
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {
            {"player_name", playerName},
            {"is_self", isSelf}
        };
        if (roomId) payload["room_id"] = *roomId;
        if (playerId) payload["player_id"] = *playerId;
        return payload;
    }
};

struct PlayerReadyNotification {
    std::string playerName{};
    std::optional<std::uint64_t> roomId{};
    std::optional<std::uint64_t> playerId{};
    bool ready = true;

    static std::optional<PlayerReadyNotification> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() ||
            !payload.contains("player_name") ||
            !payload.at("player_name").is_string()) {
            return std::nullopt;
        }

        return PlayerReadyNotification{
            payload.at("player_name").get<std::string>(),
            std::nullopt,
            std::nullopt,
            true
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {
            {"player_name", playerName},
            {"ready", ready}
        };
        if (roomId) payload["room_id"] = *roomId;
        if (playerId) payload["player_id"] = *playerId;
        return payload;
    }
};


struct RoomSummaryResponse {
    std::uint64_t roomId = 0;
    std::size_t playerCount = 0;
    std::size_t maxPlayers = 0;
    std::optional<std::uint64_t> playerId{};
    std::string status{};
    std::string message{};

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
            static_cast<std::size_t>(*maxPlayers),
            std::nullopt,
            {},
            {}
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {
            {"room_id", roomId},
            {"player_count", playerCount},
            {"max_players", maxPlayers}
        };
        if (playerId) payload["player_id"] = *playerId;
        if (!status.empty()) payload["status"] = status;
        if (!message.empty()) payload["message"] = message;
        return payload;
    }
};

struct ErrorResponse {
    std::string message{};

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



struct StatusResponse {
    std::string status{};
    std::optional<std::string> message{};

    nlohmann::json toJson() const {
        nlohmann::json payload = {{"status", status}};
        if (message) payload["message"] = *message;
        return payload;
    }
};

struct MoveResultResponse {
    int calledNumber = 0;
    std::optional<std::uint64_t> roomId{};
    std::optional<std::uint64_t> nextPlayerId{};
    bool gameOver = false;
    std::string status{};
    std::string message{};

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
            if (number < 1 || number > 25) {
                return std::nullopt;
            }
            return MoveResultResponse{
                static_cast<int>(number),
                std::nullopt,
                std::nullopt,
                false,
                {},
                {}
            };
        }

        const auto number = value.get<std::int64_t>();
        if (number < 1 || number > 25) {
            return std::nullopt;
        }

        return MoveResultResponse{
                static_cast<int>(number),
                std::nullopt,
                std::nullopt,
                false,
                {},
                {}
            };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {{"called_number", calledNumber}};
        if (roomId) payload["room_id"] = *roomId;
        if (nextPlayerId) payload["next_player_id"] = *nextPlayerId;
        payload["game_over"] = gameOver;
        if (!status.empty()) payload["status"] = status;
        if (!message.empty()) payload["message"] = message;
        return payload;
    }
};


struct PlayerIdentity {
    std::uint64_t playerId = 0;
    std::string playerName{};
};

namespace detail {

inline std::optional<std::int64_t> readInt64(
    const nlohmann::json& object,
    const char* key
) {
    if (!object.is_object() || !object.contains(key) ||
        !object.at(key).is_number_integer()) {
        return std::nullopt;
    }

    const auto& value = object.at(key);
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number > static_cast<std::uint64_t>(
                         std::numeric_limits<std::int64_t>::max())) {
            return std::nullopt;
        }
        return static_cast<std::int64_t>(number);
    }

    return value.get<std::int64_t>();
}

inline std::optional<int> readInt(
    const nlohmann::json& object,
    const char* key
) {
    if (!object.is_object() || !object.contains(key) ||
        !object.at(key).is_number_integer()) {
        return std::nullopt;
    }

    const auto& value = object.at(key);
    if (value.is_number_unsigned()) {
        const auto number = value.get<std::uint64_t>();
        if (number > static_cast<std::uint64_t>(
                         std::numeric_limits<int>::max())) {
            return std::nullopt;
        }
        return static_cast<int>(number);
    }

    const auto number = value.get<std::int64_t>();
    if (number < std::numeric_limits<int>::min() ||
        number > std::numeric_limits<int>::max()) {
        return std::nullopt;
    }
    return static_cast<int>(number);
}

inline std::optional<std::vector<std::vector<int>>> readBoard(
    const nlohmann::json& value
) {
    if (!value.is_array() || value.size() != 5) {
        return std::nullopt;
    }

    std::vector<std::vector<int>> board;
    board.reserve(5);
    for (const auto& row : value) {
        if (!row.is_array() || row.size() != 5) {
            return std::nullopt;
        }

        std::vector<int> parsedRow;
        parsedRow.reserve(5);
        for (const auto& cell : row) {
            if (!cell.is_number_integer()) {
                return std::nullopt;
            }

            int number = 0;
            if (cell.is_number_unsigned()) {
                const auto raw = cell.get<std::uint64_t>();
                if (raw > 25) return std::nullopt;
                number = static_cast<int>(raw);
            } else {
                const auto raw = cell.get<std::int64_t>();
                if (raw < 1 || raw > 25) return std::nullopt;
                number = static_cast<int>(raw);
            }
            parsedRow.push_back(number);
        }
        board.push_back(std::move(parsedRow));
    }
    return board;
}

inline nlohmann::json boardToJson(
    const std::vector<std::vector<int>>& board
) {
    return board;
}

} // namespace detail

struct GameStartNotification {
    std::uint64_t playerId = 0;
    std::uint64_t currentPlayerId = 0;
    std::vector<PlayerIdentity> players;
    std::vector<std::vector<int>> board;
    std::optional<std::int64_t> turnSeconds{};
    std::optional<std::uint64_t> roomId{};

    static std::optional<GameStartNotification> fromJson(
        const nlohmann::json& payload
    ) {
        const auto playerId = detail::readUnsigned(payload, "player_id");
        const auto current = detail::readUnsigned(payload, "current_player_id");
        const auto parsedBoard = payload.is_object() &&
            payload.contains("board")
                ? detail::readBoard(payload.at("board"))
                : std::nullopt;

        if (!playerId || *playerId == 0 || !current || *current == 0 ||
            !parsedBoard || !payload.contains("players") ||
            !payload.at("players").is_array() ||
            payload.at("players").size() != 2) {
            return std::nullopt;
        }

        std::vector<PlayerIdentity> players;
        for (const auto& item : payload.at("players")) {
            const auto id = detail::readUnsigned(item, "player_id");
            if (!id || *id == 0 || !item.contains("player_name") ||
                !item.at("player_name").is_string()) {
                return std::nullopt;
            }
            players.push_back({
                *id,
                item.at("player_name").get<std::string>()
            });
        }

        if (payload.contains("turn_seconds") &&
            !payload.at("turn_seconds").is_number_integer()) {
            return std::nullopt;
        }

        std::optional<std::int64_t> seconds;
        if (payload.contains("turn_seconds")) {
            seconds = detail::readInt64(payload, "turn_seconds");
            if (!seconds || *seconds <= 0) return std::nullopt;
        }

        const auto containsPlayer = [&](std::uint64_t id) {
            return std::any_of(
                players.begin(),
                players.end(),
                [id](const PlayerIdentity& player) {
                    return player.playerId == id;
                }
            );
        };

        if (!containsPlayer(*playerId) || !containsPlayer(*current) ||
            players[0].playerId == players[1].playerId) {
            return std::nullopt;
        }

        std::optional<std::uint64_t> roomId;
        if (payload.contains("room_id")) {
            roomId = detail::readUnsigned(payload, "room_id");
            if (!roomId || *roomId == 0) return std::nullopt;
        }

        return GameStartNotification{
            *playerId, *current, std::move(players), *parsedBoard,
            seconds, roomId
        };
    }

    nlohmann::json boardJson() const {
        return detail::boardToJson(board);
    }

    nlohmann::json toJson() const {
        nlohmann::json playerList = nlohmann::json::array();
        for (const auto& player : players) {
            playerList.push_back({
                {"player_id", player.playerId},
                {"player_name", player.playerName}
            });
        }

        nlohmann::json payload = {
            {"player_id", playerId},
            {"current_player_id", currentPlayerId},
            {"players", std::move(playerList)},
            {"board", boardJson()}
        };
        if (turnSeconds) {
            payload["turn_seconds"] = *turnSeconds;
        }
        if (roomId) payload["room_id"] = *roomId;
        return payload;
    }
};

struct TurnSkippedNotification {
    std::uint64_t nextPlayerId = 0;
    std::optional<std::uint64_t> roomId{};
    std::optional<std::uint64_t> skippedPlayerId{};

    static std::optional<TurnSkippedNotification> fromJson(
        const nlohmann::json& payload
    ) {
        const auto next = detail::readUnsigned(payload, "next_player_id");
        if (!next || *next == 0) return std::nullopt;
        return TurnSkippedNotification{
            *next,
            std::nullopt,
            std::nullopt
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {{"next_player_id", nextPlayerId}};
        if (roomId) payload["room_id"] = *roomId;
        if (skippedPlayerId) payload["skipped_player_id"] = *skippedPlayerId;
        return payload;
    }
};

struct GameStateNotification {
    // Every row, column and both diagonals. One call can complete several.
    static constexpr std::uint64_t MAX_COMPLETED_LINES = 12;

    std::uint64_t callerPlayerId = 0;
    int calledNumber = 0;
    std::uint64_t nextPlayerId = 0;
    std::size_t completedLines = 0;
    bool gameOver = false;
    std::vector<std::vector<int>> board;
    std::vector<int> numberHistory;
    std::optional<std::uint64_t> roomId{};
    std::optional<std::uint64_t> playerId{};
    bool tie = false;
    std::optional<std::uint64_t> winnerId{};

    static std::optional<GameStateNotification> fromJson(
        const nlohmann::json& payload
    ) {
        const auto caller = detail::readUnsigned(payload, "caller_player_id");
        const auto called = detail::readInt(payload, "called_number");
        const auto next = detail::readUnsigned(payload, "next_player_id");
        const auto lines = detail::readUnsigned(payload, "completed_lines");
        const auto board = payload.is_object() && payload.contains("board")
            ? detail::readBoard(payload.at("board"))
            : std::nullopt;

        if (!caller || *caller == 0 || !called || *called < 1 || *called > 25 ||
            !next || *next == 0 || !lines ||
            *lines > MAX_COMPLETED_LINES || !board ||
            !payload.contains("game_over") ||
            !payload.at("game_over").is_boolean() ||
            !payload.contains("number_history") ||
            !payload.at("number_history").is_array()) {
            return std::nullopt;
        }

        std::vector<int> history;
        for (const auto& item : payload.at("number_history")) {
            if (!item.is_number_integer()) return std::nullopt;
            int number = 0;
            if (item.is_number_unsigned()) {
                const auto raw = item.get<std::uint64_t>();
                if (raw < 1 || raw > 25) return std::nullopt;
                number = static_cast<int>(raw);
            } else {
                const auto raw = item.get<std::int64_t>();
                if (raw < 1 || raw > 25) return std::nullopt;
                number = static_cast<int>(raw);
            }
            history.push_back(number);
        }

        return GameStateNotification{
            *caller, *called, *next,
            static_cast<std::size_t>(*lines),
            payload.at("game_over").get<bool>(),
            *board, std::move(history),
            std::nullopt,
            std::nullopt,
            false,
            std::nullopt
        };
    }

    nlohmann::json boardJson() const {
        return detail::boardToJson(board);
    }

    nlohmann::json historyJson() const {
        return numberHistory;
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {
            {"caller_player_id", callerPlayerId},
            {"called_number", calledNumber},
            {"next_player_id", nextPlayerId},
            {"completed_lines", completedLines},
            {"game_over", gameOver},
            {"board", boardJson()},
            {"number_history", historyJson()},
            {"tie", tie},
            {"winner_id", winnerId ? nlohmann::json(*winnerId)
                                    : nlohmann::json(nullptr)}
        };
        if (roomId) payload["room_id"] = *roomId;
        if (playerId) payload["player_id"] = *playerId;
        return payload;
    }
};

struct GameOverNotification {
    bool tie = false;
    std::optional<std::uint64_t> winnerId{};
    std::optional<std::uint64_t> roomId{};
    bool gameOver = true;

    static std::optional<GameOverNotification> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() || !payload.contains("tie") ||
            !payload.at("tie").is_boolean() ||
            !payload.contains("winner_id")) {
            return std::nullopt;
        }

        std::optional<std::uint64_t> winner;
        if (!payload.at("winner_id").is_null()) {
            winner = detail::readUnsigned(payload, "winner_id");
            if (!winner || *winner == 0) return std::nullopt;
        }

        const bool tie = payload.at("tie").get<bool>();
        if (tie == winner.has_value()) return std::nullopt;

        return GameOverNotification{
            tie,
            winner,
            std::nullopt,
            true
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {
            {"tie", tie},
            {"winner_id", winnerId ? nlohmann::json(*winnerId)
                                    : nlohmann::json(nullptr)},
            {"game_over", gameOver}
        };
        if (roomId) payload["room_id"] = *roomId;
        return payload;
    }
};

struct PlayerDisconnectedNotification {
    std::optional<std::string> message{};
    std::optional<std::uint64_t> roomId{};
    std::optional<std::uint64_t> playerId{};
    std::optional<std::string> playerName{};

    static std::optional<PlayerDisconnectedNotification> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object()) return std::nullopt;
        if (payload.contains("message") &&
            !payload.at("message").is_string()) {
            return std::nullopt;
        }

        std::optional<std::string> text;
        if (payload.contains("message")) {
            text = payload.at("message").get<std::string>();
        }
        return PlayerDisconnectedNotification{
            std::move(text),
            std::nullopt,
            std::nullopt,
            std::nullopt
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = nlohmann::json::object();
        if (message) payload["message"] = *message;
        if (roomId) payload["room_id"] = *roomId;
        if (playerId) payload["player_id"] = *playerId;
        if (playerName) payload["player_name"] = *playerName;
        return payload;
    }
};

struct RematchNotification {
    std::string status{};
    std::optional<std::string> message{};
    std::optional<std::uint64_t> roomId{};
    std::optional<std::uint64_t> playerId{};
    std::optional<std::string> playerName{};

    static std::optional<RematchNotification> fromJson(
        const nlohmann::json& payload
    ) {
        if (!payload.is_object() || !payload.contains("status") ||
            !payload.at("status").is_string()) {
            return std::nullopt;
        }
        return RematchNotification{
            payload.at("status").get<std::string>(),
            std::nullopt,
            std::nullopt,
            std::nullopt,
            std::nullopt
        };
    }

    nlohmann::json toJson() const {
        nlohmann::json payload = {{"status", status}};
        if (message) payload["message"] = *message;
        if (roomId) payload["room_id"] = *roomId;
        if (playerId) payload["player_id"] = *playerId;
        if (playerName) payload["player_name"] = *playerName;
        return payload;
    }
};

} // namespace bingo::protocol

#endif
