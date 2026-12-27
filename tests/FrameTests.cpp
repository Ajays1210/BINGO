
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
}

void testFrameDecoding() {
    const std::string message = "HELLO";
    const auto frame = Frame::encode(message);

    FrameDecoder decoder;
    const auto messages = decoder.feed(frame.data(), frame.size());

    require(
        messages.size() == 1 && messages[0] == message,
        "Frame decoding failed"
    );
}

void testPartialFrame() {
    const std::string message = "HELLO";
    const auto frame = Frame::encode(message);

    FrameDecoder decoder;

    const auto first = decoder.feed(frame.data(), 3);
    require(first.empty(), "Partial header was processed too early");

    const auto second = decoder.feed(
        frame.data() + 3,
        frame.size() - 3
    );

    require(
        second.size() == 1 && second[0] == message,
        "Partial frame decoding failed"
    );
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

    require(
        messages.size() == 2 &&
        messages[0] == "HELLO" &&
        messages[1] == "BINGO",
        "Multiple frame decoding failed"
    );
}

void testEmptyMessage() {
    bool exceptionThrown = false;

    try {
        Frame::encode("");
    }
    catch (const std::invalid_argument&) {
        exceptionThrown = true;
    }

    require(exceptionThrown, "Empty message was not rejected");
}

void testOversizedFrame() {
    const std::vector<std::uint8_t> header = {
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

    require(exceptionThrown, "Oversized frame was not rejected");
}

void testOversizedMessageEncoding() {
    const std::string message(Frame::MAX_FRAME_SIZE + 1, 'A');

    bool exceptionThrown = false;

    try {
        Frame::encode(message);
    }
    catch (const std::length_error&) {
        exceptionThrown = true;
    }

    require(exceptionThrown, "Oversized message encoding was not rejected");
}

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

    require(exceptionThrown, "Zero-length frame was not rejected");
}

void testNullInputPointer() {
    FrameDecoder decoder;
    bool exceptionThrown = false;

    try {
        decoder.feed(nullptr, 1);
    }
    catch (const std::invalid_argument&) {
        exceptionThrown = true;
    }

    require(exceptionThrown, "Null input pointer was not rejected");
}

void testPayloadReceivedInChunks() {
    const std::string message = "HELLO";
    const auto frame = Frame::encode(message);

    FrameDecoder decoder;

    const auto first = decoder.feed(frame.data(), 6);
    require(first.empty(), "Incomplete payload was processed too early");

    const auto second = decoder.feed(
        frame.data() + 6,
        frame.size() - 6
    );

    require(
        second.size() == 1 && second[0] == message,
        "Chunked payload decoding failed"
    );
}

void testDecoderReset() {
    const auto incompleteFrame = Frame::encode("OLD");
    const auto newFrame = Frame::encode("BINGO");

    FrameDecoder decoder;

    const auto partial = decoder.feed(
        incompleteFrame.data(),
        5
    );

    require(partial.empty(), "Incomplete frame was processed before reset");

    decoder.reset();

    const auto messages = decoder.feed(
        newFrame.data(),
        newFrame.size()
    );

    require(
        messages.size() == 1 && messages[0] == "BINGO",
        "Decoder reset failed"
    );
}

void testMaximumFrameSize() {
    const std::string message(Frame::MAX_FRAME_SIZE, 'A');
    const auto frame = Frame::encode(message);

    require(
        frame.size() == 4 + Frame::MAX_FRAME_SIZE,
        "Maximum frame encoding failed"
    );

    FrameDecoder decoder;
    const auto messages = decoder.feed(frame.data(), frame.size());

    require(
        messages.size() == 1 && messages[0] == message,
        "Maximum frame decoding failed"
    );
}

// New regression tests

void testHeaderReceivedOneByteAtATime() {
    const std::string message = "BINGO";
    const auto frame = Frame::encode(message);

    FrameDecoder decoder;

    for (std::size_t i = 0; i < 4; ++i) {
        const auto result = decoder.feed(&frame[i], 1);
        require(result.empty(), "Incomplete header was processed");
    }

    const auto result = decoder.feed(
        frame.data() + 4,
        frame.size() - 4
    );

    require(
        result.size() == 1 && result[0] == message,
        "One-byte header delivery failed"
    );
}

void testEmptyInputPreservesPartialFrame() {
    const std::string message = "HELLO";
    const auto frame = Frame::encode(message);

    FrameDecoder decoder;

    const auto first = decoder.feed(frame.data(), 5);
    require(first.empty(), "Incomplete frame was processed too early");

    const auto empty = decoder.feed(nullptr, 0);
    require(empty.empty(), "Empty input unexpectedly produced a message");

    const auto remaining = decoder.feed(
        frame.data() + 5,
        frame.size() - 5
    );

    require(
        remaining.size() == 1 && remaining[0] == message,
        "Empty input disturbed the partial frame"
    );
}

void testMultipleFramesWithPartialTrailingFrame() {
    const auto firstFrame = Frame::encode("FIRST");
    const auto secondFrame = Frame::encode("SECOND");
    const auto thirdFrame = Frame::encode("THIRD");

    std::vector<std::uint8_t> combined = firstFrame;

    combined.insert(
        combined.end(),
        secondFrame.begin(),
        secondFrame.end()
    );

    // Append only part of the third frame.
    combined.insert(
        combined.end(),
        thirdFrame.begin(),
        thirdFrame.begin() + 6
    );

    FrameDecoder decoder;

    const auto firstResult = decoder.feed(
        combined.data(),
        combined.size()
    );

    require(
        firstResult.size() == 2 &&
        firstResult[0] == "FIRST" &&
        firstResult[1] == "SECOND",
        "Complete frames before partial trailing frame were not decoded"
    );

    const auto secondResult = decoder.feed(
        thirdFrame.data() + 6,
        thirdFrame.size() - 6
    );

    require(
        secondResult.size() == 1 &&
        secondResult[0] == "THIRD",
        "Partial trailing frame was not completed correctly"
    );
}

void testResetAfterMalformedFrame() {
    const std::vector<std::uint8_t> invalidHeader = {
        0x00, 0x10, 0x00, 0x01
    };

    FrameDecoder decoder;
    bool exceptionThrown = false;

    try {
        decoder.feed(invalidHeader.data(), invalidHeader.size());
    }
    catch (const std::length_error&) {
        exceptionThrown = true;
    }

    require(exceptionThrown, "Malformed frame was not rejected");

    decoder.reset();

    const auto validFrame = Frame::encode("RECOVERED");
    const auto result = decoder.feed(
        validFrame.data(),
        validFrame.size()
    );

    require(
        result.size() == 1 && result[0] == "RECOVERED",
        "Decoder did not recover after reset"
    );
}

} // namespace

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
        {"Maximum frame size", testMaximumFrameSize},
        {"One-byte header delivery", testHeaderReceivedOneByteAtATime},
        {"Empty input preserves partial frame", testEmptyInputPreservesPartialFrame},
        {"Multiple frames with partial trailing frame", testMultipleFramesWithPartialTrailingFrame},
        {"Reset after malformed frame", testResetAfterMalformedFrame}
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
