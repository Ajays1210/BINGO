
#ifndef BINGO_TCP_SERVER_H
#define BINGO_TCP_SERVER_H

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/RoomManager.h"

#include <boost/asio.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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
        // steady_clock ticks of the last request, for the idle timeout.
        std::atomic<std::chrono::steady_clock::rep> lastActive{0};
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

        // Protects playerRooms, games, rematchRequests and roomSync as one
        // state group. While held, RoomManager methods may acquire
        // RoomManager::roomsMutex; preserve this order.
        std::mutex roomMembershipMutex;

        struct RoomSync {
            // Keeps one room's state changes and the messages that announce
            // them in the same order. Acquire before roomMembershipMutex.
            std::mutex mutex;
            // Set while a turn is running; guarded by roomMembershipMutex.
            std::optional<std::chrono::steady_clock::time_point>
                turnDeadline;
        };

        struct LockedRoom {
            std::uint64_t id = 0;
            std::shared_ptr<RoomSync> sync;
            // Declared last so that it unlocks before sync is released.
            std::unique_lock<std::mutex> lock;
        };

        std::unordered_map<std::uint64_t, std::shared_ptr<RoomSync>>
            roomSync;

        std::chrono::milliseconds turnTimeout{std::chrono::seconds(60)};
        std::chrono::milliseconds idleTimeout{std::chrono::minutes(10)};
        std::chrono::milliseconds waitingTimeout{std::chrono::minutes(30)};

        // Locks the player's room; id is 0 if the player is not in one.
        LockedRoom lockRoomOf(std::uint64_t playerId);
        // The caller must hold the room's mutex.
        void restartTurnClock(const LockedRoom& room, bool running);
        void runTimers();
        void skipExpiredTurns();
        void closeIdleClients();
        void publishMove(
            const LockedRoom& room,
            std::uint64_t callerId,
            int calledNumber,
            std::uint64_t requestId,
            std::uint64_t nextTurnId
        );
        void sendError(
            std::uint64_t playerId,
            std::uint64_t requestId,
            const std::string& text
        );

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

        bingo::protocol::Message makeGameStart(
            const Room& room,
            std::uint64_t recipientId,
            const Game::Board& board,
            std::uint64_t currentPlayerId
        ) const;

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

        // Takes the player (and any opponent) out of their room and tells the
        // opponent why. Returns false if the player was not in a room.
        bool releaseRoom(
            std::uint64_t playerId,
            const std::string& playerName,
            const std::string& reason
        );

    public:
        // Each connection has its own thread, so their number is capped.
        static constexpr std::size_t MAX_CONNECTIONS = 64;

        TcpServer(
            boost::asio::io_context& ioContext,
            std::uint16_t port,
            std::function<std::thread(std::function<void()>)>
                threadLauncher = {},
            std::function<void()> shutdownAction = {}
        );

        std::uint16_t getPort() const;
        // Call before run().
        void setTimeouts(
            std::chrono::milliseconds turn,
            std::chrono::milliseconds idle,
            std::chrono::milliseconds waiting = std::chrono::minutes(30)
        );

        void run();
        void stop();
    };

}

#endif
