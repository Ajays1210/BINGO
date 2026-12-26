#include "MultiplayerTestHelpers.h"
#include <array>
#include <iostream>
using namespace multiplayer_test;
int main() try {
    RunningServer s; boost::asio::io_context io; TcpConnection a(io),b(io);
    a.connect("127.0.0.1",s.port()); b.connect("127.0.0.1",s.port());
    connectPlayer(a,"RematchA",1); connectPlayer(b,"RematchB",2);
    const auto room=createRoom(a,10); joinRoom(b,room,20);
    auto ready=request(MessageType::PLAYER_READY,30); a.sendMessage(ready); receive(a,MessageType::PLAYER_READY,"ready");
    ready=request(MessageType::PLAYER_READY,40); b.sendMessage(ready);
    Message startA,startB;
    for(auto* pair : {&a,&b}) {
        Message m; do { m=pair->receiveMessage(std::chrono::seconds(3)); } while(m.type==MessageType::PLAYER_READY);
        require(m.type==MessageType::GAME_START,"Initial GAME_START missing"); if(pair==&a)startA=m;else startB=m;
    }
    auto player=startA.payload.at("current_player_id").get<std::uint64_t>();
    const auto aid=startA.payload.at("player_id").get<std::uint64_t>();
    bool ended=false;
    for(int n=1;n<=25&&!ended;++n) {
        TcpConnection& active = player==aid ? a:b;
        auto move=request(MessageType::MAKE_MOVE,100+n); move.payload={{"number",n}}; active.sendMessage(move);
        receive(active,MessageType::MOVE_RESULT,"move");
        auto x=receive(a,MessageType::GAME_STATE,"state a"); auto y=receive(b,MessageType::GAME_STATE,"state b");
        player=x.payload.at("next_player_id").get<std::uint64_t>();
        ended=x.payload.at("game_over").get<bool>();
        if(ended) { receive(a,MessageType::GAME_OVER,"over a"); receive(b,MessageType::GAME_OVER,"over b"); }
        (void)y;
    }
    require(ended,"Initial game did not finish");
    a.sendMessage(request(MessageType::REMATCH,500));
    require(receiveRequest(a,MessageType::REMATCH,500,"waiting").payload.at("status")=="waiting","First request not waiting");
    receiveRequest(a,MessageType::REMATCH,0,"notify a"); receiveRequest(b,MessageType::REMATCH,0,"notify b");
    b.sendMessage(request(MessageType::REMATCH,501));
    require(receiveRequest(b,MessageType::REMATCH,501,"started").payload.at("status")=="started","Rematch did not start");
    auto newA=receive(a,MessageType::GAME_START,"rematch a"); auto newB=receive(b,MessageType::GAME_START,"rematch b");
    require(newA.payload.at("current_player_id")!=startA.payload.at("current_player_id"),"Starting player did not rotate");
    require(newA.payload.at("board").size()==5&&newB.payload.at("board").size()==5,"Rematch boards invalid");
    a.close(); b.close(); s.stop(); std::cout<<"Rematch integration passed\n"; return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
