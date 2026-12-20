
#ifndef BINGO_TCP_SERVER_H
#define BINGO_TCP_SERVER_H

#include "bingo/network/TcpConnection.h"
#include "bingo/server/Game.h"
#include "bingo/server/RoomManager.h"

#include <boost/asio.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bingo::server {

    struct ClientSession {
        std::shared_ptr<bingo::network::TcpConnection> connection;
        std::mutex sendMutex;
    };

    class TcpServer {
    private:
        boost::asio::ip::tcp::acceptor acceptor;

        std::atomic<std::uint64_t> nextPlayerId{1};

        // Controls server shutdown.
        std::atomic<bool> stopping{false};

        // Tracks client handler threads and their completion status.
        struct ClientThread {
            std::thread thread;
            std::shared_ptr<std::atomic<bool>> finished;
        };

        std::mutex clientThreadsMutex;
        std::vector<ClientThread> clientThreads;

        // Tracks every accepted connection, including clients that have not
        // completed the CONNECT handshake yet.
        std::mutex activeConnectionsMutex;
        std::unordered_set<
            std::shared_ptr<bingo::network::TcpConnection>
        > activeConnections;

        std::mutex playersMutex;
        std::mutex roomMembershipMutex;
        std::mutex outputMutex;

        std::unordered_map<std::uint64_t, std::string> players;
        std::unordered_map<std::uint64_t, std::uint64_t> playerRooms;

        std::unordered_map<
            std::uint64_t,
            std::shared_ptr<ClientSession>
        > clientSessions;

        RoomManager roomManager;

        // One Game object for each active game room.
        std::unordered_map<
            std::uint64_t,
            std::shared_ptr<Game>
        > games;

        // Tracks players who have requested a rematch in each room.
        std::unordered_map<
            std::uint64_t,
            std::unordered_set<std::uint64_t>
        > rematchRequests;

        bool sendToPlayer(
            std::uint64_t playerId,
            const bingo::protocol::Message& message
        );

        void handleClient(
            std::shared_ptr<bingo::network::TcpConnection> client
        );

    public:
        TcpServer(
            boost::asio::io_context& ioContext,
            std::uint16_t port
        );

        void run();
        void stop();
    };

}

#endif
