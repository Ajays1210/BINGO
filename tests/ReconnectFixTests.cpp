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

// A player whose room closed while they were offline is told why, and is not
// told that a session was restored.
void testRoomClosedWhileOffline() {
    RunningServer server;
    boost::asio::io_context io;
    TcpConnection a(io), b(io), a2(io);
    a.connect("127.0.0.1", server.port());
    b.connect("127.0.0.1", server.port());
    const auto first = connectWith(a, "alice", "", 1);
    connectWith(b, "bob", "", 2);
    const auto room = createRoom(a, 10);
    joinRoom(b, room, 11);
    startGame(a, b);

    a.close();
    receive(b, MessageType::PLAYER_CONNECTION_LOST, "b told a dropped");
    b.sendMessage(request(MessageType::LEAVE_ROOM, 20));
    receiveRequest(b, MessageType::ROOM_LEFT, 20, "bob leaves");

    a2.connect("127.0.0.1", server.port());
    const auto back = connectWith(
        a2, "alice", first.payload.at("resume_token").get<std::string>(), 30);
    require(back.payload.at("player_id") == first.payload.at("player_id"),
            "Resume lost the player ID");
    require(!back.payload.value("resumed", false),
            "Server claimed to restore a closed room");
    const auto closed = receive(a2, MessageType::PLAYER_DISCONNECTED,
                                "told the room closed");
    require(closed.payload.at("room_id").get<std::uint64_t>() == room,
            "Closure names the wrong room");
    createRoom(a2, 31);
}

// Calls numbers in order, alternating turns, until someone wins.
void finishGame(TcpConnection& a, TcpConnection& b) {
    for (int number = 1; number <= 25; ++number) {
        const bool aliceTurn = number % 2 == 1;
        auto& mover = aliceTurn ? a : b;
        auto& other = aliceTurn ? b : a;
        auto move = request(MessageType::MAKE_MOVE, 100 + number);
        move.payload = {{"number", number}};
        mover.sendMessage(move);
        receive(mover, MessageType::MOVE_RESULT, "move accepted");
        const auto state = receive(mover, MessageType::GAME_STATE, "mover state");
        receive(other, MessageType::GAME_STATE, "other state");
        if (state.payload.at("game_over").get<bool>()) {
            receive(mover, MessageType::GAME_OVER, "mover game over");
            receive(other, MessageType::GAME_OVER, "other game over");
            return;
        }
    }
    require(false, "Game did not finish");
}

// A rematch must not start while a player is away, even if that player had
// already voted before dropping.
void testNoRematchWhileOpponentAbsent() {
    RunningServer server;
    boost::asio::io_context io;
    TcpConnection a(io), b(io), a2(io);
    a.connect("127.0.0.1", server.port());
    b.connect("127.0.0.1", server.port());
    const auto first = connectWith(a, "alice", "", 1);
    connectWith(b, "bob", "", 2);
    const auto room = createRoom(a, 10);
    joinRoom(b, room, 11);
    startGame(a, b);
    finishGame(a, b);

    auto vote = request(MessageType::REMATCH, 200);
    vote.payload = {{"room_id", room}};
    a.sendMessage(vote);
    receive(a, MessageType::REMATCH, "alice vote accepted");
    receive(b, MessageType::REMATCH, "bob told of alice vote");
    a.close();
    receive(b, MessageType::PLAYER_CONNECTION_LOST, "b told a dropped");

    vote.requestId = 201;
    b.sendMessage(vote);
    const auto waiting = receive(b, MessageType::REMATCH, "bob vote");
    require(waiting.payload.at("status") == "waiting",
            "Rematch started against an absent player");

    a2.connect("127.0.0.1", server.port());
    connectWith(a2, "alice",
                first.payload.at("resume_token").get<std::string>(), 40);
    receive(a2, MessageType::GAME_START, "restored start");
    receive(a2, MessageType::GAME_STATE, "restored state");
    receive(a2, MessageType::GAME_OVER, "restored game over");
    receive(a2, MessageType::REMATCH, "returning player told of the request");
    // Nothing but the reconnect notice: no new game was started meanwhile.
    receive(b, MessageType::PLAYER_RECONNECTED, "b told a is back");

    vote.requestId = 202;
    a2.sendMessage(vote);
    const auto started = receive(a2, MessageType::REMATCH, "alice votes again");
    require(started.payload.at("status") == "started",
            "Rematch did not start once both players agreed");
    receive(a2, MessageType::GAME_START, "alice new game");
    receive(b, MessageType::GAME_START, "bob new game");
}

} // namespace

int main() try {
    testRoomClosedWhileOffline();
    testNoRematchWhileOpponentAbsent();
    testResumedGameState();
    testTokenOfLiveSession();
    std::cout << "Reconnect fix tests passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "Reconnect fix test failed: " << error.what() << '\n';
    return 1;
}
