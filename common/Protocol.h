
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <string>

namespace Protocol {
    constexpr char MESSAGE_END = '\n';

    inline std::string makeMessage(const std::string& message) {
        return message + MESSAGE_END;
    }
}

#endif
