#include "../TestReceive.h"
#include "MultiplayerTestHelpers.h"
#include <barrier>
#include <iostream>
#include <thread>
using namespace multiplayer_test;

static std::uint64_t setupGame(TcpConnection& a, TcpConnection& b,
                               std::uint64_t aid) {
    const auto room=createRoom(a,10); joinRoom(b,room,20);
    auto r=request(MessageType::PLAYER_READY,30); a.sendMessage(r); receive(a,MessageType::PLAYER_READY,"ready a");
    r=request(MessageType::PLAYER_READY,40); b.sendMessage(r);
    // Readiness notifications precede GAME_START on each peer.
    std::uint64_t first=0;
    for(auto* c:{&a,&b}) { bool started=false; for(int i=0;i<3&&!started;++i) { auto m=receiveSkippingJoin(*c, std::chrono::seconds(3)); if(m.type==MessageType::GAME_START) { started=true; if(m.payload.at("player_id").get<std::uint64_t>()==aid) first=m.payload.at("current_player_id").get<std::uint64_t>(); } else require(m.type==MessageType::PLAYER_READY,"Unexpected startup notification"); } require(started,"GAME_START missing"); }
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
            // Race the first rematch request against peer disconnect. Either
            // request or cleanup may serialize first; both outcomes must end
            // with one response and one disconnect notification.
            std::barrier gate(3);
            std::thread rematch([&]{ gate.arrive_and_wait(); p.sendMessage(request(MessageType::REMATCH,50)); });
            std::thread disconnect([&]{ gate.arrive_and_wait(); q.close(); });
            gate.arrive_and_wait(); rematch.join(); disconnect.join();
            bool response=false, disconnected=false;
            int waitingNotifications=0;
            while(!response || !disconnected) {
                const auto message=receiveSkippingJoin(p, std::chrono::seconds(3));
                if(message.type==MessageType::REMATCH || message.type==MessageType::ERROR_MESSAGE) {
                    if(message.requestId==50) {
                        require(!response,"Duplicate rematch response"); response=true;
                    } else {
                        require(message.type==MessageType::REMATCH && message.requestId==0,
                                "Unexpected rematch notification");
                        require(++waitingNotifications<=1,
                                "Duplicate waiting notification");
                        // A waiting notice may precede the disconnect. The
                        // request itself gets exactly one nonzero-ID response.
                    }
                } else if(message.type==MessageType::PLAYER_DISCONNECTED) {
                    require(message.payload.at("player_id").get<std::uint64_t>()!=pid,
                            "Wrong disconnect identity");
                    require(!disconnected,"Duplicate disconnect notification");
                    disconnected=true;
                } else throw std::runtime_error("Unexpected message in rematch/disconnect race");
            }
            try { static_cast<void>(receiveSkippingJoin(p, std::chrono::milliseconds(100))); throw std::runtime_error("Stale rematch message after disconnect"); }
            catch(const boost::system::system_error& error) { require(error.code()==boost::asio::error::timed_out,"Unexpected socket failure after disconnect"); }
        } else {
            q.close();
        }
        if(!pendingRematch) {
            auto notice=receive(p,MessageType::PLAYER_DISCONNECTED,"game disconnect");
            require(notice.payload.at("player_id").get<std::uint64_t>()!=pid,"Self reported disconnected");
        }
        p.close(); run.stop();
    }
    // Both members may disconnect at nearly the same time. The room must
    // be removed once, and a third client must never inherit stale membership.
    {
        RunningServer simultaneous;
        boost::asio::io_context simultaneousIo;
        TcpConnection first(simultaneousIo);
        TcpConnection second(simultaneousIo);
        TcpConnection observer(simultaneousIo);

        first.connect("127.0.0.1", simultaneous.port());
        second.connect("127.0.0.1", simultaneous.port());
        observer.connect("127.0.0.1", simultaneous.port());

        connectPlayer(first, "SimultaneousA", 1);
        connectPlayer(second, "SimultaneousB", 2);
        connectPlayer(observer, "Observer", 3);

        const auto oldRoom = createRoom(first, 10);
        joinRoom(second, oldRoom, 20);

        std::barrier disconnectGate(3);
        std::thread closeFirst([&] {
            disconnectGate.arrive_and_wait();
            first.close();
        });
        std::thread closeSecond([&] {
            disconnectGate.arrive_and_wait();
            second.close();
        });

        disconnectGate.arrive_and_wait();
        closeFirst.join();
        closeSecond.join();

        auto joinOldRoom = request(MessageType::JOIN_ROOM, 30);
        joinOldRoom.payload = {{"room_id", oldRoom}};
        observer.sendMessage(joinOldRoom);

        Message joinResult;
        bool gotJoinResult = false;
        bool gotDisconnectNotice = false;

        while (!gotJoinResult ||
               (joinResult.type == MessageType::ROOM_JOINED &&
                !gotDisconnectNotice)) {
            const auto message =
                receiveSkippingJoin(observer, std::chrono::seconds(3));

            if (message.requestId == 30 &&
                (message.type == MessageType::ROOM_JOINED ||
                 message.type == MessageType::ERROR_MESSAGE)) {
                require(!gotJoinResult,
                        "Duplicate join response after simultaneous disconnect");
                joinResult = message;
                gotJoinResult = true;
            }
            else if (message.type == MessageType::PLAYER_DISCONNECTED) {
                require(!gotDisconnectNotice,
                        "Duplicate cleanup notice after simultaneous disconnect");
                gotDisconnectNotice = true;
            }
            else {
                throw std::runtime_error(
                    "Unexpected message after simultaneous disconnect");
            }
        }

        if (joinResult.type == MessageType::ROOM_JOINED) {
            require(gotDisconnectNotice,
                    "Joined observer did not receive room cleanup notice");
        }
        else {
            require(joinResult.type == MessageType::ERROR_MESSAGE &&
                        !gotDisconnectNotice,
                    "Stale room membership remained after simultaneous disconnect");
        }

        const auto replacementRoom = createRoom(observer, 40);
        require(replacementRoom != 0 && replacementRoom != oldRoom,
                "Server did not recover after simultaneous disconnects");

        observer.close();
        simultaneous.stop();
    }

    std::cout<<"Disconnect integration passed\n"; return 0;
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
