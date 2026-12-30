// Feeds the Linux terminal reader through a pseudo-terminal.
#include "bingo/platform/TerminalInput.h"

#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <future>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using bingo::platform::InputState;
using bingo::platform::TerminalInput;
using namespace std::chrono_literals;

namespace {

// Types each chunk, pausing between them, and returns the line that was read.
std::string readTyped(int master, const std::vector<std::string>& chunks) {
    auto line = std::async(std::launch::async, [] {
        TerminalInput terminal;
        return terminal.readLine(
            "> ", [] { return InputState::ENABLED; }, {}, true);
    });

    // The reader discards anything typed before it is ready.
    std::this_thread::sleep_for(200ms);
    for (const auto& chunk : chunks) {
        if (write(master, chunk.data(), chunk.size()) !=
            static_cast<ssize_t>(chunk.size())) {
            std::exit(1);
        }
        std::this_thread::sleep_for(150ms);
    }

    return line.get().value_or("<none>");
}

int failures = 0;

void expect(const std::string& actual, const std::string& expected,
            const char* what) {
    if (actual != expected) {
        std::cerr << what << ": expected '" << expected << "', got '"
                  << actual << "'\n";
        ++failures;
    }
}

} // namespace

int main() {
    const int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master == -1 || grantpt(master) != 0 || unlockpt(master) != 0) {
        std::cerr << "Cannot open a pseudo-terminal\n";
        return 1;
    }
    const int slave = open(ptsname(master), O_RDWR | O_NOCTTY);
    if (slave == -1 || dup2(slave, STDIN_FILENO) == -1) {
        std::cerr << "Cannot use the pseudo-terminal as input\n";
        return 1;
    }

    expect(readTyped(master, {"bob\x1b[D\n"}), "bob", "arrow key");
    expect(readTyped(master, {"a\x1b[3~b\x1bOPc\x1b[1;5Cd\n"}), "abcd",
           "delete, function and modified keys");
    expect(readTyped(master, {"x\x1b", "[Ollie]\n"}), "x[Ollie]",
           "lone Escape followed by typing");
    expect(readTyped(master, {"y\x1b\n"}), "y", "Escape then Enter");

    return failures == 0 ? 0 : 1;
}
