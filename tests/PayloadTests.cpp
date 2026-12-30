#include "bingo/protocol/Payloads.h"

#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

using bingo::protocol::ConnectRequest;
using bingo::protocol::ConnectedResponse;
using bingo::protocol::JoinRoomRequest;
using bingo::protocol::MakeMoveRequest;
using bingo::protocol::RoomSummaryResponse;
using bingo::protocol::ErrorResponse;
using bingo::protocol::MoveResultResponse;

bool testConnectRequestRoundTrip() {
    const ConnectRequest request{"Player One", std::nullopt};
    const auto parsed = ConnectRequest::fromJson(request.toJson());

    return parsed && parsed->playerName == request.playerName;
}

bool testConnectRequestRejectsInvalidNameType() {
    return !ConnectRequest::fromJson({{"player_name", 123}});
}

bool testConnectRequestResumeTokenRoundTrip() {
    const ConnectRequest request{"Player One", std::string("opaque-token")};
    const auto parsed = ConnectRequest::fromJson(request.toJson());
    return parsed && parsed->playerName == request.playerName &&
           parsed->resumeToken == request.resumeToken;
}

bool testConnectRequestRejectsInvalidResumeToken() {
    return !ConnectRequest::fromJson({
        {"player_name", "Player One"},
        {"resume_token", 42}
    }) && !ConnectRequest::fromJson({
        {"player_name", "Player One"},
        {"resume_token", ""}
    });
}

bool testJoinRoomRequestRoundTrip() {
    const JoinRoomRequest request{1001};
    const auto parsed = JoinRoomRequest::fromJson(request.toJson());

    return parsed && parsed->roomId == request.roomId;
}

bool testJoinRoomRequestRejectsZero() {
    return !JoinRoomRequest::fromJson({{"room_id", 0}});
}

bool testJoinRoomRequestRejectsNegative() {
    return !JoinRoomRequest::fromJson({{"room_id", -1}});
}

bool testJoinRoomRequestRejectsFloatingPoint() {
    return !JoinRoomRequest::fromJson({{"room_id", 1001.5}});
}

bool testMoveRequestRoundTrip() {
    const MakeMoveRequest request{25};
    const auto parsed = MakeMoveRequest::fromJson(request.toJson());

    return parsed && parsed->number == request.number;
}

bool testMoveRequestRejectsOutOfRangeUnsigned() {
    return !MakeMoveRequest::fromJson({
        {"number", std::numeric_limits<std::uint64_t>::max()}
    });
}

bool testMoveRequestRejectsFloatingPoint() {
    return !MakeMoveRequest::fromJson({{"number", 2.5}});
}

bool testConnectedResponseRoundTrip() {
    const ConnectedResponse response{42, "Player Two", {}, {}, std::nullopt, false};
    const auto parsed = ConnectedResponse::fromJson(response.toJson());

    return parsed &&
           parsed->playerId == response.playerId &&
           parsed->playerName == response.playerName;
}

bool testConnectedResponseRejectsZeroPlayerId() {
    return !ConnectedResponse::fromJson({
        {"player_id", 0},
        {"player_name", "Player"}
    });
}

bool testConnectedResponseResumeFieldsRoundTrip() {
    ConnectedResponse response{42, "Player Two", {}, {}, std::nullopt, false};
    response.resumeToken = "opaque-token";
    response.resumed = true;
    const auto parsed = ConnectedResponse::fromJson(response.toJson());
    return parsed && parsed->resumeToken == response.resumeToken &&
           parsed->resumed;
}


bool testRoomSummaryRoundTrip() {
    const RoomSummaryResponse response{1001, 2, 2, std::nullopt, {}, {}};
    const auto parsed = RoomSummaryResponse::fromJson(response.toJson());

    return parsed &&
           parsed->roomId == response.roomId &&
           parsed->playerCount == response.playerCount &&
           parsed->maxPlayers == response.maxPlayers;
}

bool testRoomSummaryRejectsInvalidCounts() {
    return !RoomSummaryResponse::fromJson({
        {"room_id", 1001},
        {"player_count", 3},
        {"max_players", 2}
    });
}

bool testErrorResponseRoundTrip() {
    const ErrorResponse response{"Room is full"};
    const auto parsed = ErrorResponse::fromJson(response.toJson());

    return parsed && parsed->message == response.message;
}

bool testErrorResponseRejectsNonStringMessage() {
    return !ErrorResponse::fromJson({{"message", 42}});
}


bool testMoveResultRoundTrip() {
    const MoveResultResponse response{17, std::nullopt, std::nullopt, false, {}, {}};
    const auto parsed = MoveResultResponse::fromJson(response.toJson());

    return parsed && parsed->calledNumber == response.calledNumber;
}

bool testMoveResultRejectsOutOfRangeNumber() {
    return !MoveResultResponse::fromJson({
        {"called_number", std::numeric_limits<std::uint64_t>::max()}
    });
}


nlohmann::json makeValidBoard() {
    return {
        {1, 2, 3, 4, 5},
        {6, 7, 8, 9, 10},
        {11, 12, 13, 14, 15},
        {16, 17, 18, 19, 20},
        {21, 22, 23, 24, 25}
    };
}

bool testGameStartPayloadRoundTrip() {
    const nlohmann::json payload = {
        {"player_id", 1},
        {"current_player_id", 2},
        {"players", nlohmann::json::array({
            {{"player_id", 1}, {"player_name", "One"}},
            {{"player_id", 2}, {"player_name", "Two"}}
        })},
        {"board", makeValidBoard()},
        {"turn_seconds", 60},
        {"room_id", 1001}
    };
    const auto parsed =
        bingo::protocol::GameStartNotification::fromJson(payload);

    return parsed && parsed->playerId == 1 &&
           parsed->currentPlayerId == 2 &&
           parsed->players.size() == 2 &&
           parsed->board.size() == 5 &&
           parsed->turnSeconds == 60 &&
           parsed->roomId == 1001;
}

bool testGameStartRejectsMalformedBoard() {
    auto payload = nlohmann::json{
        {"player_id", 1},
        {"current_player_id", 1},
        {"players", nlohmann::json::array({
            {{"player_id", 1}, {"player_name", "One"}},
            {{"player_id", 2}, {"player_name", "Two"}}
        })},
        {"board", {{1, 2}, {3, 4}}},
    };
    return !bingo::protocol::GameStartNotification::fromJson(payload);
}

bool testTurnSkippedPayload() {
    const auto parsed =
        bingo::protocol::TurnSkippedNotification::fromJson(
            {{"next_player_id", 2}}
        );
    return parsed && parsed->nextPlayerId == 2;
}

bool testGameStatePayload() {
    const nlohmann::json payload = {
        {"caller_player_id", 1},
        {"called_number", 12},
        {"next_player_id", 2},
        {"completed_lines", 3},
        {"game_over", false},
        {"board", makeValidBoard()},
        {"number_history", {12, 4, 8}}
    };
    const auto parsed =
        bingo::protocol::GameStateNotification::fromJson(payload);

    return parsed && parsed->callerPlayerId == 1 &&
           parsed->calledNumber == 12 &&
           parsed->nextPlayerId == 2 &&
           parsed->completedLines == 3 &&
           !parsed->gameOver &&
           parsed->numberHistory.size() == 3;
}

// One call can complete several lines at once, so the count is not capped at
// the five needed to win.
bool testGameStateAcceptsMoreThanFiveLines() {
    const auto payloadWithLines = [](int lines) {
        return nlohmann::json{
            {"caller_player_id", 1},
            {"called_number", 12},
            {"next_player_id", 2},
            {"completed_lines", lines},
            {"game_over", true},
            {"board", {{1, 2, 3, 4, 5},
                       {6, 7, 8, 9, 10},
                       {11, 12, 13, 14, 15},
                       {16, 17, 18, 19, 20},
                       {21, 22, 23, 24, 25}}},
            {"number_history", {12}}
        };
    };
    using bingo::protocol::GameStateNotification;

    const auto parsed =
        GameStateNotification::fromJson(payloadWithLines(12));

    return parsed && parsed->completedLines == 12 &&
           GameStateNotification::fromJson(payloadWithLines(6)) &&
           !GameStateNotification::fromJson(payloadWithLines(13));
}

bool testGameOverPayloadRejectsWinnerOnTie() {
    return !bingo::protocol::GameOverNotification::fromJson({
        {"tie", true},
        {"winner_id", 2}
    });
}

bool testPlayerJoinedPayloadRoundTrip() {
    const bingo::protocol::PlayerJoinedNotification notification{
        "NewPlayer", true, 1001, 42
    };
    const auto parsed =
        bingo::protocol::PlayerJoinedNotification::fromJson(
            notification.toJson()
        );

    return parsed &&
           parsed->playerName == notification.playerName &&
           parsed->isSelf == notification.isSelf &&
           parsed->roomId == notification.roomId &&
           parsed->playerId == notification.playerId;
}

bool testPlayerJoinedRejectsInvalidOptionalIdentifiers() {
    const auto invalidRoom = bingo::protocol::PlayerJoinedNotification::fromJson({
        {"player_name", "NewPlayer"},
        {"room_id", "1001"}
    });
    const auto zeroRoom = bingo::protocol::PlayerJoinedNotification::fromJson({
        {"player_name", "NewPlayer"},
        {"room_id", 0}
    });
    const auto negativePlayer = bingo::protocol::PlayerJoinedNotification::fromJson({
        {"player_name", "NewPlayer"},
        {"player_id", -1}
    });
    const auto floatingPlayer = bingo::protocol::PlayerJoinedNotification::fromJson({
        {"player_name", "NewPlayer"},
        {"player_id", 42.5}
    });

    return !invalidRoom && !zeroRoom && !negativePlayer && !floatingPlayer;
}

bool testPlayerDisconnectedPayload() {
    const auto parsed =
        bingo::protocol::PlayerDisconnectedNotification::fromJson({
            {"message", "Opponent left"}
        });
    return parsed && parsed->message == "Opponent left";
}

bool testRematchRequestAllowsOmittedRoomId() {
    const auto parsed = bingo::protocol::RematchRequest::fromJson(
        nlohmann::json::object());
    return parsed.has_value() && !parsed->roomId.has_value();
}

bool testRematchRequestRoundTripsRoomId() {
    const auto parsed = bingo::protocol::RematchRequest::fromJson(
        nlohmann::json{{"room_id", std::uint64_t{1001}}});
    if (!parsed || parsed->roomId.value_or(0) != 1001) {
        return false;
    }

    const auto serialized = parsed->toJson();
    if (!serialized.is_object() ||
        serialized.value("room_id", std::uint64_t{0}) != 1001) {
        return false;
    }

    const auto roundTrip =
        bingo::protocol::RematchRequest::fromJson(serialized);
    return roundTrip && roundTrip->roomId.value_or(0) == 1001;
}

bool testRematchRequestRejectsMalformedRoomId() {
    return !bingo::protocol::RematchRequest::fromJson(nullptr) &&
           !bingo::protocol::RematchRequest::fromJson({{"room_id", 0}}) &&
           !bingo::protocol::RematchRequest::fromJson({{"room_id", -1}}) &&
           !bingo::protocol::RematchRequest::fromJson({{"room_id", 1.5}}) &&
           !bingo::protocol::RematchRequest::fromJson({{"room_id", "1001"}});
}

bool testRematchPayload() {
    const auto parsed =
        bingo::protocol::RematchNotification::fromJson({
            {"status", "waiting"}
        });
    return parsed && parsed->status == "waiting";
}
} // namespace

int main() {
    const std::vector<
        std::pair<std::string, std::function<bool()>>
    > tests = {
        {"GAME_STATE accepts more than five completed lines",
         testGameStateAcceptsMoreThanFiveLines},
        {"CONNECT request round trip", testConnectRequestRoundTrip},
        {"CONNECT request rejects invalid name type",
         testConnectRequestRejectsInvalidNameType},
        {"CONNECT request resume token round trip",
         testConnectRequestResumeTokenRoundTrip},
        {"CONNECT request rejects invalid resume token",
         testConnectRequestRejectsInvalidResumeToken},
        {"JOIN_ROOM request round trip", testJoinRoomRequestRoundTrip},
        {"JOIN_ROOM request rejects zero", testJoinRoomRequestRejectsZero},
        {"JOIN_ROOM request rejects negative",
         testJoinRoomRequestRejectsNegative},
        {"JOIN_ROOM request rejects floating point",
         testJoinRoomRequestRejectsFloatingPoint},
        {"MAKE_MOVE request round trip", testMoveRequestRoundTrip},
        {"MAKE_MOVE request rejects out-of-range unsigned",
         testMoveRequestRejectsOutOfRangeUnsigned},
        {"MAKE_MOVE request rejects floating point",
         testMoveRequestRejectsFloatingPoint},
        {"CONNECTED response round trip", testConnectedResponseRoundTrip},
        {"CONNECTED response rejects zero player ID",
         testConnectedResponseRejectsZeroPlayerId},
        {"CONNECTED response resume fields round trip",
         testConnectedResponseResumeFieldsRoundTrip},
        {"ROOM summary round trip", testRoomSummaryRoundTrip},
        {"ROOM summary rejects invalid counts", testRoomSummaryRejectsInvalidCounts},
        {"ERROR response round trip", testErrorResponseRoundTrip},
        {"ERROR response rejects non-string message",
         testErrorResponseRejectsNonStringMessage},
        {"MOVE_RESULT round trip", testMoveResultRoundTrip},
        {"MOVE_RESULT rejects out-of-range number",
         testMoveResultRejectsOutOfRangeNumber},
        {"GAME_START payload", testGameStartPayloadRoundTrip},
        {"GAME_START rejects malformed board", testGameStartRejectsMalformedBoard},
        {"TURN_SKIPPED payload", testTurnSkippedPayload},
        {"GAME_STATE payload", testGameStatePayload},
        {"GAME_OVER rejects winner on tie", testGameOverPayloadRejectsWinnerOnTie},
        {"PLAYER_JOINED payload round trip", testPlayerJoinedPayloadRoundTrip},
        {"PLAYER_JOINED rejects invalid optional identifiers",
         testPlayerJoinedRejectsInvalidOptionalIdentifiers},
        {"PLAYER_DISCONNECTED payload", testPlayerDisconnectedPayload},
        {"REMATCH request allows omitted room ID",
         testRematchRequestAllowsOmittedRoomId},
        {"REMATCH request round trips room ID",
         testRematchRequestRoundTripsRoomId},
        {"REMATCH request rejects malformed room ID",
         testRematchRequestRejectsMalformedRoomId},
        {"REMATCH notification payload", testRematchPayload}
    };

    int passed = 0;

    std::cout << "\nBINGO Typed Payload Tests\n";
    std::cout << "-------------------------\n";

    for (const auto& [name, test] : tests) {
        bool success = false;

        try {
            success = test();
        }
        catch (const std::exception& exception) {
            std::cerr << "[EXCEPTION] " << name
                      << ": " << exception.what() << '\n';
        }

        std::cout << (success ? "[PASS] " : "[FAIL] ")
                  << name << '\n';

        if (success) {
            ++passed;
        }
    }

    std::cout << "-------------------------\n";
    std::cout << passed << " / " << tests.size()
              << " tests passed\n";

    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}
