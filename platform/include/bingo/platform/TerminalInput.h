#ifndef BINGO_TERMINAL_INPUT_H
#define BINGO_TERMINAL_INPUT_H

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace bingo::platform {

    enum class InputState {
        ENABLED,
        DISABLED,
        STOP
    };

    class TerminalInput {
    public:
        static std::mutex& outputMutex();

        std::optional<std::string> readLine(
            const std::string& prompt,
            const std::function<InputState()>& getInputState,
            const std::function<std::vector<std::string>()>&
                takeNotifications = {},
            bool allowText = false
        );
    };

}

#endif