#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"

#include <barrier>
#include <algorithm>
#include <iostream>
#include <thread>
#include <vector>

using namespace multiplayer_test;

namespace {
struct Observation {
    Message result;
    std::vector<std::vector<int>> histories;
};

Observation collect(TcpConnection& client, std::uint64_t requestId,
                    int expectedStates) {
    Observation observed;
    bool gotResult = false;
    while (!gotResult || static_cast<int>(observed.histories.size()) < expectedStates) {
        const auto message = receiveSkippingJoin(client, std::chrono::seconds(3));
        if (message.type == MessageType::MOVE_RESULT ||
            message.type == MessageType::ERROR_MESSAGE) {
            require(message.requestId == requestId, "Wrong move response request ID");
            require(!gotResult, "Duplicate move response");
            observed.result = message;
            gotResult = true;
        } else if (message.type == MessageType::GAME_STATE) {
            std::vector<int> history = message.payload.at("number_history")
                .get<std::vector<int>>();
            if (!observed.histories.empty()) {
                require(history.size() == observed.histories.back().size() + 1,
                        "Client received duplicate or skipped game state");
                require(std::equal(observed.histories.back().begin(),
                                   observed.histories.back().end(), history.begin()),
                        "Client received a non-monotonic game history");
            }
            observed.histories.push_back(std::move(history));
        } else {
            throw std::runtime_error("Unexpected message during concurrent move test");
        }
    }
    return observed;
}
}

int main() try {
    constexpr int repetitions = 12;
    for (int iteration = 0; iteration < repetitions; ++iteration) {
        RunningServer server;
        boost::asio::io_context io;
        TcpConnection one(io), two(io);
        one.connect("127.0.0.1", server.port());
        two.connect("127.0.0.1", server.port());
        const auto oneId = connectPlayer(one, "MoveOne", 1);
        const auto twoId = connectPlayer(two, "MoveTwo", 2);
        const auto room = createRoom(one, 10);
        joinRoom(two, room, 20);
        auto ready = request(MessageType::PLAYER_READY, 30);
        one.sendMessage(ready);
        receive(one, MessageType::PLAYER_READY, "first ready response");
        ready = request(MessageType::PLAYER_READY, 40);
        two.sendMessage(ready);
        for (auto* client : {&one, &two}) {
            int readiness = client == &one ? 1 : 0;
            bool started = false;
            while (!started) {
                const auto m = receiveSkippingJoin(*client, std::chrono::seconds(3));
                if (m.type == MessageType::PLAYER_READY) ++readiness;
                else if (m.type == MessageType::GAME_START) started = true;
                else throw std::runtime_error("Unexpected startup message");
            }
            require(readiness == 2, "Missing readiness notification");
        }

        // A barrier releases both writes together. The active player’s request
        // and the other player’s request can be processed in either order.
        std::barrier gate(3);
        std::thread sendOne([&] { auto m=request(MessageType::MAKE_MOVE,101); m.payload={{"number",1}}; gate.arrive_and_wait(); one.sendMessage(m); });
        std::thread sendTwo([&] { auto m=request(MessageType::MAKE_MOVE,202); m.payload={{"number",2}}; gate.arrive_and_wait(); two.sendMessage(m); });
        gate.arrive_and_wait();
        sendOne.join(); sendTwo.join();

        const auto first = collect(one, 101, 0);
        const auto second = collect(two, 202, 0);
        const bool firstAccepted = first.result.type == MessageType::MOVE_RESULT;
        const bool secondAccepted = second.result.type == MessageType::MOVE_RESULT;
        require(firstAccepted || secondAccepted, "Both concurrent moves were rejected");

        // Collect the broadcasts after the sender responses. Their counts are
        // determined by the actual serialized decisions, not by send timing.
        const int accepted = static_cast<int>(firstAccepted) + static_cast<int>(secondAccepted);
        auto finishStates = [accepted](TcpConnection& client,
                                       std::vector<std::vector<int>> histories) {
            while (static_cast<int>(histories.size()) < accepted) {
                const auto m=receiveSkippingJoin(client, std::chrono::seconds(3));
                require(m.type==MessageType::GAME_STATE,"Expected GAME_STATE broadcast");
                auto h=m.payload.at("number_history").get<std::vector<int>>();
                if(!histories.empty()) {
                    require(h.size()==histories.back().size()+1,"History regressed or skipped");
                    require(std::equal(histories.back().begin(),histories.back().end(),h.begin()),"History prefix mismatch");
                }
                histories.push_back(std::move(h));
            }
            return histories;
        };
        // collect() with zero states above reads only through its own response;
        // state broadcasts already queued are then drained in wire order.
        const auto historiesOne = finishStates(one, first.histories);
        const auto historiesTwo = finishStates(two, second.histories);
        require(historiesOne == historiesTwo, "Clients received different ordered histories");
        require(static_cast<int>(historiesOne.size()) == accepted,
                "Accepted move did not produce exactly one state per client");
        if (firstAccepted && secondAccepted) {
            require(first.result.payload.at("called_number").get<int>() == 1,
                    "Player one accepted response has wrong number");
            require(second.result.payload.at("called_number").get<int>() == 2,
                    "Player two accepted response has wrong number");
            require(historiesOne[0] == std::vector<int>{1},
                    "First accepted move history mismatch");
            require(historiesOne[1] == std::vector<int>({1,2}),
                    "Second accepted move history mismatch");
        } else {
            const auto& acceptedResult = firstAccepted ? first.result : second.result;
            const auto& rejectedResult = firstAccepted ? second.result : first.result;
            require(rejectedResult.type == MessageType::ERROR_MESSAGE,
                    "Out-of-turn concurrent request was not rejected");
            require(acceptedResult.payload.at("called_number").get<int>() ==
                        historiesOne.back().back(),
                    "Accepted response and history disagree");
        }
        // Confirm identical final snapshots after applying the request results.
        require(!historiesOne.empty(), "No state was published for accepted move");
        (void)oneId; (void)twoId;
        one.close(); two.close(); server.stop();
    }
    std::cout << "Concurrent move integration passed " << repetitions << " iterations\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n'; return 1;
}
