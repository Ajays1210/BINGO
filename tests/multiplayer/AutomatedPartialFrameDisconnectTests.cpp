#include "MultiplayerTestHelpers.h"

#include "bingo/protocol/Frame.h"

#include <array>
#include <iostream>

using namespace multiplayer_test;
using Tcp = boost::asio::ip::tcp;

namespace {
void sendFrame(Tcp::socket& socket, const Message& message) {
    const auto frame = bingo::protocol::Frame::encode(message.serialize());
    boost::asio::write(socket, boost::asio::buffer(frame));
}

Message receiveFrame(Tcp::socket& socket) {
    std::array<std::uint8_t, 4> header{};
    boost::asio::read(socket, boost::asio::buffer(header));
    const auto size = (static_cast<std::uint32_t>(header[0]) << 24) |
                      (static_cast<std::uint32_t>(header[1]) << 16) |
                      (static_cast<std::uint32_t>(header[2]) << 8) |
                      static_cast<std::uint32_t>(header[3]);
    require(size > 0 && size <= bingo::protocol::Frame::MAX_FRAME_SIZE,
            "Server sent invalid handshake frame size");
    std::string body(size, '\0');
    boost::asio::read(socket, boost::asio::buffer(body));
    std::string error;
    auto message = Message::deserialize(body, error);
    require(message.has_value(), "Server sent malformed handshake message");
    return *message;
}

void runPartialDisconnect(bool partialHeader) {
    RunningServer server;
    boost::asio::io_context io;
    Tcp::socket broken(io);
    broken.connect(Tcp::endpoint(boost::asio::ip::address_v4::loopback(),
                                 server.port()));

    auto connect = request(MessageType::CONNECT, 1);
    connect.payload = {{"player_name", "PartialFrame"}};
    sendFrame(broken, connect);
    const auto connected = receiveFrame(broken);
    require(connected.type == MessageType::CONNECTED && connected.requestId == 1,
            "Partial-frame client handshake failed");

    if (partialHeader) {
        const std::array<std::uint8_t, 2> bytes{0, 0};
        boost::asio::write(broken, boost::asio::buffer(bytes));
    } else {
        Message create = request(MessageType::CREATE_ROOM, 2);
        const auto frame = bingo::protocol::Frame::encode(create.serialize());
        const std::array<std::uint8_t, 4> header{
            frame[0], frame[1], frame[2], frame[3]};
        boost::asio::write(broken, boost::asio::buffer(header));
        const auto partialSize = std::max<std::size_t>(1, (frame.size() - 4) / 2);
        boost::asio::write(broken,
            boost::asio::buffer(frame.data() + 4, partialSize));
    }
    boost::system::error_code ignored;
    broken.shutdown(Tcp::socket::shutdown_both, ignored);
    broken.close(ignored);

    // A fresh, valid session must still register and use room state on this
    // server after the previous handler observes its incomplete frame EOF.
    TcpConnection healthy(io);
    healthy.connect("127.0.0.1", server.port());
    connectPlayer(healthy, "HealthyPlayer", 10);
    const auto room = createRoom(healthy, 11);
    require(room != 0, "Server did not recover after partial-frame disconnect");
    healthy.close();
    server.stop();
}
}

int main() try {
    runPartialDisconnect(true);
    runPartialDisconnect(false);
    std::cout << "Server partial-frame disconnect recovery passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
