#include "multiplayer/MultiplayerTestHelpers.h"

#include <iostream>

using namespace multiplayer_test;

namespace {

void testJoinAndRematchNotices() {
    RunningServer s;
    boost::asio::io_context io;
    TcpConnection a(io), b(io);
    a.connect("127.0.0.1", s.port());
    b.connect("127.0.0.1", s.port());
    connectPlayer(a, "Alice", 1);
    const auto bob = connectPlayer(b, "Bob", 1);

    joinRoom(b, createRoom(a, 2), 2);
    const auto ownerNotice =
        receive(a, MessageType::PLAYER_JOINED, "owner join notice");
    const auto joinerNotice =
        receive(b, MessageType::PLAYER_JOINED, "joiner join notice");

    for (const auto* notice : {&ownerNotice, &joinerNotice}) {
        require(notice->payload.at("player_id").get<std::uint64_t>() == bob,
                "join notice names the wrong player");
        require(notice->payload.at("player_name").get<std::string>() == "Bob",
                "join notice contains the wrong player name");
    }
    require(!ownerNotice.payload.at("is_self").get<bool>(),
            "room owner received a self-join notification");
    require(joinerNotice.payload.at("is_self").get<bool>(),
            "joining player did not receive a self-join notification");

    a.sendMessage(request(MessageType::PLAYER_READY, 3));
    b.sendMessage(request(MessageType::PLAYER_READY, 3));
    for (auto* c : {&a, &b}) {
        while (c->receiveMessage(std::chrono::seconds(3)).type !=
               MessageType::GAME_START) {
        }
    }

    bool over = false;
    for (int number = 1; number <= 25 && !over; ++number) {
        auto& caller = number % 2 == 1 ? a : b;
        auto move = request(MessageType::MAKE_MOVE,
                            static_cast<std::uint64_t>(number + 10));
        move.payload = {{"number", number}};
        caller.sendMessage(move);
        receive(caller, MessageType::MOVE_RESULT, "move result");
        for (auto* c : {&a, &b}) {
            over = receive(*c, MessageType::GAME_STATE, "state")
                       .payload.at("game_over").get<bool>();
        }
    }
    require(over, "game did not finish");
    receive(a, MessageType::GAME_OVER, "game over");
    receive(b, MessageType::GAME_OVER, "game over");

    a.sendMessage(request(MessageType::REMATCH, 100));
    receiveRequest(a, MessageType::REMATCH, 100, "rematch reply");
    receive(b, MessageType::REMATCH, "opponent notice");

    // The next thing Alice sees must be the reply to her next request.
    a.sendMessage(request(MessageType::CREATE_ROOM, 101));
    receiveRequest(a, MessageType::ERROR_MESSAGE, 101,
                   "requester was notified of her own rematch");
}

void testWaitingRoomTimesOut() {
    using std::chrono::milliseconds;
    boost::asio::io_context serverIo;
    bingo::server::TcpServer server{serverIo, 0};
    server.setTimeouts(milliseconds(60000), milliseconds(200),
                       milliseconds(800));
    std::thread worker([&server] { server.run(); });

    boost::asio::io_context io;
    TcpConnection a(io);
    a.connect("127.0.0.1", server.getPort());
    connectPlayer(a, "Alone", 1);
    createRoom(a, 2);

    bool stayed = false;
    bool closed = false;
    try {
        a.receiveMessage(milliseconds(500));
    } catch (const boost::system::system_error& error) {
        stayed = error.code() == boost::asio::error::timed_out;
    }
    try {
        a.receiveMessage(milliseconds(2000));
    } catch (const boost::system::system_error& error) {
        closed = error.code() != boost::asio::error::timed_out;
    }

    server.stop();
    worker.join();
    require(stayed, "waiting player was dropped at the normal idle limit");
    require(closed, "waiting room never timed out");
}

} // namespace

int main() try {
    testJoinAndRematchNotices();
    testWaitingRoomTimesOut();
    std::cout << "Room notification tests passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
