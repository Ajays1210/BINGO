#pragma once

#include "../TestReceive.h"
#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>

namespace multiplayer_test {
using bingo::network::TcpConnection;
using bingo::protocol::Message;
using bingo::protocol::MessageType;

inline void require(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}

inline Message request(MessageType type, std::uint64_t id) {
    Message m; m.type = type; m.requestId = id; return m;
}

inline Message receive(TcpConnection& c, MessageType type,
                       const std::string& what) {
    const auto timeout = std::chrono::seconds(3);
    auto m = type == MessageType::PLAYER_JOINED
        ? c.receiveMessage(timeout)
        : receiveSkippingJoin(c, timeout);
    require(m.type == type, what + ": unexpected message type");
    return m;
}

inline Message receiveRequest(TcpConnection& c, MessageType type,
                              std::uint64_t id, const std::string& what) {
    auto m = receive(c, type, what);
    require(m.requestId == id, what + ": incorrect request ID");
    return m;
}

inline std::uint64_t connectPlayer(TcpConnection& c, const std::string& name,
                                   std::uint64_t id) {
    auto m = request(MessageType::CONNECT, id);
    m.payload = {{"player_name", name}};
    c.sendMessage(m);
    const auto response = receiveRequest(c, MessageType::CONNECTED, id, "CONNECT");
    require(response.payload.value("status", std::string{}) == "success",
            "CONNECT rejected");
    return response.payload.at("player_id").get<std::uint64_t>();
}

class RunningServer {
public:
    boost::asio::io_context io;
    bingo::server::TcpServer server{io, 0};
    std::exception_ptr error;
    std::thread worker{[this] { try { server.run(); } catch (...) { error = std::current_exception(); } }};
    ~RunningServer() { stop(); }
    std::uint16_t port() const { return server.getPort(); }
    void stop() {
        if (worker.joinable()) { server.stop(); worker.join(); }
        if (error) std::rethrow_exception(error);
    }
};

inline std::uint64_t createRoom(TcpConnection& c, std::uint64_t id) {
    c.sendMessage(request(MessageType::CREATE_ROOM, id));
    return receiveRequest(c, MessageType::ROOM_CREATED, id, "CREATE_ROOM")
        .payload.at("room_id").get<std::uint64_t>();
}

inline void joinRoom(TcpConnection& c, std::uint64_t room, std::uint64_t id) {
    auto m = request(MessageType::JOIN_ROOM, id); m.payload = {{"room_id", room}};
    c.sendMessage(m);
    static_cast<void>(receiveRequest(c, MessageType::ROOM_JOINED, id, "JOIN_ROOM"));
}
}
