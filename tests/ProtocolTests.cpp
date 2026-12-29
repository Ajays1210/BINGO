#include "bingo/protocol/Message.h"

#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using bingo::protocol::Message;
using bingo::protocol::MessageType;

namespace {

nlohmann::json makeValidJson() {
    return {
        {"version", Message::CURRENT_VERSION},
        {"type", "CONNECT"},
        {"request_id", 1001},
        {"payload", nlohmann::json::object()}
    };
}

bool testSerializationRoundTrip() {
    Message original;
    original.type = MessageType::JOIN_ROOM;
    original.requestId = 1001;
    original.payload = {
        {"player_name", "Player 1"},
        {"room_code", "ABCD"}
    };

    std::string error;
    const auto result = Message::deserialize(
        original.serialize(),
        error
    );

    return result.has_value() &&
           result->version == original.version &&
           result->type == original.type &&
           result->requestId == original.requestId &&
           result->payload == original.payload;
}

bool testLargeRequestId() {
    Message original;
    original.type = MessageType::CONNECT;
    original.requestId = std::numeric_limits<std::uint64_t>::max();

    std::string error;
    const auto result = Message::deserialize(
        original.serialize(),
        error
    );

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

bool testNonObjectJson() {
    std::string error;

    const auto result = Message::fromJson(
        nlohmann::json::array(),
        error
    );

    return !result.has_value() &&
           error == "Message must be a JSON object";
}

bool testUnknownMessageType() {
    auto json = makeValidJson();
    json["type"] = "UNKNOWN_MESSAGE";

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Unknown message type";
}

bool testInvalidMessageType() {
    auto json = makeValidJson();
    json["type"] = 123;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid message type";
}

bool testUnsupportedVersion() {
    auto json = makeValidJson();
    json["version"] = Message::CURRENT_VERSION + 1;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Unsupported protocol version";
}

bool testMissingVersion() {
    auto json = makeValidJson();
    json.erase("version");

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid protocol version";
}

bool testStringVersion() {
    auto json = makeValidJson();
    json["version"] = "1";

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid protocol version";
}

bool testBooleanVersion() {
    auto json = makeValidJson();
    json["version"] = true;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid protocol version";
}

bool testNegativeVersion() {
    auto json = makeValidJson();
    json["version"] = -1;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Protocol version cannot be negative";
}

bool testFloatingPointVersion() {
    auto json = makeValidJson();
    json["version"] = 1.5;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid protocol version";
}

bool testMissingRequestId() {
    auto json = makeValidJson();
    json.erase("request_id");

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid request ID";
}

bool testInvalidRequestIdType() {
    auto json = makeValidJson();
    json["request_id"] = "1001";

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid request ID";
}

bool testBooleanRequestId() {
    auto json = makeValidJson();
    json["request_id"] = true;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid request ID";
}

bool testFloatingPointRequestId() {
    auto json = makeValidJson();
    json["request_id"] = 1001.5;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid request ID";
}

bool testNegativeRequestId() {
    auto json = makeValidJson();
    json["request_id"] = -1;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Request ID cannot be negative";
}

bool testMissingPayload() {
    auto json = makeValidJson();
    json.erase("payload");

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid message payload";
}

bool testInvalidPayload() {
    auto json = makeValidJson();
    json["payload"] = "not an object";

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid message payload";
}

bool testNullPayload() {
    auto json = makeValidJson();
    json["payload"] = nullptr;

    std::string error;
    const auto result = Message::fromJson(json, error);

    return !result.has_value() &&
           error == "Missing or invalid message payload";
}

bool testDeeplyNestedPayload() {
    constexpr std::size_t depth = 400000;
    const std::string data =
        R"({"version":1,"type":"CONNECT","request_id":1,"payload":{"a":)" +
        std::string(depth, '[') + std::string(depth, ']') + "}}";

    std::string error;
    return !Message::deserialize(data, error).has_value() &&
           error == "Message is nested too deeply";
}

bool testBracketsInsideStrings() {
    Message message;
    message.type = MessageType::CONNECT;
    message.requestId = 1;
    message.payload = {{"a", "\"" + std::string(100, '[')}};

    std::string error;
    return Message::deserialize(message.serialize(), error).has_value();
}

} // namespace

int main() {
    const std::vector<
        std::pair<std::string, std::function<bool()>>
    > tests = {
        {"Serialization round trip", testSerializationRoundTrip},
        {"Maximum unsigned request ID", testLargeRequestId},
        {"Invalid JSON", testInvalidJson},
        {"Non-object JSON", testNonObjectJson},
        {"Unknown message type", testUnknownMessageType},
        {"Invalid message type", testInvalidMessageType},
        {"Unsupported protocol version", testUnsupportedVersion},
        {"Missing protocol version", testMissingVersion},
        {"String protocol version", testStringVersion},
        {"Boolean protocol version", testBooleanVersion},
        {"Negative protocol version", testNegativeVersion},
        {"Floating-point protocol version", testFloatingPointVersion},
        {"Missing request ID", testMissingRequestId},
        {"Invalid request ID type", testInvalidRequestIdType},
        {"Boolean request ID", testBooleanRequestId},
        {"Floating-point request ID", testFloatingPointRequestId},
        {"Negative request ID", testNegativeRequestId},
        {"Missing payload", testMissingPayload},
        {"Invalid payload", testInvalidPayload},
        {"Null payload", testNullPayload},
        {"Deeply nested payload", testDeeplyNestedPayload},
        {"Brackets inside strings", testBracketsInsideStrings}
    };

    int passed = 0;

    std::cout << "\nBINGO Protocol Tests\n";
    std::cout << "--------------------\n";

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

    std::cout << "--------------------\n";
    std::cout << passed << " / " << tests.size()
              << " tests passed\n";

    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}
