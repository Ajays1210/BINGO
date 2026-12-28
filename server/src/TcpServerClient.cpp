#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

namespace bingo::server {

void TcpServer::handleClient(
    std::shared_ptr<bingo::network::TcpConnection> client
) {
    auto context = std::make_shared<ClientContext>(ioContext, client);
    clientContexts.emplace(client, context);

    context->handshakeTimer.expires_after(std::chrono::seconds(5));
    context->handshakeTimer.async_wait(
        [this, context](const boost::system::error_code& error) {
            if (!error && !context->authenticated) {
                closeClient(context, "CONNECT handshake timed out");
            }
        }
    );

    readClientMessage(context);
}

void TcpServer::readClientMessage(
    const std::shared_ptr<ClientContext>& context
) {
    if (!context || context->cleanedUp || stopping.load()) {
        return;
    }

    context->connection->asyncReceiveMessage(
        [this, context](
            const boost::system::error_code& error,
            bingo::protocol::Message message
        ) {
            if (context->cleanedUp) {
                return;
            }

            if (error) {
                closeClient(
                    context,
                    context->authenticated
                        ? "connection closed: " + error.message()
                        : "connection closed before CONNECT: " +
                              error.message()
                );
                return;
            }

            if (!context->authenticated) {
                try {
                    handleConnect(context, std::move(message));
                }
                catch (const std::exception& exception) {
                    closeClient(context, exception.what());
                }
                return;
            }

            const auto now =
                std::chrono::steady_clock::now().time_since_epoch().count();

            {
                std::lock_guard<std::mutex> lock(playersMutex);
                const auto it = clientSessions.find(context->playerId);
                if (it != clientSessions.end()) {
                    it->second->lastActive.store(now);
                }
            }

            try {
                processClientRequest(
                    context->playerId,
                    context->playerName,
                    message
                );
                readClientMessage(context);
            }
            catch (const std::exception& exception) {
                closeClient(context, exception.what());
            }
        }
    );
}

void TcpServer::handleConnect(
    const std::shared_ptr<ClientContext>& context,
    bingo::protocol::Message request
) {
    if (request.type != bingo::protocol::MessageType::CONNECT) {
        throw std::runtime_error("Expected CONNECT message");
    }

    if (request.requestId == 0) {
        throw std::runtime_error("CONNECT request ID cannot be zero");
    }

    const auto connectRequest =
        bingo::protocol::ConnectRequest::fromJson(request.payload);

    if (!connectRequest) {
        throw std::runtime_error("Invalid player name");
    }

    const std::string playerName = connectRequest->playerName;

    if (playerName.empty()) {
        throw std::runtime_error("Player name cannot be empty");
    }

    if (playerName.size() >
        bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
        throw std::runtime_error("Player name exceeds maximum length");
    }

    for (const char character : playerName) {
        if (character < ' ' || character > '~') {
            throw std::runtime_error(
                "Player name contains unsupported characters"
            );
        }
    }

    if (stopping.load()) {
        throw std::runtime_error("Server is shutting down");
    }

    const std::uint64_t playerId = nextPlayerId.fetch_add(1);
    auto session = std::make_shared<ClientSession>();
    session->connection = context->connection;
    session->lastActive.store(
        std::chrono::steady_clock::now().time_since_epoch().count()
    );

    std::size_t connectedPlayers = 0;
    {
        std::lock_guard<std::mutex> lock(playersMutex);
        if (stopping.load()) {
            throw std::runtime_error("Server is shutting down");
        }

        players.emplace(playerId, playerName);
        clientSessions.emplace(playerId, session);
        playerContexts.emplace(playerId, context);
        connectedPlayers = players.size();
    }

    context->playerId = playerId;
    context->playerName = playerName;
    context->authenticated = true;

    boost::system::error_code ignored;
    context->handshakeTimer.cancel(ignored);

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "\nPlayer connected!\n"
                  << "Player ID: " << playerId << '\n'
                  << "Player name: " << playerName << '\n'
                  << "Connected players: " << connectedPlayers << '\n';
    }

    bingo::protocol::Message response;
    response.type = bingo::protocol::MessageType::CONNECTED;
    response.requestId = request.requestId;
    response.payload = bingo::protocol::ConnectedResponse{
        playerId,
        playerName
    }.toJson();
    response.payload["status"] = "success";
    response.payload["message"] = "Connected to BINGO Server";

    context->connection->asyncSendMessage(
        response,
        [this, context](const boost::system::error_code& error) {
            if (error) {
                closeClient(
                    context,
                    "failed to send CONNECTED response: " + error.message()
                );
                return;
            }

            {
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cout << "CONNECTED response sent to Player "
                          << context->playerId << ".\n";
            }

            readClientMessage(context);
        }
    );
}

void TcpServer::closeClient(
    const std::shared_ptr<ClientContext>& context,
    const std::string& reason
) {
    if (!context || context->cleanedUp) {
        return;
    }

    context->cleanedUp = true;

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        if (context->playerId != 0) {
            std::cout << "\nPlayer " << context->playerId
                      << " disconnected.\n";
        }
        else {
            std::cout << "\nClient connection rejected or closed.\n";
        }
        std::cout << "Reason: " << reason << '\n';
    }

    cleanupClient(context);
}

} // namespace bingo::server
