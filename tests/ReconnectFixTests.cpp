#include "multiplayer/MultiplayerTestHelpers.h"

#include <iostream>

using namespace multiplayer_test;

namespace {

Message connectWith(TcpConnection& c, const std::string& name,
                    const std::string& token, std::uint64_t id) {
    auto m = request(MessageType::CONNECT, id);
    m.payload = {{"player_name", name}};
    if (!token.empty()) m.payload["resume_token"] = token;
    c.sendMessage(m);
    return receiveRequest(c, MessageType::CONNECTED, id, "CONNECT");
}

void startGame(TcpConnection& a, TcpConnection& b) {
    a.sendMessage(request(MessageType::PLAYER_READY, 20));
    receive(a, MessageType::PLAYER_READY, "a ready");
    receive(b, MessageType::PLAYER_READY, "b told a is ready");
    b.sendMessage(request(MessageType::PLAYER_READY, 21));
    receive(b, MessageType::PLAYER_READY, "b ready");
    receive(a, MessageType::PLAYER_READY, "a told b is ready");
    receive(a, MessageType::GAME_START, "a start");
    receive(b, MessageType::GAME_START, "b start");
}

// The restored state must name the player who really called the number,
// and a resumed player must be told if the opponent is still offline.
void testResumedGameState() {
    RunningServer server;
    boost::asio::io_context io;
    TcpConnection a(io), b(io), a2(io), b2(io);
    a.connect("127.0.0.1", server.port());
    b.connect("127.0.0.1", server.port());
    const auto first = connectWith(a, "alice", "", 1);
    const auto second = connectWith(b, "bob", "", 2);
    const auto aliceId = first.payload.at("player_id").get<std::uint64_t>();
    const auto room = createRoom(a, 10);
    joinRoom(b, room, 11);
    startGame(a, b);

    auto move = request(MessageType::MAKE_MOVE, 30);
    move.payload = {{"number", 7}};
    a.sendMessage(move);
    receive(a, MessageType::MOVE_RESULT, "move accepted");
    receive(a, MessageType::GAME_STATE, "a state");
    receive(b, MessageType::GAME_STATE, "b state");

    a.close();
    receive(b, MessageType::PLAYER_CONNECTION_LOST, "b told a dropped");
    b.close();

    a2.connect("127.0.0.1", server.port());
    connectWith(a2, "alice",
                first.payload.at("resume_token").get<std::string>(), 40);
    receive(a2, MessageType::GAME_START, "restored start");
    const auto state = receive(a2, MessageType::GAME_STATE, "restored state");
    require(state.payload.at("caller_player_id").get<std::uint64_t>() == aliceId,
            "Restored state names the wrong caller");
    receive(a2, MessageType::PLAYER_CONNECTION_LOST,
            "resumed player told the opponent is offline");

    b2.connect("127.0.0.1", server.port());
    connectWith(b2, "bob",
                second.payload.at("resume_token").get<std::string>(), 41);
    receive(a2, MessageType::PLAYER_RECONNECTED, "a told b is back");
}

// A token whose session is still live gives a new player, not a rejection.
void testTokenOfLiveSession() {
    RunningServer server;
    boost::asio::io_context io;
    TcpConnection a(io), copy(io);
    a.connect("127.0.0.1", server.port());
    copy.connect("127.0.0.1", server.port());
    const auto first = connectWith(a, "carol", "", 1);
    const auto second = connectWith(
        copy, "carol",
        first.payload.at("resume_token").get<std::string>(), 2);
    require(second.payload.at("player_id") != first.payload.at("player_id"),
            "Second client took over the live session");
    require(!second.payload.contains("resume_token"),
            "Second client would overwrite the saved token");
    createRoom(a, 3);
}

} // namespace

int main() try {
    testResumedGameState();
    testTokenOfLiveSession();
    std::cout << "Reconnect fix tests passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Reconnect fix test failed: " << error.what() << '\n';
    return 1;
}
