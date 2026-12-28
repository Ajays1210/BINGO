#ifndef BINGO_LOGGER_H
#define BINGO_LOGGER_H

#include <chrono>
#include <iostream>
#include <mutex>
#include <sstream>
#include <utility>

namespace bingo::logging {

class Logger {
private:
    static std::mutex& outputMutex() {
        static std::mutex mutex;
        return mutex;
    }

    template <typename... Values>
    static void write(
        std::ostream& output,
        const char* level,
        Values&&... values
    ) {
        std::ostringstream message;
        (message << ... << std::forward<Values>(values));

        const auto timestamp = std::chrono::duration_cast<
            std::chrono::milliseconds
        >(
            std::chrono::system_clock::now().time_since_epoch()
        ).count();

        std::lock_guard<std::mutex> lock(outputMutex());
        output << "[unix_ms=" << timestamp << "] ["
               << level << "] " << message.str() << '\n';
    }

public:
    template <typename... Values>
    static void info(Values&&... values) {
        write(std::clog, "INFO", std::forward<Values>(values)...);
    }

    template <typename... Values>
    static void warning(Values&&... values) {
        write(std::clog, "WARN", std::forward<Values>(values)...);
    }

    template <typename... Values>
    static void error(Values&&... values) {
        write(std::cerr, "ERROR", std::forward<Values>(values)...);
    }
};

} // namespace bingo::logging

#endif
