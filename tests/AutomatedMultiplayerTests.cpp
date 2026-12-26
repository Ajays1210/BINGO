#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/server/TcpServer.h"

#include <boost/asio.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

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

Message receiveExpected(
    TcpConnection& connection,
    MessageType expectedType,
    const std::string& description
) {
    Message message = connection.receiveMessage();

    require(
        message.type == expectedType,
        description + ": unexpected message received"
    );

    return message;
}

std::uint64_t connectPlayer(
    TcpConnection& connection,
    const std::string& name,
    std::uint64_t requestId
) {
    Message request = makeRequest(MessageType::CONNECT, requestId);
    request.payload = {{"player_name", name}};

    connection.sendMessage(request);

    const Message response = receiveExpected(
        connection,
        MessageType::CONNECTED,
        "Player connection"
    );

    require(
        response.requestId == requestId,
        "CONNECTED contains the wrong request ID"
    );

    require(
        response.payload.value("status", std::string{}) == "success",
        "Player connection failed"
    );

    require(
        response.payload.contains("player_id"),
        "CONNECTED is missing player_id"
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

void verifyBoard(const Message& startMessage) {
    require(
        startMessage.payload.contains("board"),
        "GAME_START is missing the board"
    );

    const auto& board = startMessage.payload.at("board");

    require(
        board.is_array() && board.size() == 5,
        "Board must contain five rows"
    );

    std::array<bool, 26> found{};

    for (const auto& row : board) {
        require(
            row.is_array() && row.size() == 5,
            "Board must contain five columns"
        );

        for (const auto& value : row) {
            require(
                value.is_number_integer(),
                "Board contains a non-integer value"
            );

            const int number = value.get<int>();

            require(
                number >= 1 && number <= 25,
                "Board contains a number outside 1-25"
            );

            require(
                !found[static_cast<std::size_t>(number)],
                "Board contains a duplicate number"
            );

            found[static_cast<std::size_t>(number)] = true;
        }
    }

    for (int number = 1; number <= 25; ++number) {
        require(
            found[static_cast<std::size_t>(number)],
            "Board is missing a number"
        );
    }
}

void runAutomatedMultiplayerTest() {
    boost::asio::io_context serverIo;

    // Let the operating system choose an available port.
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

        // 1. Connect two actual TCP clients.
        playerOne.connect("127.0.0.1", port);
        playerTwo.connect("127.0.0.1", port);

        const std::uint64_t playerOneId =
            connectPlayer(playerOne, "AutoPlayer1", 1);

        const std::uint64_t playerTwoId =
            connectPlayer(playerTwo, "AutoPlayer2", 2);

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

        const std::uint64_t roomId =
            created.payload.at("room_id").get<std::uint64_t>();

        require(roomId != 0, "Server created an invalid room");

        // 3. Player two joins the room.
        Message joinRequest =
            makeRequest(MessageType::JOIN_ROOM, 20);

        joinRequest.payload = {{"room_id", roomId}};
        playerTwo.sendMessage(joinRequest);

        const Message joined = receiveExpected(
            playerTwo,
            MessageType::ROOM_JOINED,
            "Room joining"
        );

        require(
            joined.payload.at("room_id").get<std::uint64_t>() == roomId,
            "Player two joined the wrong room"
        );

        // 4. Both players become ready.
        Message readyOne =
            makeRequest(MessageType::PLAYER_READY, 30);

        playerOne.sendMessage(readyOne);

        static_cast<void>(receiveExpected(
            playerOne,
            MessageType::PLAYER_READY,
            "Player one readiness"
        ));

        Message readyTwo =
            makeRequest(MessageType::PLAYER_READY, 40);

        playerTwo.sendMessage(readyTwo);

        // 5. Both clients receive their game-start messages.
        const Message startOne = receiveGameStart(playerOne);
        const Message startTwo = receiveGameStart(playerTwo);

        verifyBoard(startOne);
        verifyBoard(startTwo);

        require(
            startOne.payload.at("player_id").get<std::uint64_t>() ==
                playerOneId,
            "Player one received the wrong player ID"
        );

        require(
            startTwo.payload.at("player_id").get<std::uint64_t>() ==
                playerTwoId,
            "Player two received the wrong player ID"
        );

        std::uint64_t currentPlayerId =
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

        // 6. Generate a randomized order of all 25 possible numbers.
        std::vector<int> numbers(25);
        std::iota(numbers.begin(), numbers.end(), 1);

        std::mt19937 generator(std::random_device{}());
        std::shuffle(numbers.begin(), numbers.end(), generator);

        std::size_t acceptedMoves = 0;
        bool gameFinished = false;

        for (int number : numbers) {
            if (gameFinished) {
                break;
            }

            TcpConnection& activePlayer =
                currentPlayerId == playerOneId
                    ? playerOne
                    : playerTwo;

            // Submit a move for the player whose turn it is.
            Message moveRequest = makeRequest(
                MessageType::MAKE_MOVE,
                100 + acceptedMoves
            );

            moveRequest.payload = {{"number", number}};
            activePlayer.sendMessage(moveRequest);

            // The sender receives MOVE_RESULT first.
            const Message moveResult = receiveExpected(
                activePlayer,
                MessageType::MOVE_RESULT,
                "Automated move"
            );

            require(
                moveResult.payload.value(
                    "status",
                    std::string{}
                ) == "success",
                "Server rejected a valid automated move"
            );

            require(
                moveResult.payload.at("called_number").get<int>() ==
                    number,
                "MOVE_RESULT contains the wrong number"
            );

            // Both clients must receive the updated game state.
            const Message stateOne = receiveExpected(
                playerOne,
                MessageType::GAME_STATE,
                "Player one game state"
            );

            const Message stateTwo = receiveExpected(
                playerTwo,
                MessageType::GAME_STATE,
                "Player two game state"
            );

            ++acceptedMoves;

            require(
                stateOne.payload.at("number_history") ==
                    stateTwo.payload.at("number_history"),
                "Players received different number histories"
            );

            require(
                stateOne.payload.at("number_history").size() ==
                    acceptedMoves,
                "Number history has an incorrect length"
            );

            require(
                stateOne.payload.at("called_number").get<int>() ==
                    number,
                "GAME_STATE contains the wrong called number"
            );

            require(
                stateOne.payload.at("game_over").get<bool>() ==
                    stateTwo.payload.at("game_over").get<bool>(),
                "Players disagree about game completion"
            );

            require(
                stateOne.payload.at("next_player_id").get<std::uint64_t>() ==
                    stateTwo.payload.at("next_player_id")
                        .get<std::uint64_t>(),
                "Players received different next-player IDs"
            );

            gameFinished =
                stateOne.payload.at("game_over").get<bool>();

            if (gameFinished) {
                const Message gameOverOne = receiveExpected(
                    playerOne,
                    MessageType::GAME_OVER,
                    "Player one game-over notification"
                );

                const Message gameOverTwo = receiveExpected(
                    playerTwo,
                    MessageType::GAME_OVER,
                    "Player two game-over notification"
                );

                require(
                    gameOverOne.payload.at("tie") ==
                        gameOverTwo.payload.at("tie"),
                    "Players received different tie results"
                );

                require(
                    gameOverOne.payload.at("winner_id") ==
                        gameOverTwo.payload.at("winner_id"),
                    "Players received different winner IDs"
                );

                require(
                    gameOverOne.payload.at("game_over").get<bool>() &&
                        gameOverTwo.payload.at("game_over").get<bool>(),
                    "GAME_OVER notification has an invalid status"
                );

                const bool tie =
                    gameOverOne.payload.at("tie").get<bool>();

                const auto& winner =
                    gameOverOne.payload.at("winner_id");

                require(
                    tie ? winner.is_null() : !winner.is_null(),
                    "Winner ID does not match the game result"
                );

                if (!tie) {
                    const std::uint64_t winnerId =
                        winner.get<std::uint64_t>();

                    require(
                        winnerId == playerOneId ||
                            winnerId == playerTwoId,
                        "Server reported an unknown winner"
                    );
                }

                std::cout
                    << "\nGame completed successfully.\n"
                    << "  Accepted moves: " << acceptedMoves << '\n'
                    << "  Result: " << (tie ? "Tie" : "Winner declared")
                    << '\n';
            }
            else {
                currentPlayerId =
                    stateOne.payload.at("next_player_id")
                        .get<std::uint64_t>();

                require(
                    currentPlayerId == playerOneId ||
                        currentPlayerId == playerTwoId,
                    "Server selected an unknown next player"
                );
            }
        }

        require(
            gameFinished,
            "Game did not finish after all 25 numbers were called"
        );

        require(
            acceptedMoves <= 25,
            "Game accepted more than 25 moves"
        );

        playerOne.close();
        playerTwo.close();

        server.stop();

        if (serverThread.joinable()) {
            serverThread.join();
        }

        if (serverException) {
            std::rethrow_exception(serverException);
        }

        std::cout
            << "\nAutomated multiplayer test passed:\n"
            << "  - Two real TCP clients connected\n"
            << "  - Room creation and joining\n"
            << "  - Both players became ready\n"
            << "  - Both randomized boards were validated\n"
            << "  - Randomized moves were played automatically\n"
            << "  - Turn rotation was verified\n"
            << "  - Game states were synchronized\n"
            << "  - Winner/tie notification was verified\n"
            << "  - Server shutdown completed\n";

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
        runAutomatedMultiplayerTest();
        return 0;
    }
    catch (const std::exception& exception) {
        std::cerr
            << "\nAutomated multiplayer test failed: "
            << exception.what() << '\n';

        return 1;
    }
}