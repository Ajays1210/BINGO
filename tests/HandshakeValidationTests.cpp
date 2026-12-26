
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
#include <utility>
#include <vector>

namespace {

using bingo::network::TcpConnection;
using bingo::protocol::Message;
using bingo::protocol::MessageType;

struct InvalidHandshakeCase {
    std::string description;
    Message message;
};

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

Message makeMessage(
    MessageType type,
    std::uint64_t requestId
) {
    Message message;
    message.type = type;
    message.requestId = requestId;
    return message;
}

std::vector<InvalidHandshakeCase> makeInvalidCases() {
    std::vector<InvalidHandshakeCase> cases;

    // Case 1: The first message must be CONNECT.
    cases.push_back({
        "Wrong initial message type",
        makeMessage(MessageType::CREATE_ROOM, 1)
    });

    // Case 2: CONNECT must contain player_name.
    cases.push_back({
        "Missing player_name",
        makeMessage(MessageType::CONNECT, 2)
    });

    // Case 3: The player name cannot be empty.
    Message emptyName = makeMessage(MessageType::CONNECT, 3);
    emptyName.payload = {
        {"player_name", ""}
    };

    cases.push_back({
        "Empty player name",
        std::move(emptyName)
    });

    // Case 4: The player name must be a string.
    Message nonStringName = makeMessage(MessageType::CONNECT, 4);
    nonStringName.payload = {
        {"player_name", 12345}
    };

    cases.push_back({
        "Non-string player name",
        std::move(nonStringName)
    });

    // Case 5: The player name cannot exceed the maximum length.
    Message oversizedName = makeMessage(MessageType::CONNECT, 5);
    oversizedName.payload = {
        {
            "player_name",
            std::string(
                Message::MAX_PLAYER_NAME_LENGTH + 1,
                'A'
            )
        }
    };

    cases.push_back({
        "Player name exceeds maximum length",
        std::move(oversizedName)
    });

    Message controlName = makeMessage(MessageType::CONNECT, 7);
    controlName.payload = {
        {"player_name", "\x1b[2Jevil"}
    };

    cases.push_back({
        "Player name with control characters",
        std::move(controlName)
    });

    // Case 6: CONNECT must use a non-zero request ID.
    Message zeroRequestId = makeMessage(MessageType::CONNECT, 0);

    zeroRequestId.payload = {
        {"player_name", "ZeroIdTester"}
    };

    cases.push_back({
        "CONNECT with zero request ID",
        std::move(zeroRequestId)
    });

    return cases;
}

void verifyRejectedHandshake(
    TcpConnection& client,
    const InvalidHandshakeCase& testCase
) {
    client.sendMessage(testCase.message);

    bool connectionClosed = false;
    bool receiveTimedOut = false;
    bool receivedResponse = false;

    try {
        // The server should reject the invalid handshake immediately.
        // A response of any type means the invalid handshake was accepted
        // or incorrectly handled.
        static_cast<void>(
            client.receiveMessage(std::chrono::seconds(2))
        );

        receivedResponse = true;
    }
    catch (const boost::system::system_error& exception) {
        if (exception.code() == boost::asio::error::timed_out) {
            receiveTimedOut = true;
        }
        else {
            connectionClosed = true;
        }
    }
    catch (const std::exception&) {
        // EOF, connection reset, or another socket closure error.
        connectionClosed = true;
    }

    require(
        !receivedResponse,
        testCase.description +
            ": server sent a response instead of rejecting the client"
    );

    require(
        !receiveTimedOut,
        testCase.description +
            ": server did not close the connection within two seconds"
    );

    require(
        connectionClosed,
        testCase.description +
            ": connection was not closed"
    );

    client.close();

    std::cout
        << "  PASS: "
        << testCase.description
        << '\n';
}

void runHandshakeValidationTests() {
    boost::asio::io_context serverIo;

    bingo::server::TcpServer server(serverIo, 0);
    const std::uint16_t port = server.getPort();

    require(port != 0, "Server did not receive a valid port");

    std::exception_ptr serverException;
    std::promise<void> serverFinishedPromise;
    auto serverFinished = serverFinishedPromise.get_future();

    std::thread serverThread([
        &server,
        &serverException,
        &serverFinishedPromise
    ]() {
        try {
            server.run();
        }
        catch (...) {
            serverException = std::current_exception();
        }

        serverFinishedPromise.set_value();
    });

    try {
        boost::asio::io_context clientIo;

        const auto testCases = makeInvalidCases();

        std::cout << "Running invalid initial handshake tests:\n";

        for (const auto& testCase : testCases) {
            TcpConnection client(clientIo);

            client.connect("127.0.0.1", port);

            verifyRejectedHandshake(client, testCase);
        }

        server.stop();

        require(
            serverFinished.wait_for(std::chrono::seconds(5)) ==
                std::future_status::ready,
            "Server did not shut down after handshake validation tests"
        );

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        std::cout
            << "All invalid initial handshake tests passed.\n";
    }
    catch (...) {
        server.stop();

        if (serverThread.joinable()) {
            serverThread.join();
        }

        throw;
    }
}

} // namespace

int main() {
    try {
        runHandshakeValidationTests();
        return 0;
    }
    catch (const std::exception& exception) {
        std::cerr
            << "Handshake validation tests failed: "
            << exception.what()
            << '\n';

        return 1;
    }
}
