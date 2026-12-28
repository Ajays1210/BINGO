#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"

#include <barrier>
#include <iostream>
#include <thread>
#include <vector>

using namespace multiplayer_test;

int main() try {
    constexpr int repetitions = 20;
    for (int iteration = 0; iteration < repetitions; ++iteration) {
        RunningServer server;
        boost::asio::io_context io;
        TcpConnection survivor(io), departing(io);
        survivor.connect("127.0.0.1", server.port());
        departing.connect("127.0.0.1", server.port());
        const auto survivorId = connectPlayer(survivor, "Survivor", 1);
        const auto departingId = connectPlayer(departing, "Departing", 2);
        const auto room = createRoom(survivor, 10);
        joinRoom(departing, room, 20);

        auto ready = request(MessageType::PLAYER_READY, 30);
        survivor.sendMessage(ready);
        receive(survivor, MessageType::PLAYER_READY, "first ready");
        ready = request(MessageType::PLAYER_READY, 40);
        departing.sendMessage(ready);
        std::uint64_t startingPlayer = 0;
        for (auto* client : {&survivor, &departing}) {
            int readyCount = client == &survivor ? 1 : 0;
            bool started = false;
            while (!started) {
                const auto message = receiveSkippingJoin(*client, std::chrono::seconds(3));
                if (message.type == MessageType::PLAYER_READY) ++readyCount;
                else if (message.type == MessageType::GAME_START) {
                    started = true;
                    if (client == &survivor)
                        startingPlayer = message.payload.at("current_player_id")
                            .get<std::uint64_t>();
                } else throw std::runtime_error("Unexpected startup message");
            }
            require(readyCount == 2, "Missing ready notification");
        }
        require(startingPlayer == survivorId,
                "Test survivor was not selected as the initial mover");

        std::barrier gate(3);
        std::thread moveThread([&] {
            auto move = request(MessageType::MAKE_MOVE, 51);
            move.payload = {{"number", 7}};
            gate.arrive_and_wait();
            survivor.sendMessage(move);
        });
        std::thread disconnectThread([&] {
            gate.arrive_and_wait();
            departing.close();
        });
        gate.arrive_and_wait();
        moveThread.join();
        disconnectThread.join();

        bool gotMoveResult = false;
        bool gotDisconnect = false;
        Message moveResult;
        std::vector<std::vector<int>> histories;
        while (!gotMoveResult || !gotDisconnect) {
            const auto message = receiveSkippingJoin(survivor, std::chrono::seconds(3));
            if (message.type == MessageType::MOVE_RESULT ||
                message.type == MessageType::ERROR_MESSAGE) {
                require(message.requestId == 51, "Wrong concurrent move response ID");
                require(!gotMoveResult, "Duplicate concurrent move response");
                gotMoveResult = true;
                moveResult = message;
            } else if (message.type == MessageType::GAME_STATE) {
                require(!gotDisconnect,
                        "Stale GAME_STATE arrived after disconnect notification");
                auto history = message.payload.at("number_history")
                    .get<std::vector<int>>();
                require(histories.empty(), "Duplicate GAME_STATE for one move");
                histories.push_back(std::move(history));
            } else if (message.type == MessageType::PLAYER_CONNECTION_LOST) {
                require(!gotDisconnect, "Duplicate disconnect notification");
                require(message.payload.at("player_id").get<std::uint64_t>() ==
                            departingId,
                        "Temporary disconnect notification has wrong player ID");
                require(message.payload.at("room_id").get<std::uint64_t>() == room,
                        "Temporary disconnect notification has wrong room ID");
                gotDisconnect = true;
            } else {
                throw std::runtime_error("Unexpected survivor notification");
            }
        }
        try {
            static_cast<void>(receiveSkippingJoin(survivor, std::chrono::milliseconds(100)));
            throw std::runtime_error("Unexpected stale or duplicate message after disconnect sequence");
        } catch (const boost::system::system_error& error) {
            require(error.code() == boost::asio::error::timed_out,
                    "Survivor connection failed instead of remaining usable");
        }

        if (moveResult.type == MessageType::MOVE_RESULT) {
            require(moveResult.payload.value("status", std::string{}) == "success",
                    "Accepted move response has invalid status");
            require(moveResult.payload.at("called_number").get<int>() == 7,
                    "Accepted move response has wrong number");
            require(histories.size() == 1 && histories.front() == std::vector<int>{7},
                    "Accepted move state was missing or inconsistent");
        } else {
            require(histories.empty(), "Rejected move published game state");
        }

        // Deterministically exercise cleanup-first ordering: the room has
        // already been removed before this later move request is processed.
        auto afterCleanup = request(MessageType::MAKE_MOVE, 52);
        afterCleanup.payload = {{"number", 8}};
        survivor.sendMessage(afterCleanup);
        const auto noGame = receiveRequest(
            survivor, MessageType::ERROR_MESSAGE, 52, "move after cleanup");
        require(noGame.payload.contains("message"),
                "Post-cleanup move rejection omitted its error");

        // The old room remains reserved, but the server can still create a
        // separate room for a new client.
        TcpConnection replacement(io);
        replacement.connect("127.0.0.1", server.port());
        connectPlayer(replacement, "Replacement", 3);
        const auto newRoom = createRoom(replacement, 60);
        require(newRoom != room, "Server reused stale room state");
        auto attemptJoin = request(MessageType::JOIN_ROOM, 70);
        attemptJoin.payload = {{"room_id", newRoom}};
        survivor.sendMessage(attemptJoin);
        receiveRequest(survivor, MessageType::ERROR_MESSAGE, 70,
                       "survivor remains in retained room");
        replacement.close();
        survivor.close();
        server.stop();
    }
    std::cout << "Move/disconnect ordering passed " << repetitions << " iterations\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
