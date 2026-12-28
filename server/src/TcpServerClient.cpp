#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/logging/Logger.h"
#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <random>
#include <sstream>
#include <iomanip>
#include <mutex>
#include <stdexcept>
#include <string>

namespace bingo::server {
namespace {

std::string createResumeToken() {
    std::random_device random;
    std::ostringstream token;
    token << std::hex << std::setfill('0');
    for (int i = 0; i < 8; ++i) {
        token << std::setw(8) << random();
    }
    return token.str();
}

} // namespace


void TcpServer::handleClient(
    std::shared_ptr<bingo::network::TcpConnection> client
) {
    auto context = std::make_shared<ClientContext>(ioContext, client);
    clientContexts.emplace(client, context);

    context->handshakeTimer.expires_after(config.handshakeTimeout);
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

    std::uint64_t playerId = 0;
    std::string resumeToken;
    bool resumed = false;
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

        if (connectRequest->resumeToken) {
            const auto tokenIt = resumeTokens.find(*connectRequest->resumeToken);
            if (tokenIt == resumeTokens.end() ||
                tokenIt->second.expiresAt <= std::chrono::steady_clock::now()) {
                throw std::runtime_error("Resume token is invalid or expired");
            }
            playerId = tokenIt->second.playerId;
            const auto playerIt = players.find(playerId);
            if (playerIt == players.end() || playerIt->second != playerName ||
                clientSessions.count(playerId) != 0) {
                throw std::runtime_error("Player session cannot be resumed");
            }
            resumeTokens.erase(tokenIt);
            resumed = true;
        } else {
            playerId = nextPlayerId.fetch_add(1);
            players.emplace(playerId, playerName);
        }

        do {
            resumeToken = createResumeToken();
        } while (resumeTokens.count(resumeToken) != 0);
        clientSessions[playerId] = session;
        playerContexts[playerId] = context;
        resumeTokens.emplace(resumeToken, DisconnectedPlayer{
            playerId, std::chrono::steady_clock::time_point::max()
        });
        connectedPlayers = clientSessions.size();
    }

    context->playerId = playerId;
    context->playerName = playerName;
    context->resumeToken = resumeToken;
    context->authenticated = true;

    context->handshakeTimer.cancel();

    bingo::logging::Logger::info(
        "Player connected: id=", playerId,
        ", name=", playerName,
        ", connected_players=", connectedPlayers
    );

    bingo::protocol::Message response;
    response.type = bingo::protocol::MessageType::CONNECTED;
    response.requestId = request.requestId;
    response.payload = bingo::protocol::ConnectedResponse{
        playerId,
        playerName,
        "success",
        resumed ? "Reconnected to your previous BINGO session"
                : "Connected to BINGO Server",
        resumeToken,
        resumed
    }.toJson();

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

            bingo::logging::Logger::info(
                "CONNECTED response sent to player ", context->playerId
            );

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

    if (context->playerId != 0) {
        bingo::logging::Logger::info(
            "Player ", context->playerId, " disconnected: ", reason
        );
    }
    else {
        bingo::logging::Logger::warning(
            "Unauthenticated client connection closed: ", reason
        );
    }

    cleanupClient(context);
}

} // namespace bingo::server
