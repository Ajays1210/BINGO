#include "bingo/platform/TerminalInput.h"

#include <conio.h>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <chrono>

namespace bingo::platform {

namespace {

void discardPendingInput() {
    while (_kbhit()) {
        _getch();
    }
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
    std::string input;
    bool promptDisplayed = false;
    InputState previousState = InputState::DISABLED;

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

        if (!_kbhit()) {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(50)
            );

            continue;
        }

        const int character = _getch();

        if (character == 0 || character == 224) {
            if (_kbhit()) {
                _getch();
            }

            continue;
        }

        if (getInputState() != InputState::ENABLED) {
            input.clear();
            promptDisplayed = false;
            previousState = InputState::DISABLED;
            continue;
        }

        if (character == '\r') {
            std::lock_guard<std::mutex> lock(outputMutex());

            std::cout << '\n';
            return input;
        }

        if (character == 8) {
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
            input += static_cast<char>(character);

            std::lock_guard<std::mutex> lock(outputMutex());

            std::cout << static_cast<char>(character) << std::flush;
        }
    }
}

}