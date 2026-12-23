
#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <cstdint>
#include <exception>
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

Message makeRequest(
    MessageType type,
    std::uint64_t requestId
) {
    Message message;
    message.type = type;
    message.requestId = requestId;
    return message;
}

Message receiveExpected(
    TcpConnection& connection,
    MessageType expectedType,
    const std::string& description
) {
    Message response = connection.receiveMessage();

    if (response.type != expectedType) {
        throw std::runtime_error(
            description + ": received an unexpected message type"
        );
    }

    return response;
}

std::uint64_t connectPlayer(
    TcpConnection& connection,
    const std::string& playerName,
    std::uint64_t requestId
) {
    Message request = makeRequest(MessageType::CONNECT, requestId);
    request.payload = {
        {"player_name", playerName}
    };

    connection.sendMessage(request);

    const Message response = receiveExpected(
        connection,
        MessageType::CONNECTED,
        "Player connection"
    );

    require(
        response.requestId == requestId,
        "CONNECT response has the wrong request ID"
    );

    require(
        response.payload.contains("player_id"),
        "CONNECTED response is missing player_id"
    );

    require(
        response.payload.value("status", std::string{}) == "success",
        "CONNECT handshake was not successful"
    );

    return response.payload.at("player_id").get<std::uint64_t>();
}

Message receiveGameStart(TcpConnection& connection) {
    for (int i = 0; i < 5; ++i) {
        Message message = connection.receiveMessage();

        if (message.type == MessageType::GAME_START) {
            return message;
        }

        require(
            message.type == MessageType::PLAYER_READY,
            "Unexpected message while waiting for GAME_START"
        );
    }

    throw std::runtime_error("GAME_START was not received");
}

void verifyGameStart(
    const Message& message,
    std::uint64_t expectedPlayerId
) {
    require(
        message.payload.contains("player_id"),
        "GAME_START is missing player_id"
    );

    require(
        message.payload.at("player_id").get<std::uint64_t>() ==
            expectedPlayerId,
        "GAME_START contains the wrong player ID"
    );

    require(
        message.payload.contains("board") &&
        message.payload.at("board").is_array() &&
        message.payload.at("board").size() == 5,
        "GAME_START contains an invalid board"
    );

    for (const auto& row : message.payload.at("board")) {
        require(
            row.is_array() && row.size() == 5,
            "GAME_START board does not have five columns"
        );
    }

    require(
        message.payload.contains("current_player_id"),
        "GAME_START is missing current_player_id"
    );
}

void runIntegrationTest() {
    boost::asio::io_context serverIo;

    // Port zero asks the operating system to choose an available port.
    bingo::server::TcpServer server(serverIo, 0);
    const std::uint16_t port = server.getPort();

    require(port != 0, "Server did not receive a valid port");

    std::exception_ptr serverException;

    std::thread serverThread([&server, &serverException]() {
        try {
            server.run();
        }
        catch (...) {
            serverException = std::current_exception();
        }
    });

    try {
        boost::asio::io_context clientIo;

        TcpConnection playerOne(clientIo);
        TcpConnection playerTwo(clientIo);

        // 1. Connect both real TCP clients.
        playerOne.connect("127.0.0.1", port);
        playerTwo.connect("127.0.0.1", port);

        const std::uint64_t playerOneId =
            connectPlayer(playerOne, "IntegrationPlayer1", 1);

        const std::uint64_t playerTwoId =
            connectPlayer(playerTwo, "IntegrationPlayer2", 2);

        require(
            playerOneId != playerTwoId,
            "Server assigned duplicate player IDs"
        );

        // 2. Player one creates a room.
        Message createRequest =
            makeRequest(MessageType::CREATE_ROOM, 10);

        playerOne.sendMessage(createRequest);

        const Message created = receiveExpected(
            playerOne,
            MessageType::ROOM_CREATED,
            "Room creation"
        );

        require(
            created.requestId == 10,
            "ROOM_CREATED has the wrong request ID"
        );

        require(
            created.payload.contains("room_id"),
            "ROOM_CREATED is missing room_id"
        );

        const std::uint64_t roomId =
            created.payload.at("room_id").get<std::uint64_t>();

        require(roomId != 0, "Server created an invalid room ID");

        // 3. Player two joins the room.
        Message joinRequest =
            makeRequest(MessageType::JOIN_ROOM, 20);

        joinRequest.payload = {
            {"room_id", roomId}
        };

        playerTwo.sendMessage(joinRequest);

        const Message joined = receiveExpected(
            playerTwo,
            MessageType::ROOM_JOINED,
            "Room joining"
        );

        require(
            joined.requestId == 20,
            "ROOM_JOINED has the wrong request ID"
        );

        require(
            joined.payload.at("room_id").get<std::uint64_t>() ==
                roomId,
            "Player two joined the wrong room"
        );

        // 4. Player one becomes ready.
        Message readyOne =
            makeRequest(MessageType::PLAYER_READY, 30);

        playerOne.sendMessage(readyOne);

        const Message readyOneResponse = receiveExpected(
            playerOne,
            MessageType::PLAYER_READY,
            "Player one readiness"
        );

        require(
            readyOneResponse.requestId == 30,
            "Player one readiness response has the wrong request ID"
        );

        // 5. Player two becomes ready.
        Message readyTwo =
            makeRequest(MessageType::PLAYER_READY, 40);

        playerTwo.sendMessage(readyTwo);

        // Both clients may receive readiness notifications before
        // their GAME_START message.
        const Message startOne = receiveGameStart(playerOne);
        const Message startTwo = receiveGameStart(playerTwo);

        verifyGameStart(startOne, playerOneId);
        verifyGameStart(startTwo, playerTwoId);

        const std::uint64_t currentPlayerId =
            startOne.payload.at("current_player_id")
                .get<std::uint64_t>();

        require(
            currentPlayerId ==
                startTwo.payload.at("current_player_id")
                    .get<std::uint64_t>(),
            "Players received different starting turns"
        );

        require(
            currentPlayerId == playerOneId ||
            currentPlayerId == playerTwoId,
            "Server selected an unknown starting player"
        );

        // 6. The player whose turn it is makes a valid move.
        TcpConnection* currentPlayer =
            currentPlayerId == playerOneId
                ? &playerOne
                : &playerTwo;

        TcpConnection* otherPlayer =
            currentPlayerId == playerOneId
                ? &playerTwo
                : &playerOne;

        Message moveRequest =
            makeRequest(MessageType::MAKE_MOVE, 50);

        moveRequest.payload = {
            {"number", 1}
        };

        currentPlayer->sendMessage(moveRequest);

        const Message moveResult = receiveExpected(
            *currentPlayer,
            MessageType::MOVE_RESULT,
            "Move result"
        );

        require(
            moveResult.requestId == 50,
            "MOVE_RESULT has the wrong request ID"
        );

        require(
            moveResult.payload.value("status", std::string{}) ==
                "success",
            "Server did not accept the valid move"
        );

        const Message currentPlayerState = receiveExpected(
            *currentPlayer,
            MessageType::GAME_STATE,
            "Current player's game state"
        );

        const Message otherPlayerState = receiveExpected(
            *otherPlayer,
            MessageType::GAME_STATE,
            "Other player's game state"
        );

        require(
            currentPlayerState.payload.at("number_history") ==
                otherPlayerState.payload.at("number_history"),
            "Players received different number histories"
        );

        require(
            currentPlayerState.payload.at("number_history").size() == 1,
            "Game state does not contain the accepted move"
        );

        require(
            currentPlayerState.payload.at("called_number").get<int>() == 1,
            "Game state contains the wrong called number"
        );

        // 7. Disconnect player one and verify notification to player two.
        playerOne.close();

        const Message disconnect = receiveExpected(
            playerTwo,
            MessageType::PLAYER_DISCONNECTED,
            "Opponent disconnect notification"
        );

        require(
            disconnect.payload.at("player_id").get<std::uint64_t>() ==
                playerOneId,
            "Disconnect notification identifies the wrong player"
        );

        playerTwo.close();

        // 8. Stop the server and wait for all client handlers.
        server.stop();

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        std::cout
            << "Server integration test passed:\n"
            << "  - Two client connections and handshakes\n"
            << "  - Room creation and joining\n"
            << "  - Player readiness and game start\n"
            << "  - Move acceptance and state broadcasting\n"
            << "  - Opponent disconnect notification\n"
            << "  - Server shutdown\n";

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
        runIntegrationTest();
        return 0;
    }
    catch (const std::exception& exception) {
        std::cerr
            << "Server integration test failed: "
            << exception.what()
            << '\n';

        return 1;
    }
}
