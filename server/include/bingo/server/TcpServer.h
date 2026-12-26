
#ifndef BINGO_TCP_SERVER_H
#define BINGO_TCP_SERVER_H

#include "bingo/server/RoomManager.h"

#include <boost/asio.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bingo::server {

    class Game;

}

namespace bingo::network {
    class TcpConnection;
}

namespace bingo::protocol {
    struct Message;
}

namespace bingo::server {

    struct ClientSession {
        std::shared_ptr<bingo::network::TcpConnection> connection;
        // Serializes sendMessage and registered-session close operations.
        std::mutex sendMutex;
    };

    class TcpServer {
    private:
        using ClientThreadLauncher =
            std::function<std::thread(std::function<void()>)>;
        using ShutdownHook = std::function<void()>;

        enum class ShutdownState {
            NotStarted,
            InProgress,
            Failed,
            Complete
        };

        boost::asio::ip::tcp::acceptor acceptor;
        ClientThreadLauncher clientThreadLauncher;
        ShutdownHook shutdownHook;
        // Serializes acceptor operations with shutdown closure.
        mutable std::mutex acceptorMutex;

        // Serializes shutdown owners and records whether socket interruption
        // completed. A recursive call by the current owner is a no-op; other
        // callers wait for the owner and retry after a failed attempt.
        std::recursive_mutex shutdownMutex;
        ShutdownState shutdownState = ShutdownState::NotStarted;

        // Allocated with fetch_add so concurrent CONNECT handshakes get
        // distinct IDs without a registry lock.
        std::atomic<std::uint64_t> nextPlayerId{1};

        // Set before acceptor closure; send and registration paths consult it.
        std::atomic<bool> stopping{false};

        struct ClientThread {
            std::thread thread;
            std::shared_ptr<std::atomic<bool>> finished;
        };

        // Protects only the clientThreads container. Never join a thread while
        // holding this mutex; handlers may need server state during cleanup.
        std::mutex clientThreadsMutex;
        std::vector<ClientThread> clientThreads;

        // Tracks accepted sockets from accept through final handler cleanup.
        // Snapshot this set under lock and close connections after unlocking.
        std::mutex activeConnectionsMutex;
        std::unordered_set<
            std::shared_ptr<bingo::network::TcpConnection>
        > activeConnections;

        // players and clientSessions are protected together. Release this
        // mutex before acquiring a session's sendMutex.
        std::mutex playersMutex;

        // Protects playerRooms, games, and rematchRequests as one state group.
        // While held, RoomManager methods may acquire RoomManager::roomsMutex;
        // preserve this roomMembershipMutex -> roomsMutex order.
        std::mutex roomMembershipMutex;
        // Serialize each READY notification batch and its optional GAME_START
        // without holding roomMembershipMutex during network sends.
        std::mutex readyPublicationMutex;
        // Order each rematch request's state transition and message batch
        // against other rematch requests and disconnect cleanup.
        std::mutex rematchPublicationMutex;
        // Keep each serialized move mutation and its network publication batch
        // in the same order without holding roomMembershipMutex while sending.
        std::mutex movePublicationMutex;
        // A room remains here until both GAME_START sends complete. Move
        // handlers wait on this set without holding the mutex while asleep.
        std::condition_variable gameStartupCondition;
        std::unordered_set<std::uint64_t> gamesStarting;

        // Protects console output only; do not nest it with registry locks.
        std::mutex outputMutex;

        std::unordered_map<std::uint64_t, std::string> players;
        std::unordered_map<std::uint64_t, std::uint64_t> playerRooms;

        std::unordered_map<
            std::uint64_t,
            std::shared_ptr<ClientSession>
        > clientSessions;

        RoomManager roomManager;

        std::unordered_map<
            std::uint64_t,
            std::shared_ptr<Game>
        > games;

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

        void processClientRequest(
            std::uint64_t playerId,
            const std::string& playerName,
            const bingo::protocol::Message& request
        );

        void handleCreateRoom(
            std::uint64_t playerId,
            const std::string& playerName,
            bingo::protocol::Message& result
        );

        void handleJoinRoom(
            std::uint64_t playerId,
            const std::string& playerName,
            const bingo::protocol::Message& request,
            bingo::protocol::Message& result
        );

        void handlePlayerReady(
            std::uint64_t playerId,
            const std::string& playerName,
            const bingo::protocol::Message& request
        );

        void handleRematch(
            std::uint64_t playerId,
            const std::string& playerName,
            const bingo::protocol::Message& request
        );

        void handleMove(
            std::uint64_t playerId,
            const bingo::protocol::Message& request
        );

        void cleanupClient(
            std::uint64_t playerId,
            const std::string& playerName,
            const std::shared_ptr<bingo::network::TcpConnection>& client
        );

        bool forceShutdownNoThrow() noexcept;

    public:
        TcpServer(
            boost::asio::io_context& ioContext,
            std::uint16_t port,
            std::function<std::thread(std::function<void()>)>
                threadLauncher = {},
            std::function<void()> shutdownAction = {}
        );

        std::uint16_t getPort() const;

        void run();
        void stop();
    };

}

#endif
