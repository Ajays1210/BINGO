#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"

#include <barrier>
#include <chrono>
#include <iostream>
#include <thread>

using namespace multiplayer_test;

namespace {

void testJoinAndDisconnectRace() {
    constexpr int repetitions = 12;

    for (int iteration = 0; iteration < repetitions; ++iteration) {
        RunningServer server;
        boost::asio::io_context io;
        TcpConnection owner(io);
        TcpConnection joiner(io);

        owner.connect("127.0.0.1", server.port());
        joiner.connect("127.0.0.1", server.port());

        connectPlayer(owner, "RoomOwner", 1);
        connectPlayer(joiner, "RoomJoiner", 2);

        const auto room = createRoom(owner, 10);

        std::barrier gate(3);
        std::thread joinThread([&] {
            auto message = request(MessageType::JOIN_ROOM, 21);
            message.payload = {{"room_id", room}};
            gate.arrive_and_wait();
            joiner.sendMessage(message);
        });
        std::thread disconnectThread([&] {
            gate.arrive_and_wait();
            owner.close();
        });

        gate.arrive_and_wait();
        joinThread.join();
        disconnectThread.join();

        const auto joinResponse =
            receiveSkippingJoin(joiner, std::chrono::seconds(3));
        require(joinResponse.requestId == 21 &&
                    (joinResponse.type == MessageType::ROOM_JOINED ||
                     joinResponse.type == MessageType::ERROR_MESSAGE),
                "Join/disconnect race did not return its correlated response first");

        if (joinResponse.type == MessageType::ROOM_JOINED) {
            receive(joiner, MessageType::PLAYER_CONNECTION_LOST,
                    "temporary disconnect after successful join/disconnect race");
        }
        else {
            try {
                static_cast<void>(
                    receiveSkippingJoin(joiner, std::chrono::milliseconds(100)));
                throw std::runtime_error(
                    "Failed join received a stale disconnect or room message");
            }
            catch (const boost::system::system_error& error) {
                require(error.code() == boost::asio::error::timed_out,
                        "Joiner connection failed after a rejected join");
            }
        }

        try {
            static_cast<void>(
                receiveSkippingJoin(joiner, std::chrono::milliseconds(100)));
            throw std::runtime_error(
                "Join/disconnect race left a stale or duplicate message");
        }
        catch (const boost::system::system_error& error) {
            require(error.code() == boost::asio::error::timed_out,
                    "Joiner connection failed unexpectedly after the race");
        }

        joiner.close();
        server.stop();
    }
}

} // namespace

int main() try {
    RunningServer server;
    boost::asio::io_context io;
    TcpConnection a(io), b(io), c(io);

    a.connect("127.0.0.1", server.port());
    b.connect("127.0.0.1", server.port());
    c.connect("127.0.0.1", server.port());

    connectPlayer(a, "RoomA", 1);
    const auto bid = connectPlayer(b, "RoomB", 2);
    connectPlayer(c, "RoomC", 3);

    auto room = createRoom(a, 10);
    joinRoom(b, room, 20);

    auto full = request(MessageType::JOIN_ROOM, 30);
    full.payload = {{"room_id", room}};
    c.sendMessage(full);
    require(receive(c, MessageType::ERROR_MESSAGE, "third player")
                .payload.contains("message"),
            "Third player was not rejected");

    b.close();
    const auto disconnected =
        receive(a, MessageType::PLAYER_CONNECTION_LOST, "temporary room disconnect");
    require(disconnected.payload.at("player_id").get<std::uint64_t>() == bid,
            "Wrong disconnected player");

    // The remaining player keeps the room during the grace period.
    auto duplicate = request(MessageType::CREATE_ROOM, 40);
    a.sendMessage(duplicate);
    require(receiveRequest(a, MessageType::ERROR_MESSAGE, 40,
                           "retained room membership").type ==
                MessageType::ERROR_MESSAGE,
            "Disconnected room membership was released before expiry");
    const auto replacementRoom = createRoom(c, 50);
    require(replacementRoom != room, "A different player could not create a room");

    a.close();
    c.close();
    server.stop();

    RunningServer repeated;
    boost::asio::io_context repeatedIo;
    TcpConnection x(repeatedIo), y(repeatedIo);

    x.connect("127.0.0.1", repeated.port());
    y.connect("127.0.0.1", repeated.port());

    connectPlayer(x, "AgainA", 1);
    connectPlayer(y, "AgainB", 2);

    const auto firstRoom = createRoom(x, 10);
    joinRoom(y, firstRoom, 20);
    y.close();
    receive(x, MessageType::PLAYER_CONNECTION_LOST, "repeat temporary disconnect");

    auto repeatedDuplicate = request(MessageType::CREATE_ROOM, 30);
    x.sendMessage(repeatedDuplicate);
    require(receiveRequest(x, MessageType::ERROR_MESSAGE, 30,
                           "retained room after repeated disconnect").type ==
                MessageType::ERROR_MESSAGE,
            "Repeated disconnect released the room before expiry");

    x.close();
    repeated.stop();

    // Two real clients race to claim the final slot. Exactly one may join.
    RunningServer concurrent;
    boost::asio::io_context concurrentIo;
    TcpConnection owner(concurrentIo);
    TcpConnection contenderOne(concurrentIo);
    TcpConnection contenderTwo(concurrentIo);

    owner.connect("127.0.0.1", concurrent.port());
    contenderOne.connect("127.0.0.1", concurrent.port());
    contenderTwo.connect("127.0.0.1", concurrent.port());

    connectPlayer(owner, "Owner", 1);
    connectPlayer(contenderOne, "ContenderOne", 2);
    connectPlayer(contenderTwo, "ContenderTwo", 3);

    const auto contestedRoom = createRoom(owner, 10);
    std::barrier gate(3);

    std::thread joinOne([&] {
        auto message = request(MessageType::JOIN_ROOM, 21);
        message.payload = {{"room_id", contestedRoom}};
        gate.arrive_and_wait();
        contenderOne.sendMessage(message);
    });
    std::thread joinTwo([&] {
        auto message = request(MessageType::JOIN_ROOM, 22);
        message.payload = {{"room_id", contestedRoom}};
        gate.arrive_and_wait();
        contenderTwo.sendMessage(message);
    });

    gate.arrive_and_wait();
    joinOne.join();
    joinTwo.join();

    const auto resultOne =
        receiveSkippingJoin(contenderOne, std::chrono::seconds(3));
    const auto resultTwo =
        receiveSkippingJoin(contenderTwo, std::chrono::seconds(3));

    const int joined =
        static_cast<int>(resultOne.type == MessageType::ROOM_JOINED) +
        static_cast<int>(resultTwo.type == MessageType::ROOM_JOINED);

    require(joined == 1,
            "Exactly one contender must claim the final room slot");
    require((resultOne.type == MessageType::ROOM_JOINED ||
             resultOne.type == MessageType::ERROR_MESSAGE) &&
            (resultTwo.type == MessageType::ROOM_JOINED ||
             resultTwo.type == MessageType::ERROR_MESSAGE),
            "Unexpected room join race response");
    require(resultOne.requestId == 21 && resultTwo.requestId == 22,
            "Room join race response IDs do not match requests");

    owner.close();
    contenderOne.close();
    contenderTwo.close();
    concurrent.stop();

    testJoinAndDisconnectRace();

    std::cout << "Room lifecycle integration passed\n";
    return 0;
}
catch (const std::exception& exception) {
    std::cerr << exception.what() << '\n';
    return 1;
}
