#include "TestReceive.h"
#include "bingo/network/Discovery.h"
#include "TestTcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <chrono>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using TcpConnection = ::TestTcpConnection;
using bingo::protocol::Message;
using bingo::protocol::MessageType;

namespace {

void require(bool condition, const char* what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

Message request(TcpConnection& client, MessageType type,
                nlohmann::json payload = nlohmann::json::object()) {
    static std::uint64_t nextId = 1;
    Message message;
    message.type = type;
    message.requestId = nextId++;
    message.payload = std::move(payload);
    client.sendMessage(message);
    return receiveSkippingJoin(client, std::chrono::seconds(5));
}

void testLeaveRoom(boost::asio::io_context& io, std::uint16_t port) {
    TcpConnection first(io);
    TcpConnection second(io);
    first.connect("127.0.0.1", port);
    second.connect("127.0.0.1", port);
    request(first, MessageType::CONNECT, {{"player_name", "first"}});
    request(second, MessageType::CONNECT, {{"player_name", "second"}});

    require(request(first, MessageType::LEAVE_ROOM).type ==
                MessageType::ERROR_MESSAGE,
            "leaving without a room must fail");

    const auto created = request(first, MessageType::CREATE_ROOM);
    request(second, MessageType::JOIN_ROOM,
            {{"room_id", created.payload.at("room_id")}});

    require(request(first, MessageType::LEAVE_ROOM).type ==
                MessageType::ROOM_LEFT,
            "leaver must get ROOM_LEFT");

    const auto notice = receiveSkippingJoin(second, std::chrono::seconds(5));
    require(notice.type == MessageType::PLAYER_DISCONNECTED &&
                notice.payload.at("message") == "first left the room",
            "opponent must be told");

    require(request(first, MessageType::CREATE_ROOM).type ==
                MessageType::ROOM_CREATED,
            "leaver must be able to create again");
    require(request(second, MessageType::CREATE_ROOM).type ==
                MessageType::ROOM_CREATED,
            "opponent must be able to create again");
}

void testTimers() {
    // Each TcpServer owns its event-loop lifetime in this integration test.
    // Sharing the main test server's io_context would make this server's
    // run() wait for the main server's outstanding accept/timer operations
    // even after this server has been stopped.
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server(serverIo, 0);
    server.setTimeouts(std::chrono::milliseconds(300),
                       std::chrono::milliseconds(1500));
    std::thread serverThread([&server] { server.run(); });

    try {
        TcpConnection first(serverIo);
        TcpConnection second(serverIo);
        first.connect("127.0.0.1", server.getPort());
        second.connect("127.0.0.1", server.getPort());
        request(first, MessageType::CONNECT, {{"player_name", "first"}});
        request(second, MessageType::CONNECT, {{"player_name", "second"}});
        const auto created = request(first, MessageType::CREATE_ROOM);
        request(second, MessageType::JOIN_ROOM,
                {{"room_id", created.payload.at("room_id")}});
        request(first, MessageType::PLAYER_READY);
        request(second, MessageType::PLAYER_READY);

        Message message;
        do {
            message = receiveSkippingJoin(first, std::chrono::seconds(5));
        } while (message.type != MessageType::TURN_SKIPPED);

        require(message.payload.at("next_player_id") !=
                    message.payload.at("skipped_player_id"),
                "the turn must pass to the other player");

        bool closed = false;
        const auto start = std::chrono::steady_clock::now();

        try {
            while (std::chrono::steady_clock::now() - start <
                   std::chrono::seconds(10)) {
                receiveSkippingJoin(first, std::chrono::seconds(5));
            }
        }
        catch (const boost::system::system_error& error) {
            closed = error.code() != boost::asio::error::timed_out;
        }

        require(closed, "an idle client must be disconnected");
    }
    catch (...) {
        server.stop();
        serverThread.join();
        throw;
    }

    server.stop();
    serverThread.join();
}

    void testWaitingHostStays() {
    // Keep this server's run() isolated so stop() can drain its own handlers
    // and the test thread can join without waiting for another server.
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server(serverIo, 0);
    server.setTimeouts(std::chrono::seconds(60),
                       std::chrono::milliseconds(500));
    std::thread serverThread([&server] { server.run(); });

    try {
        TcpConnection host(serverIo);
        host.connect("127.0.0.1", server.getPort());
        request(host, MessageType::CONNECT, {{"player_name", "host"}});
        request(host, MessageType::CREATE_ROOM);

        std::this_thread::sleep_for(std::chrono::milliseconds(1500));

        require(request(host, MessageType::LEAVE_ROOM).type ==
                    MessageType::ROOM_LEFT,
                "a host waiting in a room must stay connected");
    }
    catch (...) {
        server.stop();
        serverThread.join();
        throw;
    }

    server.stop();
    serverThread.join();
}

void testDiscovery() {
    boost::asio::io_context io;
    bingo::network::DiscoveryResponder responder(io, 4321, 0);
    std::thread thread([&io] { io.run(); });

    const auto found = bingo::network::discoverServer(
        std::chrono::seconds(2), "127.0.0.1", responder.port());

    io.stop();
    thread.join();
    require(found && found->port == 4321 && found->host == "127.0.0.1",
            "discovery must return the server's address and port");
}

// A stray datagram must not end the search before the real reply arrives.
void testDiscoveryIgnoresStrayReplies() {
    using boost::asio::ip::udp;
    boost::asio::io_context io;
    udp::socket fake(io, udp::endpoint(udp::v4(), 0));
    std::thread thread([&fake] {
        char request[32]{};
        udp::endpoint client;
        fake.receive_from(boost::asio::buffer(request), client);
        for (const std::string& reply :
             {std::string("noise"), std::string("BINGO_SERVER 0"),
              std::string("BINGO_SERVER 4321")}) {
            fake.send_to(boost::asio::buffer(reply), client);
        }
    });

    const auto found = bingo::network::discoverServer(
        std::chrono::seconds(2), "127.0.0.1", fake.local_endpoint().port());

    thread.join();
    require(found && found->port == 4321,
            "discovery must keep listening after an invalid reply");
}

void testSendTimeout(boost::asio::io_context&) {
    using boost::asio::ip::tcp;

    boost::asio::io_context clientIo;
    auto work = boost::asio::make_work_guard(clientIo);
    tcp::acceptor acceptor(clientIo, tcp::endpoint(tcp::v4(), 0));
    auto sender = std::make_shared<bingo::network::TcpConnection>(clientIo);

    std::promise<boost::system::error_code> connectPromise;
    auto connectFuture = connectPromise.get_future();
    sender->asyncConnect(
        "127.0.0.1",
        acceptor.local_endpoint().port(),
        [&connectPromise](const boost::system::error_code& error) {
            connectPromise.set_value(error);
        }
    );

    std::thread clientThread([&clientIo] { clientIo.run(); });

    try {
        const tcp::socket silentPeer = acceptor.accept();

        require(
            connectFuture.wait_for(std::chrono::seconds(3)) ==
                std::future_status::ready &&
                !connectFuture.get(),
            "async client failed to connect to the silent peer"
        );

        Message message;
        message.payload = {{"data", std::string(8000, 'x')}};

        std::promise<boost::system::error_code> sendPromise;
        auto sendFuture = sendPromise.get_future();
        auto sendNext = std::make_shared<std::function<void()>>();

        *sendNext = [sender, message, sendNext, &sendPromise]() {
            sender->asyncSendMessage(
                message,
                [sendNext, &sendPromise](
                    const boost::system::error_code& error
                ) {
                    if (error) {
                        sendPromise.set_value(error);
                        *sendNext = {};
                        return;
                    }

                    (*sendNext)();
                }
            );
        };

        (*sendNext)();

        require(
            sendFuture.wait_for(std::chrono::seconds(10)) ==
                std::future_status::ready,
            "a peer that never reads did not time out the asynchronous send"
        );

        require(
            sendFuture.get() == boost::asio::error::timed_out,
            "a peer that never reads must report timed_out"
        );

        std::promise<boost::system::error_code> closePromise;
        auto closeFuture = closePromise.get_future();
        sender->asyncClose(
            [&closePromise](const boost::system::error_code& error) {
                closePromise.set_value(error);
            }
        );
        require(
            closeFuture.wait_for(std::chrono::seconds(3)) ==
                std::future_status::ready &&
                !closeFuture.get(),
            "timed-out asynchronous connection did not close"
        );

        work.reset();
        clientThread.join();
    }
    catch (...) {
        work.reset();
        clientIo.stop();
        if (clientThread.joinable()) {
            clientThread.join();
        }
        throw;
    }
}



}

int main() {
    boost::asio::io_context io;
    bingo::server::TcpServer server(io, 0);
    std::thread serverThread([&server] { server.run(); });
    int result = 0;

    try {
        testLeaveRoom(io, server.getPort());
        testTimers();
        testWaitingHostStays();
        testDiscovery();
        testDiscoveryIgnoresStrayReplies();
        testSendTimeout(io);
        std::cout << "Room exit and send timeout tests passed.\n";
    }
    catch (const std::exception& exception) {
        std::cerr << "FAILED: " << exception.what() << '\n';
        result = 1;
    }

    server.stop();
    serverThread.join();
    return result;
}
