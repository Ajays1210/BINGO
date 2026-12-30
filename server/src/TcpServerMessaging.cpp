#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/logging/Logger.h"
#include "bingo/protocol/Message.h"

#include <cstdint>
#include <memory>
#include <mutex>

namespace bingo::server {

bool TcpServer::sendToPlayer(
    std::uint64_t playerId,
    const bingo::protocol::Message& message
) {
    std::shared_ptr<ClientSession> session;
    std::weak_ptr<ClientContext> weakContext;

    {
        std::lock_guard<std::mutex> lock(playersMutex);
        const auto it = clientSessions.find(playerId);
        if (it == clientSessions.end() || stopping.load()) {
            if (!stopping.load() &&
                message.type ==
                    bingo::protocol::MessageType::PLAYER_DISCONNECTED &&
                disconnectedPlayers.count(playerId) != 0) {
                missedRoomClosures.insert_or_assign(playerId, message);
            }
            return false;
        }
        session = it->second;

        const auto contextIt = playerContexts.find(playerId);
        if (contextIt != playerContexts.end()) {
            weakContext = contextIt->second;
        }
    }

    session->connection->asyncSendMessage(
        message,
        [this, playerId, weakContext](
            const boost::system::error_code& error
        ) {
            if (!error) {
                return;
            }

            boost::asio::post(ioContext, [this, playerId, weakContext, error]() {
                if (const auto context = weakContext.lock()) {
                    closeClient(
                        context,
                        "failed to send message: " + error.message()
                    );
                }
                else {
                    bingo::logging::Logger::error(
                        "Failed to send message to player ",
                        playerId, ": ", error.message()
                    );
                }
            });
        }
    );

    return true;
}

} // namespace bingo::server
