#include "bingo/network/Discovery.h"
#include "bingo/network/Port.h"

#include <functional>
#include <string_view>

namespace bingo::network {
namespace {

constexpr std::string_view REQUEST = "BINGO_DISCOVER 1";
constexpr std::string_view REPLY_PREFIX = "BINGO_SERVER ";

}

using boost::asio::ip::udp;

DiscoveryResponder::DiscoveryResponder(
    boost::asio::io_context& ioContext,
    std::uint16_t serverPort,
    std::uint16_t discoveryPort
)
    : socket(ioContext, udp::endpoint(udp::v4(), discoveryPort)),
      reply(std::string(REPLY_PREFIX) + std::to_string(serverPort)) {
    receive();
}

std::uint16_t DiscoveryResponder::port() const {
    return socket.local_endpoint().port();
}

void DiscoveryResponder::stop() {
    boost::system::error_code ignored;
    socket.cancel(ignored);
    socket.close(ignored);
}

void DiscoveryResponder::receive() {
    socket.async_receive_from(
        boost::asio::buffer(request),
        sender,
        [this](const boost::system::error_code& error, std::size_t size) {
            if (error == boost::asio::error::operation_aborted) {
                return;
            }

            if (!error && std::string_view(request, size) == REQUEST) {
                boost::system::error_code ignored;
                socket.send_to(
                    boost::asio::buffer(reply), sender, 0, ignored);
            }

            receive();
        }
    );
}

std::optional<ServerAddress> discoverServer(
    std::chrono::milliseconds timeout,
    const std::string& target,
    std::uint16_t discoveryPort
) {
    boost::asio::io_context ioContext;
    udp::socket socket(ioContext, udp::endpoint(udp::v4(), 0));
    boost::system::error_code error;
    socket.set_option(boost::asio::socket_base::broadcast(true), error);

    const udp::endpoint destination(
        boost::asio::ip::make_address_v4(target), discoveryPort);
    socket.send_to(boost::asio::buffer(REQUEST), destination, 0, error);

    if (error) {
        return std::nullopt;
    }

    std::optional<ServerAddress> found;
    udp::endpoint sender;
    char buffer[32]{};

    // Anything can send to this port, so keep listening until a valid reply
    // arrives or the time runs out.
    std::function<void()> receive = [&] {
        socket.async_receive_from(
            boost::asio::buffer(buffer),
            sender,
            [&](const boost::system::error_code& receiveError,
                std::size_t size) {
                if (receiveError == boost::asio::error::operation_aborted) {
                    return;
                }

                const std::string_view text(buffer, size);
                std::uint16_t port = 0;

                if (!receiveError && text.starts_with(REPLY_PREFIX) &&
                    parsePort(text.substr(REPLY_PREFIX.size()), port)) {
                    found = ServerAddress{sender.address().to_string(), port};
                    return;
                }

                receive();
            }
        );
    };
    receive();

    ioContext.run_for(timeout);
    return found;
}

}
