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

bool testConnectRequestRoundTrip() {
    const ConnectRequest request{"Player One"};
    const auto parsed = ConnectRequest::fromJson(request.toJson());

    return parsed && parsed->playerName == request.playerName;
}

bool testConnectRequestRejectsInvalidNameType() {
    return !ConnectRequest::fromJson({{"player_name", 123}});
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
    const ConnectedResponse response{42, "Player Two"};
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

} // namespace

int main() {
    const std::vector<
        std::pair<std::string, std::function<bool()>>
    > tests = {
        {"CONNECT request round trip", testConnectRequestRoundTrip},
        {"CONNECT request rejects invalid name type",
         testConnectRequestRejectsInvalidNameType},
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
         testConnectedResponseRejectsZeroPlayerId}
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
