#ifndef BINGO_FRAME_H
#define BINGO_FRAME_H

#include <cstdint>
#include <string>
#include <vector>

namespace bingo::protocol {

    class Frame {
    public:
        static constexpr std::uint32_t MAX_FRAME_SIZE = 16 * 1024;

        static std::vector<std::uint8_t> encode(
            const std::string& message
        );
    };


}

#endif
