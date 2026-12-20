
#ifndef BINGO_TCP_CONNECTION_H
#define BINGO_TCP_CONNECTION_H

#include "bingo/protocol/Message.h"

#include <boost/asio.hpp>

#include <cstdint>
#include <mutex>
#include <string>

namespace bingo::network {

    class TcpConnection {
    public:
        using TcpSocket = boost::asio::ip::tcp::socket;

    private:
        TcpSocket socket;
        std::mutex sendCloseMutex;

    public:
        explicit TcpConnection(boost::asio::io_context& ioContext);
        explicit TcpConnection(TcpSocket&& acceptedSocket);

        void connect(const std::string& host, std::uint16_t port);
        void sendMessage(const bingo::protocol::Message& message);
        bingo::protocol::Message receiveMessage();

        bool isOpen() const;
        void close();
    };

}

#endif
