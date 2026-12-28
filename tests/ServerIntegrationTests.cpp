#include "TestReceive.h"

#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace {

using TcpConnection = ::TestTcpConnection;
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
    Message response = receiveSkippingJoin(connection);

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
    std::uint64_t requestId,
    std::string* resumeToken = nullptr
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

    if (resumeToken != nullptr) {
        require(response.payload.contains("resume_token"),
                "CONNECTED response is missing resume_token");
        *resumeToken = response.payload.at("resume_token").get<std::string>();
        require(!resumeToken->empty(), "Server issued an empty resume token");
    }

    return response.payload.at("player_id").get<std::uint64_t>();
}

Message receiveGameStart(TcpConnection& connection) {
    for (int i = 0; i < 5; ++i) {
        Message message = receiveSkippingJoin(connection);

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

void runHandshakeTimeoutTest() {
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
        TcpConnection idleClient(clientIo);

        // Connect successfully, but deliberately do not send CONNECT.
        idleClient.connect("127.0.0.1", port);

        const auto startTime = std::chrono::steady_clock::now();
        bool connectionClosed = false;

        try {
            // The client's timeout is longer than the server's
            // five-second handshake timeout.
            static_cast<void>(
                receiveSkippingJoin(idleClient, std::chrono::seconds(8))
            );
        }
        catch (const boost::system::system_error& exception) {
            require(
                exception.code() != boost::asio::error::timed_out,
                "Client receive timed out before the server closed the idle connection"
            );

            connectionClosed = true;
        }
        catch (const std::exception&) {
            // EOF or connection reset indicates that the server closed it.
            connectionClosed = true;
        }

        const auto elapsed =
            std::chrono::steady_clock::now() - startTime;

        require(
            connectionClosed,
            "Server did not close the client that skipped the CONNECT handshake"
        );

        require(
            elapsed < std::chrono::seconds(7),
            "Server took too long to close the idle handshake connection"
        );

        idleClient.close();

        server.stop();

        require(
            serverFinished.wait_for(std::chrono::seconds(5)) ==
                std::future_status::ready,
            "Server did not shut down after the handshake timeout test"
        );

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        std::cout
            << "Handshake timeout test passed:\n"
            << "  - Idle TCP connection was accepted\n"
            << "  - No CONNECT message was sent\n"
            << "  - Server closed the connection within the expected time\n";
    }
    catch (...) {
        server.stop();

        if (serverThread.joinable()) {
            serverThread.join();
        }

        throw;
    }
}

void runIntegrationTest() {
    boost::asio::io_context serverIo;

    // Port zero asks the operating system to choose an available port.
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

        TcpConnection playerOne(clientIo);
        TcpConnection playerTwo(clientIo);

        // 1. Connect both real TCP clients.
        playerOne.connect("127.0.0.1", port);
        playerTwo.connect("127.0.0.1", port);

        std::string playerOneResumeToken;
        const std::uint64_t playerOneId =
            connectPlayer(
                playerOne, "IntegrationPlayer1", 1, &playerOneResumeToken
            );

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

        // Receive the first GAME_START and submit the opening move right
        // away, before reading the second client's GAME_START. This forces
        // the startup/first-move boundary that must preserve message order.
        const Message startOne = receiveGameStart(playerOne);
        verifyGameStart(startOne, playerOneId);

        const std::uint64_t currentPlayerId =
            startOne.payload.at("current_player_id")
                .get<std::uint64_t>();

        require(
            currentPlayerId == playerOneId,
            "Server did not preserve the initial room player's turn"
        );

        // 6. Make the first move before receiving player two's GAME_START.
        Message moveRequest =
            makeRequest(MessageType::MAKE_MOVE, 50);

        moveRequest.payload = {
            {"number", 1}
        };

        playerOne.sendMessage(moveRequest);

        const Message moveResult = receiveExpected(
            playerOne,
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

        const Message playerOneState = receiveExpected(
            playerOne,
            MessageType::GAME_STATE,
            "Player one's game state"
        );

        // If GAME_STATE overtook GAME_START, receiveGameStart rejects it.
        const Message startTwo = receiveGameStart(playerTwo);
        verifyGameStart(startTwo, playerTwoId);

        require(
            currentPlayerId ==
                startTwo.payload.at("current_player_id")
                    .get<std::uint64_t>(),
            "Players received different starting turns"
        );

        const Message playerTwoState = receiveExpected(
            playerTwo,
            MessageType::GAME_STATE,
            "Player two's game state"
        );

        require(
            playerOneState.payload.at("number_history") ==
                playerTwoState.payload.at("number_history"),
            "Players received different number histories"
        );

        require(
            playerOneState.payload.at("number_history").size() == 1,
            "Game state does not contain the accepted move"
        );

        require(
            playerOneState.payload.at("called_number").get<int>() == 1,
            "Game state contains the wrong called number"
        );

        // 7. Disconnect player one, verify the temporary notice, then resume.
        playerOne.close();

        const Message temporaryDisconnect = playerTwo.receiveMessage(
            std::chrono::seconds(3)
        );
        require(
            temporaryDisconnect.type == MessageType::PLAYER_CONNECTION_LOST,
            "Opponent was not notified of the temporary disconnect"
        );

        Message pausedMove = makeRequest(MessageType::MAKE_MOVE, 55);
        pausedMove.payload = {{"number", 2}};
        playerTwo.sendMessage(pausedMove);
        const Message pausedResult = receiveExpected(
            playerTwo, MessageType::ERROR_MESSAGE, "Paused game move"
        );
        require(
            pausedResult.payload.value("message", std::string{}).find("paused") !=
                std::string::npos,
            "Server did not pause gameplay while the opponent was disconnected"
        );

        TcpConnection resumedPlayerOne(clientIo);
        resumedPlayerOne.connect("127.0.0.1", port);
        Message resumeRequest = makeRequest(MessageType::CONNECT, 60);
        resumeRequest.payload = {
            {"player_name", "IntegrationPlayer1"},
            {"resume_token", playerOneResumeToken}
        };
        resumedPlayerOne.sendMessage(resumeRequest);

        const Message resumedResponse = receiveExpected(
            resumedPlayerOne, MessageType::CONNECTED, "Session resume"
        );
        require(
            resumedResponse.payload.at("player_id").get<std::uint64_t>() ==
                playerOneId,
            "Resumed session did not preserve the original player ID"
        );
        require(
            resumedResponse.payload.value("resumed", false),
            "Server did not mark the CONNECTED response as resumed"
        );
        require(
            resumedResponse.payload.at("resume_token").get<std::string>() !=
                playerOneResumeToken,
            "Resume token was not rotated after use"
        );

        TcpConnection replayedTokenClient(clientIo);
        replayedTokenClient.connect("127.0.0.1", port);
        Message replayRequest = makeRequest(MessageType::CONNECT, 61);
        replayRequest.payload = {
            {"player_name", "IntegrationPlayer1"},
            {"resume_token", playerOneResumeToken}
        };
        replayedTokenClient.sendMessage(replayRequest);
        const Message replayResponse = receiveExpected(
            replayedTokenClient, MessageType::CONNECTED, "Resume token replay"
        );
        require(
            replayResponse.payload.at("player_id").get<std::uint64_t>() !=
                playerOneId &&
            !replayResponse.payload.value("resumed", false),
            "A previously consumed resume token restored the old session"
        );
        replayedTokenClient.close();

        const Message restoredStart = receiveGameStart(resumedPlayerOne);
        verifyGameStart(restoredStart, playerOneId);
        require(
            restoredStart.payload.at("board") == playerOneState.payload.at("board"),
            "Reconnect did not restore the original player board"
        );
        require(
            restoredStart.payload.at("current_player_id") ==
                playerOneState.payload.at("next_player_id"),
            "Reconnect did not restore the current turn"
        );
        require(
            restoredStart.payload.at("room_id").get<std::uint64_t>() == roomId,
            "Reconnect did not restore the original room ID"
        );
        const Message restoredState = receiveExpected(
            resumedPlayerOne, MessageType::GAME_STATE,
            "Restored game state"
        );
        require(
            restoredState.payload.at("number_history") ==
                playerOneState.payload.at("number_history"),
            "Reconnect did not restore the complete number history"
        );

        const Message reconnectNotice = playerTwo.receiveMessage(
            std::chrono::seconds(3)
        );
        require(
            reconnectNotice.type == MessageType::PLAYER_RECONNECTED,
            "Opponent was not notified when the player reconnected"
        );

        // Keep both players connected and connect another idle client.
        TcpConnection playerThree(clientIo);
        playerThree.connect("127.0.0.1", port);
        const std::uint64_t playerThreeId =
            connectPlayer(playerThree, "IntegrationPlayer3", 3);
        require(
            playerThreeId != playerOneId &&
                playerThreeId != playerTwoId,
            "Server assigned a duplicate player ID"
        );

        // 8. Stop while accept is active and three handlers are blocked in
        // receiveMessage. Repeated stop is supported and must be harmless.
        server.stop();
        server.stop();

        require(
            serverFinished.wait_for(std::chrono::seconds(5)) ==
                std::future_status::ready,
            "Server shutdown did not complete promptly"
        );

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        bool playerTwoClosed = false;
        try {
            static_cast<void>(receiveSkippingJoin(playerTwo));
        }
        catch (const std::exception&) {
            playerTwoClosed = true;
        }
        require(playerTwoClosed, "Server did not close player two's socket");

        bool playerThreeClosed = false;
        try {
            static_cast<void>(receiveSkippingJoin(playerThree));
        }
        catch (const std::exception&) {
            playerThreeClosed = true;
        }
        require(
            playerThreeClosed,
            "Server did not close player three's socket"
        );

        playerTwo.close();
        playerThree.close();

        std::cout
            << "Server integration test passed:\n"
            << "  - Two client connections and handshakes\n"
            << "  - Room creation and joining\n"
            << "  - Player readiness and game start\n"
            << "  - Move acceptance and state broadcasting\n"
            << "  - Resume token issuance and single-use rotation\n"
            << "  - Player identity and game-state restoration after reconnect\n"
            << "  - Temporary disconnect and reconnect notifications\n"
            << "  - Shutdown with three blocked client handlers\n"
            << "  - Idempotent stop and prompt handler completion\n";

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
        runHandshakeTimeoutTest();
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
