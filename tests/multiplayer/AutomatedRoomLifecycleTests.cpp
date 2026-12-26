#include "MultiplayerTestHelpers.h"
#include <iostream>
using namespace multiplayer_test;
int main() try {
    RunningServer s; boost::asio::io_context io;
    TcpConnection a(io), b(io), c(io);
    a.connect("127.0.0.1", s.port()); b.connect("127.0.0.1", s.port()); c.connect("127.0.0.1", s.port());
    connectPlayer(a,"RoomA",1); const auto bid=connectPlayer(b,"RoomB",2); connectPlayer(c,"RoomC",3);
    auto room=createRoom(a,10); joinRoom(b,room,20);
    auto full=request(MessageType::JOIN_ROOM,30); full.payload={{"room_id",room}}; c.sendMessage(full);
    require(receive(c,MessageType::ERROR_MESSAGE,"third player").payload.contains("message"),"Third player was not rejected");
    b.close();
    auto disconnected=receive(a,MessageType::PLAYER_DISCONNECTED,"room disconnect");
    require(disconnected.payload.at("player_id").get<std::uint64_t>()==bid,"Wrong disconnected player");
    // Cleanup releases the remaining player; it can create a fresh room.
    room=createRoom(a,40); require(room!=0,"Room recreation failed");
    a.close(); c.close(); s.stop();
    RunningServer second; boost::asio::io_context io2; TcpConnection x(io2),y(io2);
    x.connect("127.0.0.1",second.port()); y.connect("127.0.0.1",second.port());
    connectPlayer(x,"AgainA",1); connectPlayer(y,"AgainB",2);
    const auto again=createRoom(x,10); joinRoom(y,again,20); y.close();
    receive(x,MessageType::PLAYER_DISCONNECTED,"repeat cleanup");
    const auto third=createRoom(x,30); require(third!=again,"Repeated cleanup did not permit a new room");
    x.close(); second.stop();
    std::cout << "Room lifecycle integration passed\n"; return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
