
#include "bingo/protocol/Frame.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace bingo::protocol;

void testFrameEncoding() {
    const std::string message = "HELLO";

    const auto frame = Frame::encode(message);

    if (frame.size() != 9 ||
        frame[0] != 0 ||
        frame[1] != 0 ||
        frame[2] != 0 ||
        frame[3] != 5) {
        throw std::runtime_error("Frame encoding failed");
    }
}

void testFrameDecoding() {
    const std::string message = "HELLO";

    const auto frame = Frame::encode(message);

    FrameDecoder decoder;
    const auto messages = decoder.feed(frame.data(), frame.size());

    if (messages.size() != 1 || messages[0] != message) {
        throw std::runtime_error("Frame decoding failed");
    }
}

void testPartialFrame() {
    const std::string message = "HELLO";

    const auto frame = Frame::encode(message);

    FrameDecoder decoder;

    const auto first = decoder.feed(frame.data(), 3);

    if (!first.empty()) {
        throw std::runtime_error("Partial frame was processed too early");
    }

    const auto second = decoder.feed(frame.data() + 3, frame.size() - 3);

    if (second.size() != 1 || second[0] != message) {
        throw std::runtime_error("Partial frame decoding failed");
    }
}

void testMultipleFrames() {
    const auto firstFrame = Frame::encode("HELLO");
    const auto secondFrame = Frame::encode("BINGO");

    std::vector<std::uint8_t> combined = firstFrame;

    combined.insert(
        combined.end(),
        secondFrame.begin(),
        secondFrame.end()
    );

    FrameDecoder decoder;

    const auto messages = decoder.feed(
        combined.data(),
        combined.size()
    );

    if (messages.size() != 2 ||
        messages[0] != "HELLO" ||
        messages[1] != "BINGO") {
        throw std::runtime_error("Multiple frame decoding failed");
    }
}

void testEmptyMessage() {
    bool exceptionThrown = false;

    try {
        Frame::encode("");
    }
    catch (const std::invalid_argument&) {
        exceptionThrown = true;
    }

    if (!exceptionThrown) {
        throw std::runtime_error("Empty message validation failed");
    }
}

void testOversizedFrame() {
    std::vector<std::uint8_t> header = {
        0x00, 0x10, 0x00, 0x01
    };

    FrameDecoder decoder;
    bool exceptionThrown = false;

    try {
        decoder.feed(header.data(), header.size());
    }
    catch (const std::length_error&) {
        exceptionThrown = true;
    }

    if (!exceptionThrown) {
        throw std::runtime_error("Oversized frame validation failed");
    }
}

int main() {
    const std::vector<std::pair<std::string, void(*)()>> tests = {
        {"Frame encoding", testFrameEncoding},
        {"Frame decoding", testFrameDecoding},
        {"Partial frame", testPartialFrame},
        {"Multiple frames", testMultipleFrames},
        {"Empty message validation", testEmptyMessage},
        {"Oversized frame validation", testOversizedFrame}
    };

    int passed = 0;

    std::cout << "\nBINGO Frame Tests\n";
    std::cout << "--------------------\n";

    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << '\n';
            ++passed;
        }
        catch (const std::exception& exception) {
            std::cout << "[FAIL] " << name
                      << ": " << exception.what() << '\n';
        }
    }

    std::cout << "--------------------\n";
    std::cout << passed << " / " << tests.size()
              << " tests passed\n";

    return passed == static_cast<int>(tests.size()) ? 0 : 1;
}
