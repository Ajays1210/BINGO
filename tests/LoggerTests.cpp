#include "bingo/logging/Logger.h"

#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

} // namespace

int main() {
    auto* previousBuffer = std::clog.rdbuf();

    try {
        std::ostringstream captured;
        std::clog.rdbuf(captured.rdbuf());

        constexpr int threadCount = 4;
        constexpr int messagesPerThread = 25;
        std::vector<std::thread> workers;
        workers.reserve(threadCount);

        for (int thread = 0; thread < threadCount; ++thread) {
            workers.emplace_back([thread]() {
                for (int message = 0; message < messagesPerThread; ++message) {
                    bingo::logging::Logger::info(
                        "worker=", thread, " message=", message
                    );
                }
            });
        }

        for (auto& worker : workers) {
            worker.join();
        }

        bingo::logging::Logger::warning("warning-level-check");
        std::clog.rdbuf(previousBuffer);

        std::istringstream lines(captured.str());
        std::string line;
        int lineCount = 0;
        while (std::getline(lines, line)) {
            expect(
                line.starts_with("[unix_ms="),
                "Log entry is missing its timestamp"
            );
            expect(
                line.find("] [INFO] ") != std::string::npos ||
                line.find("] [WARN] ") != std::string::npos,
                "Log entry is missing its severity"
            );
            ++lineCount;
        }

        expect(
            lineCount == threadCount * messagesPerThread + 1,
            "Concurrent log entries were lost or interleaved"
        );

        std::cout << "[PASS] Timestamped, leveled, thread-safe logging\n";
        return EXIT_SUCCESS;
    }
    catch (const std::exception& exception) {
        std::clog.rdbuf(previousBuffer);
        std::cerr << "Logger test failed: " << exception.what() << '\n';
        return EXIT_FAILURE;
    }
}
