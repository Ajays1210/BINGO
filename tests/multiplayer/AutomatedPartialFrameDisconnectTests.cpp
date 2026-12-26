
#include "MultiplayerTestHelpers.h"

#include "bingo/protocol/Frame.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>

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

    const auto size =
        (static_cast<std::uint32_t>(header[0]) << 24) |
        (static_cast<std::uint32_t>(header[1]) << 16) |
        (static_cast<std::uint32_t>(header[2]) << 8) |
        static_cast<std::uint32_t>(header[3]);

    require(
        size > 0 && size <= bingo::protocol::Frame::MAX_FRAME_SIZE,
        "Server sent invalid handshake frame size"
    );

    std::string body(size, '\0');
    boost::asio::read(socket, boost::asio::buffer(body));

    std::string error;
    auto message = Message::deserialize(body, error);

    require(message.has_value(), "Server sent malformed handshake message");

    return *message;
}

void connectRawClient(Tcp::socket& socket, std::uint16_t port) {
    socket.connect(Tcp::endpoint(
        boost::asio::ip::address_v4::loopback(),
        port
    ));

    auto connect = request(MessageType::CONNECT, 1);
    connect.payload = {
        {"player_name", "MalformedFrameClient"}
    };

    sendFrame(socket, connect);

    const auto connected = receiveFrame(socket);

    require(
        connected.type == MessageType::CONNECTED &&
        connected.requestId == 1,
        "Malformed-frame client handshake failed"
    );
}

bool waitForServerClose(Tcp::socket& socket) {
    socket.non_blocking(true);

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);

    while (std::chrono::steady_clock::now() < deadline) {
        char byte = 0;
        boost::system::error_code error;

        const auto count = socket.read_some(
            boost::asio::buffer(&byte, 1),
            error
        );

        if (!error) {
            if (count > 0) {
                return false;
            }
        }
        else if (
            error == boost::asio::error::eof ||
            error == boost::asio::error::connection_reset ||
            error == boost::asio::error::connection_aborted
        ) {
            return true;
        }
        else if (
            error != boost::asio::error::would_block &&
            error != boost::asio::error::try_again
        ) {
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    return false;
}

void verifyHealthyClientAfterFailure(
    boost::asio::io_context& io,
    RunningServer& server
) {
    TcpConnection healthy(io);

    healthy.connect("127.0.0.1", server.port());

    connectPlayer(healthy, "HealthyPlayer", 10);

    const auto room = createRoom(healthy, 11);

    require(
        room != 0,
        "Server did not accept a healthy client after the disconnect"
    );

    healthy.close();
}

// Test 1: Client disconnects before sending CONNECT.
void runDisconnectBeforeConnect() {
    RunningServer server;
    boost::asio::io_context io;
    Tcp::socket earlyClient(io);

    earlyClient.connect(Tcp::endpoint(
        boost::asio::ip::address_v4::loopback(),
        server.port()
    ));

    // The client closes without sending any protocol message.
    boost::system::error_code ignored;
    earlyClient.close(ignored);

    verifyHealthyClientAfterFailure(io, server);

    server.stop();
}

// Test 2: Client disconnects immediately after CONNECTED.
void runDisconnectAfterConnected() {
    RunningServer server;
    boost::asio::io_context io;
    Tcp::socket earlyClient(io);

    earlyClient.connect(Tcp::endpoint(
        boost::asio::ip::address_v4::loopback(),
        server.port()
    ));

    auto connect = request(MessageType::CONNECT, 1);
    connect.payload = {
        {"player_name", "QuickExit"}
    };

    sendFrame(earlyClient, connect);

    const auto connected = receiveFrame(earlyClient);

    require(
        connected.type == MessageType::CONNECTED &&
        connected.requestId == 1,
        "Server did not complete the CONNECT handshake"
    );

    // Close immediately after receiving CONNECTED.
    boost::system::error_code ignored;
    earlyClient.close(ignored);

    verifyHealthyClientAfterFailure(io, server);

    server.stop();
}

// Test 3 and 4: Client disconnects during a frame.
void runPartialDisconnect(bool partialHeader) {
    RunningServer server;
    boost::asio::io_context io;
    Tcp::socket broken(io);

    connectRawClient(broken, server.port());

    if (partialHeader) {
        const std::array<std::uint8_t, 2> bytes{0, 0};

        boost::asio::write(
            broken,
            boost::asio::buffer(bytes)
        );
    }
    else {
        Message create = request(MessageType::CREATE_ROOM, 2);

        const auto frame = bingo::protocol::Frame::encode(
            create.serialize()
        );

        const std::array<std::uint8_t, 4> header{
            frame[0],
            frame[1],
            frame[2],
            frame[3]
        };

        boost::asio::write(
            broken,
            boost::asio::buffer(header)
        );

        const auto partialSize =
            std::max<std::size_t>(1, (frame.size() - 4) / 2);

        boost::asio::write(
            broken,
            boost::asio::buffer(frame.data() + 4, partialSize)
        );
    }

    boost::system::error_code ignored;

    broken.shutdown(
        Tcp::socket::shutdown_both,
        ignored
    );

    broken.close(ignored);

    verifyHealthyClientAfterFailure(io, server);

    server.stop();
}

// Test 5: Invalid JSON sent over TCP.
void runInvalidJsonFrame() {
    RunningServer server;
    boost::asio::io_context io;
    Tcp::socket broken(io);

    connectRawClient(broken, server.port());

    const auto frame = bingo::protocol::Frame::encode(
        "{ this is not valid JSON"
    );

    boost::asio::write(
        broken,
        boost::asio::buffer(frame)
    );

    require(
        waitForServerClose(broken),
        "Server did not close the connection after invalid JSON"
    );

    verifyHealthyClientAfterFailure(io, server);

    server.stop();
}

// Test 6: Zero-length TCP frame.
void runZeroLengthFrame() {
    RunningServer server;
    boost::asio::io_context io;
    Tcp::socket broken(io);

    connectRawClient(broken, server.port());

    const std::array<std::uint8_t, 4> header{
        0x00, 0x00, 0x00, 0x00
    };

    boost::asio::write(
        broken,
        boost::asio::buffer(header)
    );

    require(
        waitForServerClose(broken),
        "Server did not close the connection after a zero-length frame"
    );

    verifyHealthyClientAfterFailure(io, server);

    server.stop();
}

// Test 7: Oversized TCP frame.
void runOversizedFrame() {
    RunningServer server;
    boost::asio::io_context io;
    Tcp::socket broken(io);

    connectRawClient(broken, server.port());

    // 1 MiB + 1 byte, exceeding MAX_FRAME_SIZE.
    const std::array<std::uint8_t, 4> header{
        0x00, 0x10, 0x00, 0x01
    };

    boost::asio::write(
        broken,
        boost::asio::buffer(header)
    );

    require(
        waitForServerClose(broken),
        "Server did not close the connection after an oversized frame"
    );

    verifyHealthyClientAfterFailure(io, server);

    server.stop();
}

} // namespace

int main() try {
    runDisconnectBeforeConnect();
    std::cout << "[PASS] Disconnect before CONNECT\n";

    runDisconnectAfterConnected();
    std::cout << "[PASS] Disconnect after CONNECTED\n";

    runPartialDisconnect(true);
    std::cout << "[PASS] Partial header disconnect\n";

    runPartialDisconnect(false);
    std::cout << "[PASS] Partial payload disconnect\n";

    runInvalidJsonFrame();
    std::cout << "[PASS] Invalid JSON over TCP\n";

    runZeroLengthFrame();
    std::cout << "[PASS] Zero-length frame over TCP\n";

    runOversizedFrame();
    std::cout << "[PASS] Oversized frame over TCP\n";

    std::cout
        << "\nAll connection lifecycle and malformed-frame tests passed\n";

    return 0;
}
catch (const std::exception& error) {
    std::cerr << "\n[FAIL] " << error.what() << '\n';
    return 1;
}
