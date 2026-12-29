#include "bingo/server/ServerConfig.h"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

} // namespace

int main() {
    try {
        bingo::server::ServerConfig config;
        config.validate();

        expect(config.tcpPort == 4000, "Unexpected default TCP port");
        expect(config.discoveryPort == 4001, "Unexpected discovery port");
        expect(
            config.maxConnections ==
                bingo::server::ServerConfig::DEFAULT_MAX_CONNECTIONS,
            "Unexpected default connection limit"
        );
        expect(
            config.handshakeTimeout == std::chrono::seconds(5),
            "Unexpected handshake timeout"
        );
        expect(
            config.turnTimeout == std::chrono::seconds(60),
            "Unexpected turn timeout"
        );
        expect(
            config.idleTimeout == std::chrono::minutes(10),
            "Unexpected idle timeout"
        );
        expect(
            config.waitingTimeout == std::chrono::minutes(30),
            "Unexpected waiting-room timeout"
        );
        expect(
            config.reconnectGracePeriod == std::chrono::seconds(60),
            "Unexpected reconnect grace period"
        );
        expect(
            config.maintenanceInterval == std::chrono::milliseconds(100),
            "Unexpected maintenance interval"
        );

        config.maxConnections = 0;
        bool rejected = false;
        try {
            config.validate();
        }
        catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "Zero connection limit was accepted");

        config.maxConnections = 1;
        config.handshakeTimeout = std::chrono::milliseconds::zero();
        rejected = false;
        try {
            config.validate();
        }
        catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "Zero handshake timeout was accepted");

        config.handshakeTimeout = std::chrono::seconds(5);
        config.maintenanceInterval = std::chrono::milliseconds::zero();
        rejected = false;
        try {
            config.validate();
        }
        catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "Zero maintenance interval was accepted");

        config.maintenanceInterval = std::chrono::milliseconds(100);
        config.turnTimeout = std::chrono::milliseconds::zero();
        rejected = false;
        try {
            config.validate();
        }
        catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "Zero turn timeout was accepted");

        config.turnTimeout = std::chrono::seconds(60);
        config.idleTimeout = std::chrono::milliseconds::zero();
        rejected = false;
        try {
            config.validate();
        }
        catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "Zero idle timeout was accepted");

        config.idleTimeout = std::chrono::minutes(10);
        config.waitingTimeout = std::chrono::milliseconds::zero();
        rejected = false;
        try {
            config.validate();
        }
        catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "Zero waiting timeout was accepted");

        config.waitingTimeout = std::chrono::minutes(30);
        config.reconnectGracePeriod = std::chrono::milliseconds::zero();
        rejected = false;
        try {
            config.validate();
        }
        catch (const std::invalid_argument&) {
            rejected = true;
        }
        expect(rejected, "Zero reconnect grace period was accepted");

        std::cout << "[PASS] Server configuration defaults and validation\n";
        return EXIT_SUCCESS;
    }
    catch (const std::exception& exception) {
        std::cerr << "Server configuration test failed: "
                  << exception.what() << '\n';
        return EXIT_FAILURE;
    }
}
