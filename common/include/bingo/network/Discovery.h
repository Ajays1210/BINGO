#ifndef BINGO_DISCOVERY_H
#define BINGO_DISCOVERY_H

#include <boost/asio.hpp>

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace bingo::network {

inline constexpr std::uint16_t DISCOVERY_PORT = 4001;

struct ServerAddress {
    std::string host;
    std::uint16_t port = 0;
};

// Answers LAN discovery requests with the server's TCP port. Runs on the
// given io_context until it stops.
class DiscoveryResponder {
public:
    DiscoveryResponder(
        boost::asio::io_context& ioContext,
        std::uint16_t serverPort,
        std::uint16_t discoveryPort = DISCOVERY_PORT
    );

    std::uint16_t port() const;
    void stop();

private:
    void receive();

    boost::asio::ip::udp::socket socket;
    boost::asio::ip::udp::endpoint sender;
    char request[32]{};
    std::string reply;
};

// Broadcasts a request and returns the first server that answers in time.
std::optional<ServerAddress> discoverServer(
    std::chrono::milliseconds timeout = std::chrono::seconds(2),
    const std::string& target = "255.255.255.255",
    std::uint16_t discoveryPort = DISCOVERY_PORT
);

}

#endif
