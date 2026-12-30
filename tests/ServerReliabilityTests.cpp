#include "TestTcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <sstream>
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace {

using TestConnection = ::TestTcpConnection;
using bingo::protocol::Message;
using bingo::protocol::MessageType;
using namespace std::chrono_literals;

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

Message makeConnectRequest(const std::string& name) {
    Message request;
    request.type = MessageType::CONNECT;
    request.requestId = 1;
    request.payload = {{"player_name", name}};
    return request;
}

void expectClosed(TestConnection& client,
                  std::chrono::milliseconds timeout,
                  const std::string& description) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    while (std::chrono::steady_clock::now() < deadline) {
        try {
            static_cast<void>(client.receiveMessage(100ms));
        }
        catch (const boost::system::system_error& error) {
            if (error.code() == boost::asio::error::timed_out) {
                continue;
            }

            return;
        }
    }

    throw std::runtime_error(description + " was not closed before timeout");
}

void stopServer(bingo::server::TcpServer& server,
                std::future<void>& finished,
                std::thread& serverThread,
                const std::exception_ptr& serverException) {
    server.stop();
    require(finished.wait_for(5s) == std::future_status::ready,
            "Server did not stop promptly");
    if (serverThread.joinable()) {
        serverThread.join();
    }
    if (serverException) {
        std::rethrow_exception(serverException);
    }
}

void runTimeoutConfigurationValidationTest() {
    boost::asio::io_context io;
    bingo::server::TcpServer server(io, 0);

    bool rejectedZero = false;
    try {
        server.setTimeouts(1s, 0ms, 1s);
    }
    catch (const std::invalid_argument&) {
        rejectedZero = true;
    }

    bool rejectedNegative = false;
    try {
        server.setTimeouts(-1s, 1s, 1s);
    }
    catch (const std::invalid_argument&) {
        rejectedNegative = true;
    }

    require(rejectedZero && rejectedNegative,
            "Server accepted a non-positive timeout configuration");

    server.setTimeouts(1s, 1s, 1s);
}

void runIdleClientTimeoutTest() {
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server(serverIo, 0);
    server.setTimeouts(60s, 300ms, 60s);

    std::exception_ptr serverException;
    std::promise<void> finishedPromise;
    auto finished = finishedPromise.get_future();

    std::thread serverThread([&] {
        try {
            server.run();
        }
        catch (...) {
            serverException = std::current_exception();
        }
        finishedPromise.set_value();
    });

    try {
        boost::asio::io_context clientIo;
        TestConnection client(clientIo);
        client.connect("127.0.0.1", server.getPort());
        client.sendMessage(makeConnectRequest("IdleTimeoutPlayer"));

        const Message connected = client.receiveMessage(3s);
        require(connected.type == MessageType::CONNECTED,
                "Idle-timeout test client did not complete its handshake");

        expectClosed(client, 3s, "Idle authenticated client");
        stopServer(server, finished, serverThread, serverException);
    }
    catch (...) {
        server.stop();
        if (serverThread.joinable()) {
            serverThread.join();
        }
        throw;
    }
}

void runRepeatedConnectionLifecycleTest() {
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server(serverIo, 0);
    server.setTimeouts(10s, 30s, 30s);

    std::exception_ptr serverException;
    std::promise<void> finishedPromise;
    auto finished = finishedPromise.get_future();

    std::thread serverThread([&] {
        try {
            server.run();
        }
        catch (...) {
            serverException = std::current_exception();
        }
        finishedPromise.set_value();
    });

    try {
        for (int index = 0; index < 12; ++index) {
            boost::asio::io_context clientIo;
            TestConnection client(clientIo);
            client.connect("127.0.0.1", server.getPort());
            client.sendMessage(
                makeConnectRequest("ReconnectCycle" + std::to_string(index))
            );

            const Message connected = client.receiveMessage(3s);
            require(connected.type == MessageType::CONNECTED,
                    "Reconnect cycle did not complete its handshake");

            client.close();
            std::this_thread::sleep_for(50ms);
        }

        stopServer(server, finished, serverThread, serverException);
    }
    catch (...) {
        server.stop();
        if (serverThread.joinable()) {
            serverThread.join();
        }
        throw;
    }
}

void runConnectionCapacityTest() {
    boost::asio::io_context serverIo;
    bingo::server::ServerConfig config;
    config.tcpPort = 0;
    config.maxConnections = 3;
    bingo::server::TcpServer server(serverIo, config);
    server.setTimeouts(10s, 30s, 30s);

    std::exception_ptr serverException;
    std::promise<void> finishedPromise;
    auto finished = finishedPromise.get_future();

    std::thread serverThread([&] {
        try {
            server.run();
        }
        catch (...) {
            serverException = std::current_exception();
        }
        finishedPromise.set_value();
    });

    std::vector<std::unique_ptr<TestConnection>> clients;
    try {
        clients.reserve(config.maxConnections);

        for (std::size_t index = 0;
             index < config.maxConnections;
             ++index) {
            auto client = std::make_unique<TestConnection>(serverIo);
            client->connect("127.0.0.1", server.getPort());
            clients.push_back(std::move(client));
        }

        std::this_thread::sleep_for(500ms);

        TestConnection overflow(serverIo);
        overflow.connect("127.0.0.1", server.getPort());
        expectClosed(overflow, 3s, "Connection above configured capacity");

        clients.front()->close();
        std::this_thread::sleep_for(250ms);

        TestConnection replacement(serverIo);
        replacement.connect("127.0.0.1", server.getPort());
        replacement.sendMessage(makeConnectRequest("ReplacementPlayer"));

        const Message connected = replacement.receiveMessage(3s);
        require(connected.type == MessageType::CONNECTED,
                "Server did not accept a replacement after a slot was freed");

        replacement.close();
        overflow.close();
        for (auto& client : clients) {
            client->close();
        }

        stopServer(server, finished, serverThread, serverException);
    }
    catch (...) {
        server.stop();
        if (serverThread.joinable()) {
            serverThread.join();
        }
        throw;
    }
}

void runReconnectGraceExpiryTest() {
    boost::asio::io_context serverIo;
    bingo::server::ServerConfig config;
    config.tcpPort = 0;
    config.reconnectGracePeriod = 200ms;
    config.maintenanceInterval = 20ms;
    bingo::server::TcpServer server(serverIo, config);

    std::exception_ptr serverException;
    std::promise<void> finishedPromise;
    auto finished = finishedPromise.get_future();
    std::thread serverThread([&] {
        try { server.run(); }
        catch (...) { serverException = std::current_exception(); }
        finishedPromise.set_value();
    });

    try {
        boost::asio::io_context clientIo;
        TestConnection playerOne(clientIo);
        TestConnection playerTwo(clientIo);
        playerOne.connect("127.0.0.1", server.getPort());
        playerTwo.connect("127.0.0.1", server.getPort());
        playerOne.sendMessage(makeConnectRequest("ExpiryPlayerOne"));
        playerTwo.sendMessage(makeConnectRequest("ExpiryPlayerTwo"));
        require(playerOne.receiveMessage(3s).type == MessageType::CONNECTED,
                "First expiry-test player failed to connect");
        require(playerTwo.receiveMessage(3s).type == MessageType::CONNECTED,
                "Second expiry-test player failed to connect");

        Message create;
        create.type = MessageType::CREATE_ROOM;
        create.requestId = 10;
        playerOne.sendMessage(create);
        const Message created = playerOne.receiveMessage(3s);
        require(created.type == MessageType::ROOM_CREATED,
                "Expiry-test room creation failed");
        const auto roomId = created.payload.at("room_id").get<std::uint64_t>();

        Message join;
        join.type = MessageType::JOIN_ROOM;
        join.requestId = 20;
        join.payload = {{"room_id", roomId}};
        playerTwo.sendMessage(join);
        require(playerTwo.receiveMessage(3s).type == MessageType::ROOM_JOINED,
                "Expiry-test room joining failed");
        require(playerTwo.receiveMessage(3s).type == MessageType::PLAYER_JOINED,
                "Joining player did not receive its room notification");

        playerOne.close();
        require(
            playerTwo.receiveMessage(3s).type == MessageType::PLAYER_CONNECTION_LOST,
            "Opponent was not notified of the temporary disconnect"
        );
        const Message expired = playerTwo.receiveMessage(3s);
        require(
            expired.type == MessageType::PLAYER_DISCONNECTED,
            "Expired session did not close the abandoned room"
        );

        Message createAgain;
        createAgain.type = MessageType::CREATE_ROOM;
        createAgain.requestId = 30;
        playerTwo.sendMessage(createAgain);
        require(
            playerTwo.receiveMessage(3s).type == MessageType::ROOM_CREATED,
            "Remaining player could not create a room after session expiry"
        );

        stopServer(server, finished, serverThread, serverException);
        playerTwo.close();
    }
    catch (...) {
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        throw;
    }
}
#ifdef __linux__
// Running out of file descriptors must not turn the accept loop into a busy
// loop, and accepting must recover once descriptors are free again.
void runAcceptBackoffTest() {
    std::ostringstream errors;
    auto* const original = std::cerr.rdbuf(errors.rdbuf());
    rlimit limit{};
    require(getrlimit(RLIMIT_NOFILE, &limit) == 0, "getrlimit failed");
    bool served = false;
    {
        boost::asio::io_context serverIo;
        bingo::server::TcpServer server(serverIo, 0);
        std::thread worker([&] { server.run(); });

        boost::asio::io_context clientIo;
        boost::asio::ip::tcp::socket pending(clientIo);
        pending.open(boost::asio::ip::tcp::v4());
        std::this_thread::sleep_for(50ms);

        const int lowestFree = dup(0);
        close(lowestFree);
        rlimit exhausted = limit;
        exhausted.rlim_cur = static_cast<rlim_t>(lowestFree);
        setrlimit(RLIMIT_NOFILE, &exhausted);
        boost::system::error_code ignored;
        pending.connect(
            {boost::asio::ip::address_v4::loopback(), server.getPort()},
            ignored);
        std::this_thread::sleep_for(500ms);
        setrlimit(RLIMIT_NOFILE, &limit);

        try {
            TestConnection client(clientIo);
            client.connect("127.0.0.1", server.getPort());
            Message hello;
            hello.type = MessageType::CONNECT;
            hello.requestId = 1;
            hello.payload = {{"player_name", "after"}};
            client.sendMessage(hello);
            served = client.receiveMessage(3s).type == MessageType::CONNECTED;
        }
        catch (const std::exception&) {
        }
        server.stop();
        worker.join();
    }
    std::cerr.rdbuf(original);

    std::size_t count = 0;
    const std::string log = errors.str();
    for (auto at = log.find("Accept error"); at != std::string::npos;
         at = log.find("Accept error", at + 1)) {
        ++count;
    }
    require(count >= 1, "Descriptor exhaustion was not reproduced");
    require(count <= 3, "Accept loop spun: " + std::to_string(count) +
                            " errors logged");
    require(served, "Server did not resume accepting");
}
#endif

} // namespace

int main() {
    try {
        runTimeoutConfigurationValidationTest();
        std::cout << "[PASS] Positive server timeout configuration\n";

        runIdleClientTimeoutTest();
        std::cout << "[PASS] Idle authenticated client cleanup\n";

        runRepeatedConnectionLifecycleTest();
        std::cout << "[PASS] Repeated connect/disconnect cycles\n";

        runConnectionCapacityTest();
        std::cout << "[PASS] Connection capacity and slot recovery\n";

        runReconnectGraceExpiryTest();
        std::cout << "[PASS] Reconnect grace expiry and abandoned room cleanup\n";

#ifdef __linux__
        runAcceptBackoffTest();
        std::cout << "[PASS] Accept backoff on descriptor exhaustion\n";
#endif

        std::cout << "\nAll server reliability tests passed.\n";
        return 0;
    }
    catch (const std::exception& exception) {
        std::cerr << "Server reliability test failed: "
                  << exception.what() << '\n';
        return 1;
    }
}
