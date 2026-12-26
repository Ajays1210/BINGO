
#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <chrono>
#include <cstdint>
#include <exception>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using bingo::network::TcpConnection;
using bingo::protocol::Message;
using bingo::protocol::MessageType;

struct InvalidRequestCase {
    std::string description;
    Message message;
};

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

Message makeRequest(
    MessageType type,
    std::uint64_t requestId
) {
    Message message;
    message.type = type;
    message.requestId = requestId;
    return message;
}

std::uint64_t connectPlayer(TcpConnection& client) {
    Message request = makeRequest(MessageType::CONNECT, 1);
    request.payload = {
        {"player_name", "ValidationTester"}
    };

    client.sendMessage(request);

    const Message response =
        client.receiveMessage(std::chrono::seconds(2));

    require(
        response.type == MessageType::CONNECTED,
        "Server did not accept the test client"
    );

    require(
        response.requestId == request.requestId,
        "CONNECTED response has the wrong request ID"
    );

    return response.payload.at("player_id").get<std::uint64_t>();
}

std::vector<InvalidRequestCase> makeInvalidRequests() {
    std::vector<InvalidRequestCase> cases;

    // JOIN_ROOM validation cases.

    Message missingRoomId =
        makeRequest(MessageType::JOIN_ROOM, 10);

    cases.push_back({
        "JOIN_ROOM: missing room_id",
        std::move(missingRoomId)
    });

    Message stringRoomId =
        makeRequest(MessageType::JOIN_ROOM, 11);

    stringRoomId.payload = {
        {"room_id", "1001"}
    };

    cases.push_back({
        "JOIN_ROOM: string room_id",
        std::move(stringRoomId)
    });

    Message zeroRoomId =
        makeRequest(MessageType::JOIN_ROOM, 12);

    zeroRoomId.payload = {
        {"room_id", 0}
    };

    cases.push_back({
        "JOIN_ROOM: zero room_id",
        std::move(zeroRoomId)
    });

    Message negativeRoomId =
        makeRequest(MessageType::JOIN_ROOM, 13);

    negativeRoomId.payload = {
        {"room_id", -1}
    };

    cases.push_back({
        "JOIN_ROOM: negative room_id",
        std::move(negativeRoomId)
    });

    Message floatingRoomId =
        makeRequest(MessageType::JOIN_ROOM, 14);

    floatingRoomId.payload = {
        {"room_id", 1001.5}
    };

    cases.push_back({
        "JOIN_ROOM: floating-point room_id",
        std::move(floatingRoomId)
    });

    // MAKE_MOVE validation cases.

    Message missingNumber =
        makeRequest(MessageType::MAKE_MOVE, 20);

    cases.push_back({
        "MAKE_MOVE: missing number",
        std::move(missingNumber)
    });

    Message stringNumber =
        makeRequest(MessageType::MAKE_MOVE, 21);

    stringNumber.payload = {
        {"number", "5"}
    };

    cases.push_back({
        "MAKE_MOVE: string number",
        std::move(stringNumber)
    });

    Message floatingNumber =
        makeRequest(MessageType::MAKE_MOVE, 22);

    floatingNumber.payload = {
        {"number", 5.5}
    };

    cases.push_back({
        "MAKE_MOVE: floating-point number",
        std::move(floatingNumber)
    });

    Message nullNumber =
        makeRequest(MessageType::MAKE_MOVE, 23);

    nullNumber.payload = {
        {"number", nullptr}
    };

    cases.push_back({
        "MAKE_MOVE: null number",
        std::move(nullNumber)
    });

    Message oversizedNumber =
        makeRequest(MessageType::MAKE_MOVE, 24);

    oversizedNumber.payload = {
        {
            "number",
            std::numeric_limits<std::uint64_t>::max()
        }
    };

    cases.push_back({
        "MAKE_MOVE: number exceeds integer range",
        std::move(oversizedNumber)
    });

    return cases;
}

void verifyInvalidRequest(
    TcpConnection& client,
    const InvalidRequestCase& testCase
) {
    client.sendMessage(testCase.message);

    const Message response =
        client.receiveMessage(std::chrono::seconds(2));

    require(
        response.type == MessageType::ERROR_MESSAGE,
        testCase.description +
            ": server did not return an ERROR response"
    );

    require(
        response.requestId == testCase.message.requestId,
        testCase.description +
            ": ERROR response has the wrong request ID"
    );

    std::cout << "  PASS: " << testCase.description << '\n';
}

void runRequestValidationTests() {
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
        TcpConnection client(clientIo);

        client.connect("127.0.0.1", port);

        const std::uint64_t playerId = connectPlayer(client);

        require(
            playerId != 0,
            "Server assigned an invalid player ID"
        );

        const auto testCases = makeInvalidRequests();

        std::cout << "Running malformed client request tests:\n";

        for (const auto& testCase : testCases) {
            verifyInvalidRequest(client, testCase);
        }

        // Verify that invalid requests did not disconnect the client
        // or prevent it from making a valid request.
        Message createRoom =
            makeRequest(MessageType::CREATE_ROOM, 30);

        client.sendMessage(createRoom);

        const Message roomResponse =
            client.receiveMessage(std::chrono::seconds(2));

        require(
            roomResponse.type == MessageType::ROOM_CREATED,
            "Client could not create a room after invalid requests"
        );

        require(
            roomResponse.requestId == createRoom.requestId,
            "ROOM_CREATED response has the wrong request ID"
        );

        std::cout
            << "  PASS: Client remained connected after invalid requests\n"
            << "  PASS: Valid CREATE_ROOM request succeeded afterwards\n";

        client.close();

        server.stop();

        require(
            serverFinished.wait_for(std::chrono::seconds(5)) ==
                std::future_status::ready,
            "Server did not shut down after request validation tests"
        );

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        std::cout
            << "All client request validation tests passed.\n";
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
        runRequestValidationTests();
        return 0;
    }
    catch (const std::exception& exception) {
        std::cerr
            << "Request validation tests failed: "
            << exception.what()
            << '\n';

        return 1;
    }
}
