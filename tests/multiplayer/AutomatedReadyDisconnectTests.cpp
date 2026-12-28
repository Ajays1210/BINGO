#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"

#include <chrono>
#include <iostream>
#include <string>

using namespace multiplayer_test;

namespace {

void runReadyDisconnectScenario(int iteration) {
    RunningServer server;

    boost::asio::io_context clientIo;
    TcpConnection one(clientIo);
    TcpConnection two(clientIo);

    one.connect("127.0.0.1", server.port());
    two.connect("127.0.0.1", server.port());

    const auto oneId = connectPlayer(one, "ReadyDisconnectOne", 1);
    const auto twoId = connectPlayer(two, "ReadyDisconnectTwo", 2);

    require(
    oneId != twoId,
    "Server assigned the same ID to both players"
    );

    const auto room = createRoom(one, 10);
    joinRoom(two, room, 20);

    // The first player becomes ready.
    one.sendMessage(request(MessageType::PLAYER_READY, 30));

    const auto oneReady = receive(
        one,
        MessageType::PLAYER_READY,
        "First player's READY notification"
    );

    const auto twoReady = receive(
        two,
        MessageType::PLAYER_READY,
        "First player's READY notification for opponent"
    );

    require(
        oneReady.payload.at("player_id").get<std::uint64_t>() == oneId &&
        twoReady.payload.at("player_id").get<std::uint64_t>() == oneId,
        "First READY notification contained the wrong player ID"
    );

    // The second player sends READY while the first player disconnects.
    two.sendMessage(request(MessageType::PLAYER_READY, 40));
    one.close();

    bool disconnectReceived = false;
    bool readyAfterDisconnect = false;
    bool gameStartAfterDisconnect = false;

    // First, wait up to 3 seconds for the temporary disconnect notification.
    const auto disconnectDeadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);

    while (!disconnectReceived &&
           std::chrono::steady_clock::now() < disconnectDeadline) {

        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                disconnectDeadline - std::chrono::steady_clock::now()
            );

        if (remaining <= std::chrono::milliseconds::zero()) {
            break;
        }

        try {
            const auto message = receiveSkippingJoin(two, remaining);

            if (message.type ==
                bingo::protocol::MessageType::PLAYER_CONNECTION_LOST) {
                disconnectReceived = true;
            }
        }
        catch (const boost::system::system_error& error) {
            if (error.code() == boost::asio::error::timed_out) {
                break;
            }

            throw;
        }
    }

    require(
        disconnectReceived,
        "Iteration " + std::to_string(iteration) +
            ": remaining player did not receive PLAYER_CONNECTION_LOST"
    );

    // After disconnect notification, allow 200 ms to detect any
    // incorrectly published READY or GAME_START messages.
    const auto quietDeadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(200);

    while (std::chrono::steady_clock::now() < quietDeadline) {
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                quietDeadline - std::chrono::steady_clock::now()
            );

        if (remaining <= std::chrono::milliseconds::zero()) {
            break;
        }

        try {
            const auto message = receiveSkippingJoin(two, remaining);

            if (message.type ==
                bingo::protocol::MessageType::PLAYER_READY) {
                readyAfterDisconnect = true;
            }
            else if (message.type ==
                     bingo::protocol::MessageType::GAME_START) {
                gameStartAfterDisconnect = true;
            }
        }
        catch (const boost::system::system_error& error) {
            if (error.code() == boost::asio::error::timed_out) {
                break;
            }

            throw;
        }
    }

    require(
        !readyAfterDisconnect,
        "Iteration " + std::to_string(iteration) +
            ": PLAYER_READY arrived after PLAYER_CONNECTION_LOST"
    );

    require(
        !gameStartAfterDisconnect,
        "Iteration " + std::to_string(iteration) +
            ": GAME_START arrived after PLAYER_CONNECTION_LOST"
    );

    two.close();
    server.stop();
}

} // namespace

int main() try {
    constexpr int repetitions = 50;

    for (int iteration = 1; iteration <= repetitions; ++iteration) {
        runReadyDisconnectScenario(iteration);
    }

    std::cout << "READY/disconnect ordering passed "
              << repetitions << " iterations\n";

    return 0;
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
