#include "bingo/protocol/Frame.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace bingo::protocol;

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testFrameEncoding() {
    const std::string message = "HELLO";
    const auto frame = Frame::encode(message);

    require(frame.size() == 9, "Incorrect encoded frame size");
    require(
        frame[0] == 0 && frame[1] == 0 &&
        frame[2] == 0 && frame[3] == 5,
        "Incorrect frame length header"
    );
    require(
        std::string(frame.begin() + 4, frame.end()) == message,
        "Encoded frame body differs from the original message"
    );
}

void testEmptyMessage() {
    bool exceptionThrown = false;
    try {
        static_cast<void>(Frame::encode(""));
    } catch (const std::invalid_argument&) {
        exceptionThrown = true;
    }
    require(exceptionThrown, "Empty message was not rejected");
}

void testOversizedMessageEncoding() {
    const std::string message(Frame::MAX_FRAME_SIZE + 1, 'A');
    bool exceptionThrown = false;
    try {
        static_cast<void>(Frame::encode(message));
    } catch (const std::length_error&) {
        exceptionThrown = true;
    }
    require(exceptionThrown, "Oversized message encoding was not rejected");
}

void testMaximumFrameSize() {
    const std::string message(Frame::MAX_FRAME_SIZE, 'A');
    const auto frame = Frame::encode(message);
    require(
        frame.size() == 4 + Frame::MAX_FRAME_SIZE,
        "Maximum frame encoding failed"
    );
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, void(*)()>> tests = {
        {"Frame encoding", testFrameEncoding},
        {"Empty message validation", testEmptyMessage},
        {"Oversized message encoding", testOversizedMessageEncoding},
        {"Maximum frame size encoding", testMaximumFrameSize}
    };

    int passed = 0;
    std::cout << "\nBINGO Frame Encoding Tests\n";
    std::cout << "--------------------------\n";

    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << '\n';
            ++passed;
        } catch (const std::exception& exception) {
            std::cout << "[FAIL] " << name << ": "
                      << exception.what() << '\n';
        }
    }

    std::cout << "--------------------------\n";
    std::cout << passed << " / " << tests.size() << " tests passed\n";
    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}
