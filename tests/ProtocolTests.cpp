
#include "bingo/protocol/Message.h"

#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using bingo::protocol::Message;
using bingo::protocol::MessageType;

namespace {

bool testSerializationRoundTrip() {
    Message original;
    original.type = MessageType::JOIN_ROOM;
    original.requestId = 1001;
    original.payload = {
        {"player_name", "Player 1"},
        {"room_code", "ABCD"}
    };

    const std::string serialized = original.serialize();

    std::string error;
    const auto result = Message::deserialize(serialized, error);

    if (!result.has_value()) {
        std::cerr << "Deserialization failed: " << error << '\n';
        return false;
    }

    return result->version == original.version &&
           result->type == original.type &&
           result->requestId == original.requestId &&
           result->payload == original.payload;
}

bool testLargeRequestId() {
    Message original;
    original.type = MessageType::CONNECT;
    original.requestId = std::numeric_limits<std::uint64_t>::max();

    std::string error;
    const auto result = Message::deserialize(original.serialize(), error);

    return result.has_value() &&
           result->requestId == original.requestId;
}

bool testInvalidJson() {
    std::string error;

    const auto result = Message::deserialize(
        "{ invalid json }",
        error
    );

    return !result.has_value() && !error.empty();
}

bool testUnknownMessageType() {
    nlohmann::json json = {
        {"version", 1},
        {"type", "UNKNOWN_MESSAGE"},
        {"request_id", 1001},
        {"payload", nlohmann::json::object()}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Unknown message type";
}

bool testUnsupportedVersion() {
    nlohmann::json json = {
        {"version", 2},
        {"type", "CONNECT"},
        {"request_id", 1001},
        {"payload", nlohmann::json::object()}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Unsupported protocol version";
}

bool testNegativeRequestId() {
    nlohmann::json json = {
        {"version", 1},
        {"type", "CONNECT"},
        {"request_id", -1},
        {"payload", nlohmann::json::object()}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Request ID cannot be negative";
}

bool testInvalidPayload() {
    nlohmann::json json = {
        {"version", 1},
        {"type", "CONNECT"},
        {"request_id", 1001},
        {"payload", "not an object"}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid message payload";
}

    bool testNonObjectJson() {
    nlohmann::json json = nlohmann::json::array();

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Message must be a JSON object";
}

    bool testMissingMessageType() {
    nlohmann::json json = {
        {"version", 1},
        {"request_id", 1001},
        {"payload", nlohmann::json::object()}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid message type";
}

    bool testInvalidRequestIdType() {
    nlohmann::json json = {
        {"version", 1},
        {"type", "CONNECT"},
        {"request_id", "1001"},
        {"payload", nlohmann::json::object()}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid request ID";
}

    bool testNegativeVersion() {
    nlohmann::json json = {
        {"version", -1},
        {"type", "CONNECT"},
        {"request_id", 1001},
        {"payload", nlohmann::json::object()}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Protocol version cannot be negative";
}

    bool testFloatingPointVersion() {
    nlohmann::json json = {
        {"version", 1.5},
        {"type", "CONNECT"},
        {"request_id", 1001},
        {"payload", nlohmann::json::object()}
    };

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid protocol version";
}

}

int main() {
    const std::vector<std::pair<std::string, std::function<bool()>>> tests = {
        {"Serialization round trip", testSerializationRoundTrip},
        {"Large request ID", testLargeRequestId},
        {"Invalid JSON", testInvalidJson},
        {"Unknown message type", testUnknownMessageType},
        {"Unsupported protocol version", testUnsupportedVersion},
        {"Negative request ID", testNegativeRequestId},
        {"Invalid payload", testInvalidPayload},
        {"Non-object JSON", testNonObjectJson},
        {"Missing message type", testMissingMessageType},
        {"Invalid request ID type", testInvalidRequestIdType},
        {"Negative protocol version", testNegativeVersion},
        {"Floating-point protocol version", testFloatingPointVersion}
    };

    int passed = 0;

    std::cout << "\nBINGO Protocol Tests\n";
    std::cout << "--------------------\n";

    for (const auto& [name, test] : tests) {
        const bool success = test();

        std::cout << (success ? "[PASS] " : "[FAIL] ")
                  << name << '\n';

        if (success) {
            ++passed;
        }
    }

    std::cout << "--------------------\n";
    std::cout << passed << " / " << tests.size()
              << " tests passed\n";

    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}
