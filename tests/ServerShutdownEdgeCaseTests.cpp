#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using bingo::network::TcpConnection;
using bingo::protocol::Message;
using bingo::protocol::MessageType;

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

Message makeRequest(MessageType type, std::uint64_t requestId) {
    Message message;
    message.type = type;
    message.requestId = requestId;
    return message;
}

    void expectConnectionClosed(
        TcpConnection& connection,
        const std::string& description
    ) {
    bool closed = false;

    try {
        static_cast<void>(
            connection.receiveMessage(std::chrono::seconds(3))
        );
    }
    catch (const boost::system::system_error& exception) {
        if (exception.code() == boost::asio::error::timed_out) {
            throw std::runtime_error(
                description +
                " did not close: receive timed out"
            );
        }

        closed =
            exception.code() == boost::asio::error::eof ||
            exception.code() == boost::asio::error::connection_reset ||
            exception.code() == boost::asio::error::operation_aborted;
    }

    require(
        closed,
        description + " was not closed by server shutdown"
    );
}

void runShutdownDuringHandshakeTest() {
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server(serverIo, 0);

    const auto port = server.getPort();

    std::exception_ptr serverException;
    std::promise<void> finishedPromise;
    auto finished = finishedPromise.get_future();

    std::thread serverThread([&]() {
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

        TcpConnection establishedClient(clientIo);
        TcpConnection incompleteClient(clientIo);

        // Establish a normal authenticated client first.
        establishedClient.connect("127.0.0.1", port);

        auto connectRequest = makeRequest(MessageType::CONNECT, 1);
        connectRequest.payload = {
            {"player_name", "ShutdownPlayer"}
        };

        establishedClient.sendMessage(connectRequest);

        const auto connected = establishedClient.receiveMessage(
            std::chrono::seconds(3)
        );

        require(
            connected.type == MessageType::CONNECTED,
            "Authenticated client did not receive CONNECTED"
        );

        require(
            connected.payload.value("status", std::string{}) == "success",
            "Authenticated client handshake failed"
        );

        // Connect another client but deliberately do not send CONNECT.
        incompleteClient.connect("127.0.0.1", port);

        // The server's accept loop polls at intervals of up to 100 ms.
        // Allow it time to accept this connection before stopping.
        std::this_thread::sleep_for(std::chrono::milliseconds(300));

        // Shutdown must interrupt both the registered client and the
        // accepted client whose handshake has not completed.
        server.stop();
        server.stop();

        require(
            finished.wait_for(std::chrono::seconds(5)) ==
                std::future_status::ready,
            "Server did not finish after shutdown during handshake"
        );

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        expectConnectionClosed(
            establishedClient,
            "Authenticated client"
        );

        expectConnectionClosed(
            incompleteClient,
            "Incomplete-handshake client"
        );

        establishedClient.close();
        incompleteClient.close();

        std::cout
            << "[PASS] Shutdown during incomplete handshake\n";

    }
    catch (...) {
        server.stop();

        if (serverThread.joinable()) {
            serverThread.join();
        }

        throw;
    }
}

void expectConnectionClosedAfterPendingMessages(
    TcpConnection& connection,
    const std::string& description
) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    bool closed = false;

    while (std::chrono::steady_clock::now() < deadline) {
        try {
            static_cast<void>(
                connection.receiveMessage(std::chrono::milliseconds(100)));
        }
        catch (const boost::system::system_error& exception) {
            if (exception.code() == boost::asio::error::timed_out) {
                continue;
            }

            // On Windows the peer may report connection_aborted,
            // connection_reset, or operation_aborted depending on whether
            // shutdown or close is observed first. Any non-timeout socket
            // error here means the stream has stopped delivering messages.
            closed = true;
            break;
        }
    }

    require(closed,
            description + " did not close after pending responses were drained");
}

void runShutdownDuringActiveRequestsTest() {
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server(serverIo, 0);
    const auto port = server.getPort();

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
        TcpConnection client(clientIo);
        client.connect("127.0.0.1", port);

        auto connectRequest = makeRequest(MessageType::CONNECT, 1);
        connectRequest.payload = {{"player_name", "ActiveRequestPlayer"}};
        client.sendMessage(connectRequest);

        const auto connected =
            client.receiveMessage(std::chrono::seconds(3));
        require(connected.type == MessageType::CONNECTED,
                "Active-request client handshake failed");

        client.sendMessage(makeRequest(MessageType::CREATE_ROOM, 2));
        const auto created =
            client.receiveMessage(std::chrono::seconds(3));
        require(created.type == MessageType::ROOM_CREATED,
                "Active-request client could not create a room");

        std::promise<void> firstRequestSentPromise;
        auto firstRequestSent = firstRequestSentPromise.get_future();

        std::thread requester([&] {
            for (std::uint64_t requestId = 3; requestId < 100; ++requestId) {
                try {
                    client.sendMessage(
                        makeRequest(MessageType::PLAYER_READY, requestId));
                    if (requestId == 3) {
                        firstRequestSentPromise.set_value();
                    }
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(2));
                }
                catch (...) {
                    if (requestId == 3) {
                        firstRequestSentPromise.set_value();
                    }
                    break;
                }
            }
        });

        require(firstRequestSent.wait_for(std::chrono::seconds(2)) ==
                    std::future_status::ready,
                "Client did not start sending active requests");

        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        server.stop();
        requester.join();

        require(finished.wait_for(std::chrono::seconds(5)) ==
                    std::future_status::ready,
                "Server did not finish while requests were active");

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        expectConnectionClosedAfterPendingMessages(
            client, "Active-request client");
        client.close();

        std::cout << "[PASS] Shutdown while requests were active\n";
    }
    catch (...) {
        server.stop();

        if (serverThread.joinable()) {
            serverThread.join();
        }

        throw;
    }
}

void runStopBeforeRunTest() {
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server(serverIo, 0);

    // Stopping before run() must close the acceptor safely.
    server.stop();

    // Repeated stop calls must not cause errors.
    server.stop();
    server.stop();

    // run() after shutdown must return without starting the server.
    server.run();

    std::cout << "[PASS] Stop before run and repeated stop\n";
}

} // namespace

int main() {
    try {
        runShutdownDuringHandshakeTest();
        runShutdownDuringActiveRequestsTest();
        runStopBeforeRunTest();

        std::cout << "\nAll server shutdown edge-case tests passed.\n";
        return 0;
    }
    catch (const std::exception& exception) {
        std::cerr
            << "\nServer shutdown edge-case test failed: "
            << exception.what()
            << '\n';

        return 1;
    }
}
