#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"

#include <barrier>
#include <iostream>
#include <thread>

using namespace multiplayer_test;

int main() try {
    constexpr int repetitions = 20;
    for (int iteration = 0; iteration < repetitions; ++iteration) {
        RunningServer server;
        boost::asio::io_context clientIo;
        TcpConnection one(clientIo), two(clientIo);
        one.connect("127.0.0.1", server.port());
        two.connect("127.0.0.1", server.port());
        connectPlayer(one, "ReadyOne", 1);
        connectPlayer(two, "ReadyTwo", 2);
        const auto room = createRoom(one, 10);
        joinRoom(two, room, 20);

        std::barrier gate(3);
        std::thread first([&] {
            auto ready = request(MessageType::PLAYER_READY, 30);
            gate.arrive_and_wait();
            one.sendMessage(ready);
        });
        std::thread second([&] {
            auto ready = request(MessageType::PLAYER_READY, 40);
            gate.arrive_and_wait();
            two.sendMessage(ready);
        });
        gate.arrive_and_wait();
        first.join();
        second.join();

        for (auto* client : {&one, &two}) {
            int readyNotifications = 0;
            bool started = false;
            for (int messageIndex = 0; messageIndex < 3; ++messageIndex) {
                const auto message = receiveSkippingJoin(*client, std::chrono::seconds(3));
                if (message.type == MessageType::PLAYER_READY) {
                    require(!started, "PLAYER_READY arrived after GAME_START");
                    ++readyNotifications;
                } else if (message.type == MessageType::GAME_START) {
                    require(!started, "Duplicate GAME_START received");
                    started = true;
                } else {
                    throw std::runtime_error("Unexpected message during startup");
                }
            }
            require(readyNotifications == 2,
                    "Client did not receive both readiness notifications");
            require(started, "Client did not receive exactly one GAME_START");
        }

        one.close();
        two.close();
        server.stop();
    }
    std::cout << "Simultaneous readiness ordering passed " << repetitions
              << " iterations\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
