
#include "bingo/protocol/Frame.h"

#include <stdexcept>

namespace bingo::protocol {

std::vector<std::uint8_t> Frame::encode(
    const std::string& message
) {
    if (message.empty()) {
        throw std::invalid_argument("Cannot encode an empty message");
    }

    if (message.size() > MAX_FRAME_SIZE) {
        throw std::length_error("Message exceeds maximum frame size");
    }

    const auto length = static_cast<std::uint32_t>(message.size());

    std::vector<std::uint8_t> frame;
    frame.reserve(4 + message.size());

    // Store the message length in big-endian order.
    frame.push_back(static_cast<std::uint8_t>((length >> 24) & 0xFF));
    frame.push_back(static_cast<std::uint8_t>((length >> 16) & 0xFF));
    frame.push_back(static_cast<std::uint8_t>((length >> 8) & 0xFF));
    frame.push_back(static_cast<std::uint8_t>(length & 0xFF));

    // Append the actual message.
    for (unsigned char character : message) {
        frame.push_back(character);
    }

    return frame;
}

std::vector<std::string> FrameDecoder::feed(
    const std::uint8_t* data,
    std::size_t size
) {
    if (data == nullptr && size > 0) {
        throw std::invalid_argument("Invalid input data");
    }

    if (size > 0) {
        buffer.insert(buffer.end(), data, data + size);
    }

    std::vector<std::string> messages;

    while (buffer.size() >= 4) {
        // Read the 4-byte big-endian message length.
        const std::uint32_t length =
            (static_cast<std::uint32_t>(buffer[0]) << 24) |
            (static_cast<std::uint32_t>(buffer[1]) << 16) |
            (static_cast<std::uint32_t>(buffer[2]) << 8) |
            static_cast<std::uint32_t>(buffer[3]);

        if (length == 0) {
            throw std::runtime_error("Received an empty frame");
        }

        if (length > Frame::MAX_FRAME_SIZE) {
            throw std::length_error("Received an oversized frame");
        }

        const std::size_t frameSize = 4 + static_cast<std::size_t>(length);

        // Wait until the complete message has arrived.
        if (buffer.size() < frameSize) {
            break;
        }

        // Extract the message without its 4-byte header.
        std::string message(
            buffer.begin() + 4,
            buffer.begin() + static_cast<std::ptrdiff_t>(frameSize)
        );

        messages.push_back(std::move(message));

        // Remove the processed frame.
        buffer.erase(
            buffer.begin(),
            buffer.begin() + static_cast<std::ptrdiff_t>(frameSize)
        );
    }

    return messages;
}

void FrameDecoder::reset() {
    buffer.clear();
}

}
