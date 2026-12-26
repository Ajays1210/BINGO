#include "MultiplayerTestHelpers.h"
#include <iostream>
using namespace multiplayer_test;

static std::uint64_t setupGame(TcpConnection& a, TcpConnection& b,
                               std::uint64_t aid) {
    const auto room=createRoom(a,10); joinRoom(b,room,20);
    auto r=request(MessageType::PLAYER_READY,30); a.sendMessage(r); receive(a,MessageType::PLAYER_READY,"ready a");
    r=request(MessageType::PLAYER_READY,40); b.sendMessage(r);
    // Readiness notifications precede GAME_START on each peer.
    std::uint64_t first=0;
    for(auto* c:{&a,&b}) { bool started=false; for(int i=0;i<3&&!started;++i) { auto m=c->receiveMessage(std::chrono::seconds(3)); if(m.type==MessageType::GAME_START) { started=true; if(m.payload.at("player_id").get<std::uint64_t>()==aid) first=m.payload.at("current_player_id").get<std::uint64_t>(); } else require(m.type==MessageType::PLAYER_READY,"Unexpected startup notification"); } require(started,"GAME_START missing"); }
    return first;
}
int main() try {
    // Disconnect in a room and verify notification, room release, and server recovery.
    RunningServer s; boost::asio::io_context io; TcpConnection a(io),b(io),c(io);
    a.connect("127.0.0.1",s.port()); b.connect("127.0.0.1",s.port()); c.connect("127.0.0.1",s.port());
    connectPlayer(a,"A",1); auto bid=connectPlayer(b,"B",2); connectPlayer(c,"C",3);
    auto room=createRoom(a,10); joinRoom(b,room,20); b.close();
    require(receive(a,MessageType::PLAYER_DISCONNECTED,"room disconnect").payload.at("player_id")==bid,"Wrong disconnect identity");
    createRoom(a,30); // proves player membership was released
    a.close(); c.close(); s.stop();

    // A gameplay disconnect and a disconnect during a pending rematch both notify the survivor.
    for(bool pendingRematch : {false,true}) {
        RunningServer run; boost::asio::io_context clients; TcpConnection p(clients),q(clients);
        p.connect("127.0.0.1",run.port()); q.connect("127.0.0.1",run.port());
        const auto pid=connectPlayer(p,"P",1); connectPlayer(q,"Q",2); auto turn=setupGame(p,q,pid);
        if(pendingRematch) {
            // Finish a real game before issuing a rematch request.
            bool done=false;
            for(int number=1;number<=25&&!done;++number) {
                TcpConnection& active=turn==pid?p:q;
                auto move=request(MessageType::MAKE_MOVE,100+number); move.payload={{"number",number}}; active.sendMessage(move);
                auto result=receiveRequest(active,MessageType::MOVE_RESULT,100+number,"move");
                require(result.payload.value("status",std::string{})=="success","Valid game move rejected");
                auto x=receive(p,MessageType::GAME_STATE,"state p"); auto y=receive(q,MessageType::GAME_STATE,"state q");
                done=x.payload.at("game_over").get<bool>();
                if(done){receive(p,MessageType::GAME_OVER,"over p");receive(q,MessageType::GAME_OVER,"over q");}
                else turn=x.payload.at("next_player_id").get<std::uint64_t>();
                (void)y;
            }
            require(done,"Could not finish game before pending rematch test");
            p.sendMessage(request(MessageType::REMATCH,50));
            receiveRequest(p,MessageType::REMATCH,50,"pending rematch response");
            receiveRequest(p,MessageType::REMATCH,0,"pending rematch notification");
            receiveRequest(q,MessageType::REMATCH,0,"pending rematch notification");
        }
        q.close();
        auto notice=receive(p,MessageType::PLAYER_DISCONNECTED,"game disconnect");
        require(notice.payload.at("player_id").get<std::uint64_t>()!=pid,"Self reported disconnected");
        p.close(); run.stop();
    }
    std::cout<<"Disconnect integration passed\n"; return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
