#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"
#include <barrier>
#include <iostream>
#include <thread>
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

    // Two real clients race to claim the final slot. Room state and player
    // mappings must reflect precisely one successful join.
    RunningServer concurrent; boost::asio::io_context io3;
    TcpConnection owner(io3), contenderOne(io3), contenderTwo(io3);
    owner.connect("127.0.0.1",concurrent.port());
    contenderOne.connect("127.0.0.1",concurrent.port());
    contenderTwo.connect("127.0.0.1",concurrent.port());
    connectPlayer(owner,"Owner",1); connectPlayer(contenderOne,"ContenderOne",2);
    connectPlayer(contenderTwo,"ContenderTwo",3);
    const auto contested=createRoom(owner,10);
    std::barrier gate(3);
    std::thread joinOne([&]{ auto m=request(MessageType::JOIN_ROOM,21); m.payload={{"room_id",contested}}; gate.arrive_and_wait(); contenderOne.sendMessage(m); });
    std::thread joinTwo([&]{ auto m=request(MessageType::JOIN_ROOM,22); m.payload={{"room_id",contested}}; gate.arrive_and_wait(); contenderTwo.sendMessage(m); });
    gate.arrive_and_wait(); joinOne.join(); joinTwo.join();
    const auto resultOne=receiveSkippingJoin(contenderOne, std::chrono::seconds(3));
    const auto resultTwo=receiveSkippingJoin(contenderTwo, std::chrono::seconds(3));
    const int joined=static_cast<int>(resultOne.type==MessageType::ROOM_JOINED)+
                     static_cast<int>(resultTwo.type==MessageType::ROOM_JOINED);
    require(joined==1,"Exactly one contender must claim the final room slot");
    require((resultOne.type==MessageType::ROOM_JOINED||resultOne.type==MessageType::ERROR_MESSAGE)&&
            (resultTwo.type==MessageType::ROOM_JOINED||resultTwo.type==MessageType::ERROR_MESSAGE),
            "Unexpected room join race response");
    require(resultOne.requestId==21&&resultTwo.requestId==22,
            "Room join race response IDs do not match requests");
    owner.close(); contenderOne.close(); contenderTwo.close(); concurrent.stop();
    std::cout << "Room lifecycle integration passed\n"; return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
