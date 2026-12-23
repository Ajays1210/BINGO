
#include "bingo/protocol/Frame.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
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

// Test 7: Reject encoding a message larger than the maximum frame size.
void testOversizedMessageEncoding() {
    const std::string message(Frame::MAX_FRAME_SIZE + 1, 'A');

    bool exceptionThrown = false;

    try {
        Frame::encode(message);
    }
    catch (const std::length_error&) {
        exceptionThrown = true;
    }

    if (!exceptionThrown) {
        throw std::runtime_error("Oversized message encoding validation failed");
    }
}

// Test 8: Reject an incoming frame with a zero-length payload.
void testZeroLengthIncomingFrame() {
    const std::vector<std::uint8_t> header = {
        0x00, 0x00, 0x00, 0x00
    };

    FrameDecoder decoder;
    bool exceptionThrown = false;

    try {
        decoder.feed(header.data(), header.size());
    }
    catch (const std::runtime_error&) {
        exceptionThrown = true;
    }

    if (!exceptionThrown) {
        throw std::runtime_error("Zero-length incoming frame validation failed");
    }
}

// Test 9: Reject a null pointer when the input size is nonzero.
void testNullInputPointer() {
    FrameDecoder decoder;
    bool exceptionThrown = false;

    try {
        decoder.feed(nullptr, 1);
    }
    catch (const std::invalid_argument&) {
        exceptionThrown = true;
    }

    if (!exceptionThrown) {
        throw std::runtime_error("Null input pointer validation failed");
    }
}

// Test 10: Decode a frame when its payload arrives in separate chunks.
void testPayloadReceivedInChunks() {
    const std::string message = "HELLO";
    const auto frame = Frame::encode(message);

    FrameDecoder decoder;

    const auto first = decoder.feed(frame.data(), 6);

    if (!first.empty()) {
        throw std::runtime_error("Incomplete payload was processed too early");
    }

    const auto second = decoder.feed(
        frame.data() + 6,
        frame.size() - 6
    );

    if (second.size() != 1 || second[0] != message) {
        throw std::runtime_error("Chunked payload decoding failed");
    }
}

// Test 11: Reset the decoder while a frame is incomplete.
void testDecoderReset() {
    const auto incompleteFrame = Frame::encode("OLD");
    const auto newFrame = Frame::encode("BINGO");

    FrameDecoder decoder;

    const auto partial = decoder.feed(
        incompleteFrame.data(),
        5
    );

    if (!partial.empty()) {
        throw std::runtime_error("Incomplete frame was processed before reset");
    }

    decoder.reset();

    const auto messages = decoder.feed(
        newFrame.data(),
        newFrame.size()
    );

    if (messages.size() != 1 || messages[0] != "BINGO") {
        throw std::runtime_error("Decoder reset failed");
    }
}

// Test 12: Accept a message exactly at the maximum frame size.
void testMaximumFrameSize() {
    const std::string message(Frame::MAX_FRAME_SIZE, 'A');

    const auto frame = Frame::encode(message);

    if (frame.size() != 4 + Frame::MAX_FRAME_SIZE) {
        throw std::runtime_error("Maximum frame encoding failed");
    }

    FrameDecoder decoder;

    const auto messages = decoder.feed(
        frame.data(),
        frame.size()
    );

    if (messages.size() != 1 || messages[0] != message) {
        throw std::runtime_error("Maximum frame decoding failed");
    }
}

int main() {
    const std::vector<std::pair<std::string, void(*)()>> tests = {
        {"Frame encoding", testFrameEncoding},
        {"Frame decoding", testFrameDecoding},
        {"Partial frame", testPartialFrame},
        {"Multiple frames", testMultipleFrames},
        {"Empty message validation", testEmptyMessage},
        {"Oversized frame validation", testOversizedFrame},
        {"Oversized message encoding", testOversizedMessageEncoding},
        {"Zero-length incoming frame", testZeroLengthIncomingFrame},
        {"Null input pointer", testNullInputPointer},
        {"Payload received in chunks", testPayloadReceivedInChunks},
        {"Decoder reset", testDecoderReset},
        {"Maximum frame size", testMaximumFrameSize}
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
