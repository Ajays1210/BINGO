#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"

#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>

namespace bingo::server {

bool TcpServer::sendToPlayer(
    std::uint64_t playerId,
    const bingo::protocol::Message& message
) {
    std::shared_ptr<ClientSession> session;

    {
        std::lock_guard<std::mutex> lock(playersMutex);

        const auto it = clientSessions.find(playerId);

        if (it == clientSessions.end()) {
            return false;
        }

        session = it->second;
    }

    try {
        std::lock_guard<std::mutex> lock(session->sendMutex);

        // Do not send messages while the server is shutting down.
        if (stopping.load()) {
            return false;
        }

        session->connection->sendMessage(message);
        return true;
    }
    catch (const std::exception& exception) {
        std::lock_guard<std::mutex> lock(outputMutex);

        std::cerr << "Failed to send message to Player "
                  << playerId << ": "
                  << exception.what() << '\n';

        return false;
    }
}


} // namespace bingo::server
