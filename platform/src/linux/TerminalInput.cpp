#include "bingo/platform/TerminalInput.h"

#include <cerrno>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <termios.h>
#include <unistd.h>

namespace bingo::platform {

namespace {

class TerminalMode {
private:
    termios originalSettings{};
    bool active = false;

public:
    TerminalMode() {
        if (!isatty(STDIN_FILENO)) {
            throw std::runtime_error(
                "Standard input is not a terminal"
            );
        }

        if (tcgetattr(STDIN_FILENO, &originalSettings) == -1) {
            throw std::runtime_error(
                "Failed to read terminal settings"
            );
        }

        termios newSettings = originalSettings;

        newSettings.c_lflag &= static_cast<tcflag_t>(
            ~(ICANON | ECHO)
        );

        newSettings.c_cc[VMIN] = 0;
        newSettings.c_cc[VTIME] = 0;

        if (tcsetattr(STDIN_FILENO, TCSANOW, &newSettings) == -1) {
            throw std::runtime_error(
                "Failed to configure terminal input"
            );
        }

        active = true;
    }

    ~TerminalMode() {
        if (active) {
            tcsetattr(STDIN_FILENO, TCSANOW, &originalSettings);
        }
    }

    TerminalMode(const TerminalMode&) = delete;
    TerminalMode& operator=(const TerminalMode&) = delete;
};

void discardPendingInput() {
    tcflush(STDIN_FILENO, TCIFLUSH);
}

// Arrow, function and editing keys arrive as escape sequences. Track them so
// that their printable bytes are not typed into the line.
enum class Escape { NONE, STARTED, CONTROL, SINGLE };

// Returns true when the byte belongs to an escape sequence.
bool consumeEscape(Escape& escape, char character) {
    if (character == '\x1b') {
        escape = Escape::STARTED;
        return true;
    }

    // A control character such as Enter ends any unfinished sequence.
    if (static_cast<unsigned char>(character) < 32) {
        escape = Escape::NONE;
        return false;
    }

    switch (escape) {
    case Escape::NONE:
        return false;
    case Escape::STARTED:
        if (character == '[') {
            escape = Escape::CONTROL;
            return true;
        }
        if (character == 'O') {
            escape = Escape::SINGLE;
            return true;
        }
        escape = Escape::NONE;
        return false;
    case Escape::CONTROL:
        if (character >= '@' && character <= '~') {
            escape = Escape::NONE;
        }
        return true;
    case Escape::SINGLE:
        escape = Escape::NONE;
        return true;
    }

    return false;
}

}

std::mutex& TerminalInput::outputMutex() {
    static std::mutex mutex;
    return mutex;
}

std::optional<std::string> TerminalInput::readLine(
    const std::string& prompt,
    const std::function<InputState()>& getInputState,
    const std::function<std::vector<std::string>()>& takeNotifications,
    bool allowText
) {
    TerminalMode terminalMode;

    std::string input;
    bool promptDisplayed = false;
    InputState previousState = InputState::DISABLED;
    Escape escape = Escape::NONE;

    discardPendingInput();

    while (true) {
        const InputState state = getInputState();

        const auto notifications = takeNotifications
            ? takeNotifications() : std::vector<std::string>{};

        if (!notifications.empty()) {
            std::lock_guard<std::mutex> lock(outputMutex());

            std::cout << '\n';

            for (const auto& notification : notifications) {
                std::cout << notification << '\n';
            }

            if (state == InputState::ENABLED) {
                std::cout << prompt << input << std::flush;
                promptDisplayed = true;
            }
        }

        if (state == InputState::STOP) {
            return std::nullopt;
        }

        if (state == InputState::DISABLED) {
            input.clear();
            escape = Escape::NONE;
            promptDisplayed = false;
        }
        else if (state == InputState::ENABLED) {
            if (previousState == InputState::DISABLED) {
                discardPendingInput();
            }

            if (!promptDisplayed) {
                std::lock_guard<std::mutex> lock(outputMutex());

                std::cout << prompt << std::flush;
                promptDisplayed = true;
            }
        }

        previousState = state;

        pollfd descriptor{};
        descriptor.fd = STDIN_FILENO;
        descriptor.events = POLLIN;

        const int result = poll(&descriptor, 1, 50);

        if (result == -1) {
            if (errno == EINTR) {
                continue;
            }

            throw std::runtime_error(
                "Failed to poll terminal input"
            );
        }

        if (result == 0) {
            // The bytes of a sequence arrive together, so a pause means the
            // Escape key was pressed on its own.
            escape = Escape::NONE;
            continue;
        }

        if (descriptor.revents & POLLNVAL) {
            throw std::runtime_error(
                "Invalid terminal input descriptor"
            );
        }

        if (descriptor.revents & (POLLERR | POLLHUP)) {
            return std::nullopt;
        }

        if (!(descriptor.revents & POLLIN)) {
            continue;
        }

        char character = '\0';

        const ssize_t bytesRead = read(
            STDIN_FILENO,
            &character,
            1
        );

        if (bytesRead == -1) {
            if (errno == EINTR || errno == EAGAIN ||
                errno == EWOULDBLOCK) {
                continue;
            }

            throw std::runtime_error(
                "Failed to read terminal input"
            );
        }

        if (bytesRead == 0) {
            return std::nullopt;
        }

        if (getInputState() != InputState::ENABLED) {
            input.clear();
            promptDisplayed = false;
            previousState = InputState::DISABLED;
            continue;
        }

        if (consumeEscape(escape, character)) {
            continue;
        }

        if (character == '\n' || character == '\r') {
            std::lock_guard<std::mutex> lock(outputMutex());

            std::cout << '\n';
            return input;
        }

        if (character == 127 || character == '\b') {
            if (!input.empty()) {
                input.pop_back();

                std::lock_guard<std::mutex> lock(outputMutex());

                std::cout << "\b \b" << std::flush;
            }

            continue;
        }

        const bool acceptedCharacter =
            allowText
                ? character >= 32 && character <= 126
                : character >= '0' && character <= '9';

        if (acceptedCharacter) {
            input += character;

            std::lock_guard<std::mutex> lock(outputMutex());

            std::cout << character << std::flush;
        }
    }
}

}