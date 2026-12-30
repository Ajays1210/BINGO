#ifndef BINGO_TCP_SERVER_H
#define BINGO_TCP_SERVER_H

#include "bingo/protocol/Message.h"
#include "bingo/server/Game.h"
#include "bingo/server/Lobby.h"
#include "bingo/server/LobbyProtocolAdapter.h"
#include "bingo/server/Room.h"
#include "bingo/server/ServerConfig.h"

#include <boost/asio.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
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

        ServerConfig config;
        boost::asio::io_context& ioContext;
        boost::asio::ip::tcp::acceptor acceptor;
        boost::asio::steady_timer maintenanceTimer;
        boost::asio::steady_timer acceptRetryTimer;
        // Zero while accepting works; grows while it keeps failing.
        std::chrono::milliseconds acceptRetryDelay{0};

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
            std::string resumeToken;
            bool resumedSession = false;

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

        // Protects the player/session registries.
        std::mutex playersMutex;

        // Protects lobby and the rooms in it.
        std::mutex roomMembershipMutex;

        struct LockedRoom {
            std::uint64_t id = 0;
            std::shared_ptr<Room> state;
            // Declared last so that it unlocks before state is released.
            std::unique_lock<std::mutex> lock;
        };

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
        void expireDisconnectedPlayers();
        void restoreResumedSession(std::uint64_t playerId);

        std::unordered_map<
            std::uint64_t,
            std::weak_ptr<ClientContext>
        > playerContexts;

        std::unordered_map<std::uint64_t, std::string> players;
        std::unordered_set<std::uint64_t> disconnectedPlayers;
        // Room closures that happened while the player was offline.
        std::unordered_map<std::uint64_t, bingo::protocol::Message>
            missedRoomClosures;

        struct DisconnectedPlayer {
            std::uint64_t playerId = 0;
            std::chrono::steady_clock::time_point expiresAt;
        };
        std::unordered_map<std::string, DisconnectedPlayer> resumeTokens;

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
            const std::shared_ptr<ClientContext>& context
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
        static constexpr std::size_t MAX_CONNECTIONS =
            ServerConfig::DEFAULT_MAX_CONNECTIONS;

        TcpServer(
            boost::asio::io_context& ioContext,
            std::uint16_t port
        );
        TcpServer(
            boost::asio::io_context& ioContext,
            ServerConfig config
        );

        std::uint16_t getPort() const;
        // Call before run(); all timeout values must be positive.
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
