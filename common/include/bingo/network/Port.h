#ifndef BINGO_PORT_H
#define BINGO_PORT_H

#include <charconv>
#include <cstdint>
#include <string_view>

namespace bingo::network {

// Accepts a whole decimal number from 1 to 65535.
inline bool parsePort(std::string_view text, std::uint16_t& port) {
    std::uint16_t value = 0;
    const char* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);

    if (result.ec != std::errc{} || result.ptr != end || value == 0) {
        return false;
    }

    port = value;
    return true;
}

}

#endif
