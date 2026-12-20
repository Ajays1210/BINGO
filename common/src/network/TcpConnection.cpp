
#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Frame.h"

#include <array>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>

namespace bingo::network {

TcpConnection::TcpConnection(boost::asio::io_context& ioContext)
    : socket(ioContext) {
}

TcpConnection::TcpConnection(TcpSocket&& acceptedSocket)
    : socket(std::move(acceptedSocket)) {
}

void TcpConnection::connect(const std::string& host, std::uint16_t port) {
    boost::asio::ip::tcp::resolver resolver(socket.get_executor());
    const auto endpoints = resolver.resolve(host, std::to_string(port));

    boost::asio::connect(socket, endpoints);
}

void TcpConnection::sendMessage(const bingo::protocol::Message& message) {
    std::lock_guard<std::mutex> lock(sendCloseMutex);

    const std::string serializedMessage = message.serialize();
    const auto frame = bingo::protocol::Frame::encode(serializedMessage);

    boost::asio::write(socket, boost::asio::buffer(frame));
}

bingo::protocol::Message TcpConnection::receiveMessage() {
    std::array<std::uint8_t, 4> header{};

    boost::asio::read(socket, boost::asio::buffer(header));

    const std::uint32_t length =
        (static_cast<std::uint32_t>(header[0]) << 24) |
        (static_cast<std::uint32_t>(header[1]) << 16) |
        (static_cast<std::uint32_t>(header[2]) << 8) |
        static_cast<std::uint32_t>(header[3]);

    if (length == 0) {
        throw std::runtime_error("Received an empty frame");
    }

    if (length > bingo::protocol::Frame::MAX_FRAME_SIZE) {
        throw std::length_error("Received an oversized frame");
    }

    std::string serializedMessage(length, '\0');

    boost::asio::read(
        socket,
        boost::asio::buffer(serializedMessage)
    );

    std::string error;

    auto message = bingo::protocol::Message::deserialize(
        serializedMessage,
        error
    );

    if (!message.has_value()) {
        throw std::runtime_error("Invalid protocol message: " + error);
    }

    return *message;
}

bool TcpConnection::isOpen() const {
    return socket.is_open();
}

void TcpConnection::close() {
    std::lock_guard<std::mutex> lock(sendCloseMutex);

    if (socket.is_open()) {
        boost::system::error_code error;

        socket.shutdown(
            boost::asio::ip::tcp::socket::shutdown_both,
            error
        );

        socket.close(error);
    }
}

}
