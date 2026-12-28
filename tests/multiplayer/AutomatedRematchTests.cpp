#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"

#include <barrier>
#include <chrono>
#include <iostream>
#include <thread>

using namespace multiplayer_test;

int main() try {
    RunningServer server;
    boost::asio::io_context io;
    TcpConnection a(io), b(io);

    a.connect("127.0.0.1", server.port());
    b.connect("127.0.0.1", server.port());

    connectPlayer(a, "RematchA", 1);
    connectPlayer(b, "RematchB", 2);

    const auto room = createRoom(a, 10);
    joinRoom(b, room, 20);

    auto ready = request(MessageType::PLAYER_READY, 30);
    a.sendMessage(ready);
    receive(a, MessageType::PLAYER_READY, "ready");

    ready = request(MessageType::PLAYER_READY, 40);
    b.sendMessage(ready);

    Message startA;
    Message startB;

    for (auto* client : {&a, &b}) {
        Message message;
        do {
            message = receiveSkippingJoin(
                *client, std::chrono::seconds(3));
        } while (message.type == MessageType::PLAYER_READY);

        require(message.type == MessageType::GAME_START,
                "Initial GAME_START missing");

        if (client == &a) {
            startA = message;
        }
        else {
            startB = message;
        }
    }

    auto currentPlayer =
        startA.payload.at("current_player_id").get<std::uint64_t>();
    const auto playerA =
        startA.payload.at("player_id").get<std::uint64_t>();
    const auto playerB =
        startB.payload.at("player_id").get<std::uint64_t>();
    require(playerA != playerB, "Players received the same player ID");

    bool ended = false;

    for (int number = 1; number <= 25 && !ended; ++number) {
        TcpConnection& active = currentPlayer == playerA ? a : b;
        auto move = request(
            MessageType::MAKE_MOVE,
            static_cast<std::uint64_t>(100 + number));
        move.payload = {{"number", number}};
        active.sendMessage(move);

        receive(active, MessageType::MOVE_RESULT, "move");

        const auto stateA = receive(a, MessageType::GAME_STATE, "state a");
        const auto stateB = receive(b, MessageType::GAME_STATE, "state b");

        currentPlayer =
            stateA.payload.at("next_player_id").get<std::uint64_t>();
        ended = stateA.payload.at("game_over").get<bool>();

        if (ended) {
            receive(a, MessageType::GAME_OVER, "over a");
            receive(b, MessageType::GAME_OVER, "over b");
        }

        (void)stateB;
    }

    require(ended, "Initial game did not finish");

    // Both players request a rematch concurrently. Each gets one response,
    // and only the opponent gets the single waiting notification.
    std::barrier gate(3);
    std::thread requestA([&] {
        gate.arrive_and_wait();
        a.sendMessage(request(MessageType::REMATCH, 500));
    });
    std::thread requestB([&] {
        gate.arrive_and_wait();
        b.sendMessage(request(MessageType::REMATCH, 501));
    });

    gate.arrive_and_wait();
    requestA.join();
    requestB.join();

    Message newA;
    Message newB;
    int totalRematchMessages = 0;

    for (auto* client : {&a, &b}) {
        int rematchMessages = 0;
        bool started = false;

        while (!started) {
            const auto message =
                receiveSkippingJoin(*client, std::chrono::seconds(3));

            if (message.type == MessageType::REMATCH) {
                ++rematchMessages;
                require(message.requestId == 0 ||
                        (client == &a
                            ? message.requestId == 500
                            : message.requestId == 501),
                        "Concurrent rematch response has wrong request ID");

                const auto status =
                    message.payload.value("status", std::string{});
                require(status == "waiting" || status == "started",
                        "Invalid rematch status");
            }
            else if (message.type == MessageType::GAME_START) {
                started = true;
                if (client == &a) {
                    newA = message;
                }
                else {
                    newB = message;
                }
            }
            else {
                throw std::runtime_error(
                    "Unexpected concurrent rematch message");
            }
        }

        totalRematchMessages += rematchMessages;
    }

    require(totalRematchMessages == 3,
            "Missing or duplicate rematch notification/response");
    require(newA.payload.at("current_player_id") !=
                startA.payload.at("current_player_id"),
            "Starting player did not rotate");
    require(newA.payload.at("board").size() == 5 &&
            newB.payload.at("board").size() == 5,
            "Rematch boards invalid");

    // Finish the rematch so we can test duplicate votes at the network layer.
    currentPlayer =
        newA.payload.at("current_player_id").get<std::uint64_t>();
    ended = false;

    for (int number = 1; number <= 25 && !ended; ++number) {
        TcpConnection& active = currentPlayer == playerA ? a : b;
        auto move = request(
            MessageType::MAKE_MOVE,
            static_cast<std::uint64_t>(600 + number));
        move.payload = {{"number", number}};
        active.sendMessage(move);

        receive(active, MessageType::MOVE_RESULT, "rematch move");
        const auto stateA = receive(a, MessageType::GAME_STATE, "rematch state a");
        receive(b, MessageType::GAME_STATE, "rematch state b");

        ended = stateA.payload.at("game_over").get<bool>();
        currentPlayer =
            stateA.payload.at("next_player_id").get<std::uint64_t>();

        if (ended) {
            receive(a, MessageType::GAME_OVER, "rematch over a");
            receive(b, MessageType::GAME_OVER, "rematch over b");
        }
    }

    require(ended, "Rematch game did not finish");

    // First vote notifies the opponent once.
    a.sendMessage(request(MessageType::REMATCH, 800));
    const auto firstVote =
        receiveRequest(a, MessageType::REMATCH, 800, "first rematch vote");
    require(firstVote.payload.at("status") == "waiting",
            "First rematch vote should wait");
    receive(b, MessageType::REMATCH, "first vote opponent notice");

    // A duplicate vote gets its own response but must not notify B again.
    a.sendMessage(request(MessageType::REMATCH, 801));
    const auto duplicateVote =
        receiveRequest(a, MessageType::REMATCH, 801, "duplicate rematch vote");
    require(duplicateVote.payload.at("status") == "waiting",
            "Duplicate vote should remain waiting");

    try {
        static_cast<void>(
            receiveSkippingJoin(b, std::chrono::milliseconds(150)));
        throw std::runtime_error(
            "Duplicate rematch vote notified the opponent again");
    }
    catch (const boost::system::system_error& error) {
        require(error.code() == boost::asio::error::timed_out,
                "Opponent connection failed during duplicate-vote check");
    }

    // The other player's first vote starts the next game and rotates again.
    b.sendMessage(request(MessageType::REMATCH, 802));
    const auto secondVote =
        receiveRequest(b, MessageType::REMATCH, 802, "second rematch vote");
    require(secondVote.payload.at("status") == "started",
            "Second player's vote did not start the next game");

    const auto nextStartA = receive(a, MessageType::GAME_START, "next game A");
    const auto nextStartB = receive(b, MessageType::GAME_START, "next game B");
    require(nextStartA.payload.at("current_player_id") ==
                startA.payload.at("current_player_id"),
            "Starting player did not rotate back on the second rematch");
    require(nextStartB.payload.at("current_player_id") ==
                nextStartA.payload.at("current_player_id"),
            "Players received different starting-player IDs");

    a.close();
    b.close();
    server.stop();

    std::cout << "Rematch integration passed\n";
    return 0;
}
catch (const std::exception& exception) {
    std::cerr << exception.what() << '\n';
    return 1;
}
