#ifndef BINGO_TCP_SERVER_H
#define BINGO_TCP_SERVER_H

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Lobby.h"
#include "bingo/server/Room.h"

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

        boost::asio::io_context& ioContext;
        boost::asio::ip::tcp::acceptor acceptor;
        boost::asio::steady_timer maintenanceTimer;
        ShutdownHook shutdownHook;

        // Serializes shutdown owners and records whether socket interruption
        // completed. A recursive call by the current owner is a no-op; other
        // callers wait for the owner and retry after a failed attempt.
        std::mutex shutdownMutex;
        ShutdownState shutdownState = ShutdownState::NotStarted;

        // Allocated with fetch_add so concurrent CONNECT handshakes get
        // distinct IDs without a registry lock.
        std::atomic<std::uint64_t> nextPlayerId{1};

        // Set before acceptor closure; send and registration paths consult it.
        std::atomic<bool> stopping{false};


        struct ClientContext {
            std::shared_ptr<bingo::network::TcpConnection> connection;
            boost::asio::steady_timer handshakeTimer;
            std::uint64_t playerId = 0;
            std::string playerName;
            bool authenticated = false;
            bool cleanedUp = false;

            ClientContext(
                boost::asio::io_context& context,
                std::shared_ptr<bingo::network::TcpConnection> socket
            )
                : connection(std::move(socket)),
                  handshakeTimer(context) {}
        };

        std::unordered_map<
            std::shared_ptr<bingo::network::TcpConnection>,
            std::shared_ptr<ClientContext>
        > clientContexts;

        // Tracks accepted sockets from accept through final handler cleanup.
        // Snapshot this set under lock and close connections after unlocking.
        std::mutex activeConnectionsMutex;
        std::unordered_set<
            std::shared_ptr<bingo::network::TcpConnection>
        > activeConnections;

        // players and clientSessions are protected together. Release this
        // mutex before acquiring a session's sendMutex.
        std::mutex playersMutex;

        // Protects lobby and the rooms in it.
        std::mutex roomMembershipMutex;

        struct LockedRoom {
            std::uint64_t id = 0;
            std::shared_ptr<Room> state;
            // Declared last so that it unlocks before state is released.
            std::unique_lock<std::mutex> lock;
        };

        std::chrono::milliseconds turnTimeout{std::chrono::seconds(60)};
        std::chrono::milliseconds idleTimeout{std::chrono::minutes(10)};
        std::chrono::milliseconds waitingTimeout{std::chrono::minutes(30)};

        // Room lock must be acquired before roomMembershipMutex. Both helpers
        // revalidate the room after acquiring its lock.
        LockedRoom lockRoomOf(std::uint64_t playerId);
        LockedRoom lockRoomById(std::uint64_t roomId);
        // The caller must hold the room's mutex.
        void restartTurnClock(const LockedRoom& room, bool running);
        void scheduleMaintenance();
        void acceptNext();
        void handleClient(std::shared_ptr<bingo::network::TcpConnection> client);
        void readClientMessage(
            const std::shared_ptr<struct ClientContext>& context
        );
        void handleConnect(
            const std::shared_ptr<struct ClientContext>& context,
            bingo::protocol::Message request
        );
        void closeClient(
            const std::shared_ptr<struct ClientContext>& context,
            const std::string& reason
        );
        void skipExpiredTurns();
        void closeIdleClients();
        // Protects console output only; do not nest it with registry locks.
        std::mutex outputMutex;

        std::unordered_map<
            std::uint64_t,
            std::weak_ptr<ClientContext>
        > playerContexts;

        std::unordered_map<std::uint64_t, std::string> players;

        std::unordered_map<
            std::uint64_t,
            std::shared_ptr<ClientSession>
        > clientSessions;

        Lobby lobby;

        bool sendToPlayer(
            std::uint64_t playerId,
            const bingo::protocol::Message& message
        );

        void processClientRequest(
            std::uint64_t playerId,
            const std::string& playerName,
            const bingo::protocol::Message& request
        );

        void handleLobbyRequest(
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


        // Takes the player (and any opponent) out of their room and tells the
        // opponent why. Returns false if the player was not in a room.
        bool releaseRoom(
            std::uint64_t playerId,
            const std::string& playerName,
            const std::string& reason
        );

    public:
        // Connections are serviced concurrently by one Asio event loop.
        static constexpr std::size_t MAX_CONNECTIONS = 64;

        TcpServer(
            boost::asio::io_context& ioContext,
            std::uint16_t port,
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
