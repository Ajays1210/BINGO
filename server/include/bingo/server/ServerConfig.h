#ifndef BINGO_SERVER_CONFIG_H
#define BINGO_SERVER_CONFIG_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace bingo::server {

struct ServerConfig {
    static constexpr std::size_t DEFAULT_MAX_CONNECTIONS = 64;

    std::uint16_t tcpPort = 4000;
    std::uint16_t discoveryPort = 4001;
    std::size_t maxConnections = DEFAULT_MAX_CONNECTIONS;
    std::chrono::milliseconds handshakeTimeout{std::chrono::seconds(5)};
    std::chrono::milliseconds turnTimeout{std::chrono::seconds(60)};
    std::chrono::milliseconds idleTimeout{std::chrono::minutes(10)};
    std::chrono::milliseconds waitingTimeout{std::chrono::minutes(30)};
    // Time a disconnected player may reclaim an in-memory game session.
    std::chrono::milliseconds reconnectGracePeriod{std::chrono::seconds(60)};
    std::chrono::milliseconds maintenanceInterval{std::chrono::milliseconds(100)};

    void validate() const {
        if (maxConnections == 0) {
            throw std::invalid_argument(
                "Maximum connections must be greater than zero"
            );
        }

        if (handshakeTimeout <= std::chrono::milliseconds::zero() ||
            turnTimeout <= std::chrono::milliseconds::zero() ||
            idleTimeout <= std::chrono::milliseconds::zero() ||
            waitingTimeout <= std::chrono::milliseconds::zero() ||
            reconnectGracePeriod <= std::chrono::milliseconds::zero() ||
            maintenanceInterval <= std::chrono::milliseconds::zero()) {
            throw std::invalid_argument(
                "Server timeout and maintenance values must be greater than zero"
            );
        }
    }
};

} // namespace bingo::server

#endif
