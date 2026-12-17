
#ifndef BINGO_TERMINAL_INPUT_H
#define BINGO_TERMINAL_INPUT_H

#include <functional>
#include <optional>
#include <string>

namespace bingo::platform {

    enum class InputState {
        ENABLED,
        DISABLED,
        STOP
    };

    class TerminalInput {
    public:
        std::optional<std::string> readLine(
            const std::string& prompt,
            const std::function<InputState()>& getInputState
        );
    };

}

#endif
