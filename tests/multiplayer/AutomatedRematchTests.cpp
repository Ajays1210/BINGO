#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"
#include <barrier>
#include <array>
#include <iostream>
#include <thread>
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
        Message m; do { m=receiveSkippingJoin(*pair, std::chrono::seconds(3)); } while(m.type==MessageType::PLAYER_READY);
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
    std::barrier gate(3);
    std::thread requestA([&]{ gate.arrive_and_wait(); a.sendMessage(request(MessageType::REMATCH,500)); });
    std::thread requestB([&]{ gate.arrive_and_wait(); b.sendMessage(request(MessageType::REMATCH,501)); });
    gate.arrive_and_wait(); requestA.join(); requestB.join();
    Message newA,newB;
    int totalRematchMessages=0;
    for (auto* client : {&a,&b}) {
        int rematchMessages=0; bool started=false;
        while(!started) {
            const auto message=receiveSkippingJoin(*client, std::chrono::seconds(3));
            if(message.type==MessageType::REMATCH) {
                ++rematchMessages;
                require(message.requestId==0 ||
                        (client==&a ? message.requestId==500 : message.requestId==501),
                        "Concurrent rematch response has wrong request ID");
                const auto status=message.payload.value("status",std::string{});
                require(status=="waiting"||status=="started","Invalid rematch status");
            } else if(message.type==MessageType::GAME_START) {
                started=true;
                if(client==&a) newA=message; else newB=message;
            }
            else throw std::runtime_error("Unexpected concurrent rematch message");
        }
        totalRematchMessages+=rematchMessages;
    }
    // Two replies, plus one notification to the other player.
    require(totalRematchMessages==3,"Missing or duplicate rematch notification/response");
    require(newA.payload.at("current_player_id")!=startA.payload.at("current_player_id"),"Starting player did not rotate");
    require(newA.payload.at("board").size()==5&&newB.payload.at("board").size()==5,"Rematch boards invalid");
    a.close(); b.close(); s.stop(); std::cout<<"Rematch integration passed\n"; return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
