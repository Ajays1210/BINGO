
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

Message makeRequest(MessageType type, std::uint64_t requestId) {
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

    require(response.type == MessageType::CONNECTED,
            "Server did not accept the test client");

    require(response.requestId == request.requestId,
            "CONNECTED response has the wrong request ID");

    return response.payload.at("player_id").get<std::uint64_t>();
}

std::vector<InvalidRequestCase> makeInvalidRequests() {
    std::vector<InvalidRequestCase> cases;

    // JOIN_ROOM validation cases.

    cases.push_back({
        "JOIN_ROOM: missing room_id",
        makeRequest(MessageType::JOIN_ROOM, 10)
    });

    Message stringRoomId = makeRequest(MessageType::JOIN_ROOM, 11);
    stringRoomId.payload = {{"room_id", "1001"}};

    cases.push_back({
        "JOIN_ROOM: string room_id",
        std::move(stringRoomId)
    });

    Message zeroRoomId = makeRequest(MessageType::JOIN_ROOM, 12);
    zeroRoomId.payload = {{"room_id", 0}};

    cases.push_back({
        "JOIN_ROOM: zero room_id",
        std::move(zeroRoomId)
    });

    Message negativeRoomId = makeRequest(MessageType::JOIN_ROOM, 13);
    negativeRoomId.payload = {{"room_id", -1}};

    cases.push_back({
        "JOIN_ROOM: negative room_id",
        std::move(negativeRoomId)
    });

    Message floatingRoomId = makeRequest(MessageType::JOIN_ROOM, 14);
    floatingRoomId.payload = {{"room_id", 1001.5}};

    cases.push_back({
        "JOIN_ROOM: floating-point room_id",
        std::move(floatingRoomId)
    });

    // MAKE_MOVE payload validation cases.

    cases.push_back({
        "MAKE_MOVE: missing number",
        makeRequest(MessageType::MAKE_MOVE, 20)
    });

    Message stringNumber = makeRequest(MessageType::MAKE_MOVE, 21);
    stringNumber.payload = {{"number", "5"}};

    cases.push_back({
        "MAKE_MOVE: string number",
        std::move(stringNumber)
    });

    Message floatingNumber = makeRequest(MessageType::MAKE_MOVE, 22);
    floatingNumber.payload = {{"number", 5.5}};

    cases.push_back({
        "MAKE_MOVE: floating-point number",
        std::move(floatingNumber)
    });

    Message nullNumber = makeRequest(MessageType::MAKE_MOVE, 23);
    nullNumber.payload = {{"number", nullptr}};

    cases.push_back({
        "MAKE_MOVE: null number",
        std::move(nullNumber)
    });

    Message oversizedNumber = makeRequest(MessageType::MAKE_MOVE, 24);
    oversizedNumber.payload = {
        {"number", std::numeric_limits<std::uint64_t>::max()}
    };

    cases.push_back({
        "MAKE_MOVE: number exceeds integer range",
        std::move(oversizedNumber)
    });

    // Server-to-client messages must not be accepted as client requests.

    const std::vector<std::pair<std::string, MessageType>> serverMessages = {
        {"CONNECTED", MessageType::CONNECTED},
        {"ROOM_CREATED", MessageType::ROOM_CREATED},
        {"ROOM_JOINED", MessageType::ROOM_JOINED},
        {"GAME_START", MessageType::GAME_START},
        {"GAME_STATE", MessageType::GAME_STATE},
        {"MOVE_RESULT", MessageType::MOVE_RESULT},
        {"PLAYER_DISCONNECTED", MessageType::PLAYER_DISCONNECTED},
        {"GAME_OVER", MessageType::GAME_OVER},
        {"ERROR_MESSAGE", MessageType::ERROR_MESSAGE}
    };

    std::uint64_t requestId = 40;

    for (const auto& [name, type] : serverMessages) {
        cases.push_back({
            "Unsupported server message: " + name,
            makeRequest(type, requestId++)
        });
    }

    return cases;
}

void verifyErrorResponse(
    TcpConnection& client,
    const Message& request,
    const std::string& description
) {
    client.sendMessage(request);

    const Message response =
        client.receiveMessage(std::chrono::seconds(2));

    require(response.type == MessageType::ERROR_MESSAGE,
            description + ": server did not return ERROR_MESSAGE");

    require(response.requestId == request.requestId,
            description + ": ERROR response has the wrong request ID");

    std::cout << "  PASS: " << description << '\n';
}

void verifyInvalidRequest(
    TcpConnection& client,
    const InvalidRequestCase& testCase
) {
    verifyErrorResponse(
        client,
        testCase.message,
        testCase.description
    );
}

    void verifyZeroRequestIdRejected(std::uint16_t port) {
    boost::asio::io_context clientIo;
    TcpConnection client(clientIo);

    client.connect("127.0.0.1", port);

    // First establish a valid connection.
    connectPlayer(client);

    // Then send a client request using the reserved zero ID.
    Message request = makeRequest(
        MessageType::CREATE_ROOM,
        0
    );

    client.sendMessage(request);

    bool connectionClosed = false;

    try {
        static_cast<void>(
            client.receiveMessage(std::chrono::seconds(2))
        );
    }
    catch (const boost::system::system_error& exception) {
        if (exception.code() == boost::asio::error::timed_out) {
            throw std::runtime_error(
                "Zero-ID request was not rejected within two seconds"
            );
        }

        connectionClosed =
            exception.code() == boost::asio::error::eof ||
            exception.code() == boost::asio::error::connection_reset ||
            exception.code() == boost::asio::error::operation_aborted;
    }

    require(
        connectionClosed,
        "Server did not close the connection after a zero-ID request"
    );

    client.close();

    std::cout
        << "  PASS: Client request with zero request ID rejected\n";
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

        require(playerId != 0, "Server assigned an invalid player ID");

        const auto testCases = makeInvalidRequests();

        std::cout << "Running invalid client request tests:\n";

        for (const auto& testCase : testCases) {
            verifyInvalidRequest(client, testCase);
        }

        // The client is not in a room yet. These requests must be rejected.

        Message earlyReady = makeRequest(MessageType::PLAYER_READY, 70);

        verifyErrorResponse(
            client,
            earlyReady,
            "PLAYER_READY before joining a room"
        );

        Message earlyMove = makeRequest(MessageType::MAKE_MOVE, 71);
        earlyMove.payload = {{"number", 1}};

        verifyErrorResponse(
            client,
            earlyMove,
            "MAKE_MOVE before a game starts"
        );

        Message earlyRematch = makeRequest(MessageType::REMATCH, 72);

        verifyErrorResponse(
            client,
            earlyRematch,
            "REMATCH before a game is over"
        );

        // A valid room creation must still work after all previous errors.

        Message createRoom = makeRequest(MessageType::CREATE_ROOM, 80);

        client.sendMessage(createRoom);

        const Message roomResponse =
            client.receiveMessage(std::chrono::seconds(2));

        require(roomResponse.type == MessageType::ROOM_CREATED,
                "Valid CREATE_ROOM request failed");

        require(roomResponse.requestId == createRoom.requestId,
                "ROOM_CREATED response has the wrong request ID");

        std::cout << "  PASS: Valid CREATE_ROOM request succeeded\n";

        // A player cannot create a second room while already in one.

        Message duplicateRoom = makeRequest(MessageType::CREATE_ROOM, 81);

        verifyErrorResponse(
            client,
            duplicateRoom,
            "Duplicate CREATE_ROOM request"
        );

        // The first room has only one player, so readiness must fail.

        Message incompleteReady = makeRequest(MessageType::PLAYER_READY, 82);

        verifyErrorResponse(
            client,
            incompleteReady,
            "PLAYER_READY while room is not full"
        );

        // Confirm that the connection is still usable after all rejections.

        Message duplicateRoomCheck = makeRequest(
            MessageType::CREATE_ROOM,
            83
        );

        verifyErrorResponse(
            client,
            duplicateRoomCheck,
            "Client remains connected after invalid requests"
        );

        client.close();

        // Test a separate authenticated client using request ID zero.
        verifyZeroRequestIdRejected(port);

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

        std::cout << "\nAll client request validation tests passed.\n";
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
