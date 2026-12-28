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

}
