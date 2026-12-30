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
#include <optional>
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
    bool previousSessionActive = false;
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

        bool resumeCandidate = false;
        if (connectRequest->resumeToken) {
            const auto tokenIt = resumeTokens.find(*connectRequest->resumeToken);
            if (tokenIt != resumeTokens.end() &&
                tokenIt->second.expiresAt > std::chrono::steady_clock::now()) {
                playerId = tokenIt->second.playerId;
                const auto playerIt = players.find(playerId);
                if (playerIt == players.end() ||
                    playerIt->second != playerName) {
                    throw std::runtime_error("Player session cannot be resumed");
                }
                if (clientSessions.count(playerId) != 0) {
                    // A second client with the same saved token, or a drop
                    // not noticed yet. Keep the original session untouched.
                    previousSessionActive = true;
                } else {
                    resumeTokens.erase(tokenIt);
                    resumed = true;
                    resumeCandidate = true;
                }
            }
        }
        if (!resumeCandidate) {
            playerId = nextPlayerId.fetch_add(1);
            players.emplace(playerId, playerName);
        }
        disconnectedPlayers.erase(playerId);

        // No token in this case, so the client keeps the one it already saved.
        if (!previousSessionActive) {
            do {
                resumeToken = createResumeToken();
            } while (resumeTokens.count(resumeToken) != 0);
        }
        clientSessions[playerId] = session;
        playerContexts[playerId] = context;
        if (!resumeToken.empty()) {
            resumeTokens.emplace(resumeToken, DisconnectedPlayer{
                playerId, std::chrono::steady_clock::time_point::max()
            });
        }
        connectedPlayers = clientSessions.size();
    }

    context->playerId = playerId;
    context->playerName = playerName;
    context->resumeToken = resumeToken;
    context->resumedSession = resumed;
    context->authenticated = true;

    context->handshakeTimer.cancel();

    bingo::logging::Logger::info(
        "Player connected: id=", playerId,
        ", name=", playerName,
        ", connected_players=", connectedPlayers
    );

    // Only claim a restore when there is a room or game to send.
    const bool restored = resumed && lockRoomOf(playerId).id != 0;

    bingo::protocol::Message response;
    response.type = bingo::protocol::MessageType::CONNECTED;
    response.requestId = request.requestId;
    response.payload = bingo::protocol::ConnectedResponse{
        playerId,
        playerName,
        "success",
        restored ? "Reconnected to your previous BINGO session"
                : "Connected to BINGO Server",
        resumeToken.empty() ? std::nullopt
                            : std::optional<std::string>(resumeToken),
        restored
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

            if (context->resumedSession) {
                restoreResumedSession(context->playerId);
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

void TcpServer::restoreResumedSession(std::uint64_t playerId) {
    std::optional<bingo::protocol::Message> closure;
    {
        std::lock_guard<std::mutex> lock(playersMutex);
        const auto it = missedRoomClosures.find(playerId);
        if (it != missedRoomClosures.end()) {
            closure = std::move(it->second);
            missedRoomClosures.erase(it);
        }
    }
    if (closure) sendToPlayer(playerId, *closure);

    const LockedRoom room = lockRoomOf(playerId);
    if (room.id == 0) return;

    std::string playerName;
    {
        std::lock_guard<std::mutex> lock(playersMutex);
        const auto playerIt = players.find(playerId);
        if (playerIt == players.end()) return;
        playerName = playerIt->second;
    }

    if (!room.state->game) {
        bingo::protocol::Message joined;
        joined.type = bingo::protocol::MessageType::ROOM_JOINED;
        joined.payload = bingo::protocol::RoomSummaryResponse{
            room.id, room.state->getPlayerCount(), Room::MAX_PLAYERS,
            playerId, "success", "Reconnected to your previous room"
        }.toJson();
        sendToPlayer(playerId, joined);
    } else {
        const auto& game = *room.state->game;
        const auto* board = game.getBoard(playerId);
        if (board == nullptr) return;

        std::vector<bingo::protocol::PlayerIdentity> identities;
        for (const auto& player : room.state->getPlayers()) {
            identities.push_back({player.playerId, player.playerName});
        }
        std::vector<std::vector<int>> rows;
        for (const auto& row : *board) rows.emplace_back(row.begin(), row.end());
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(
            config.turnTimeout).count();

        bingo::protocol::Message start;
        start.type = bingo::protocol::MessageType::GAME_START;
        start.payload = bingo::protocol::GameStartNotification{
            playerId, game.getCurrentPlayerId(), std::move(identities),
            std::move(rows), seconds, room.id
        }.toJson();
        sendToPlayer(playerId, start);

        const auto& history = game.getNumberHistory();
        if (!history.empty()) {
            std::vector<std::vector<int>> stateBoard;
            for (const auto& row : *board) {
                stateBoard.emplace_back(row.begin(), row.end());
            }
            bingo::protocol::Message state;
            state.type = bingo::protocol::MessageType::GAME_STATE;
            state.payload = bingo::protocol::GameStateNotification{
                game.getLastCallerId(), history.back(), game.getCurrentPlayerId(),
                game.getCompletedLines(playerId), game.isGameOver(),
                std::move(stateBoard), history, room.id, playerId,
                game.isTie(), game.getWinnerId()
            }.toJson();
            sendToPlayer(playerId, state);
        }

        if (game.isGameOver()) {
            bingo::protocol::Message over;
            over.type = bingo::protocol::MessageType::GAME_OVER;
            over.payload = bingo::protocol::GameOverNotification{
                game.isTie(), game.getWinnerId(), room.id, true
            }.toJson();
            sendToPlayer(playerId, over);

            // The opponent may have asked while this player was away.
            std::optional<bingo::protocol::PlayerIdentity> requester;
            {
                std::lock_guard<std::mutex> lock(roomMembershipMutex);
                for (const auto& other : room.state->getPlayers()) {
                    if (other.playerId != playerId &&
                        room.state->rematchVotes.count(other.playerId) != 0) {
                        requester = {other.playerId, other.playerName};
                    }
                }
            }
            if (requester) {
                bingo::protocol::Message rematch;
                rematch.type = bingo::protocol::MessageType::REMATCH;
                rematch.payload = bingo::protocol::RematchNotification{
                    "waiting", std::nullopt, room.id,
                    requester->playerId, requester->playerName
                }.toJson();
                sendToPlayer(playerId, rematch);
            }
        }
    }

    if (room.state->game && !room.state->game->isGameOver()) {
        restartTurnClock(room, true);
    }

    for (const auto& other : room.state->getPlayers()) {
        if (other.playerId == 0 || other.playerId == playerId) continue;
        bingo::protocol::Message notice;
        notice.type = bingo::protocol::MessageType::PLAYER_RECONNECTED;
        notice.payload = bingo::protocol::PlayerJoinedNotification{
            playerName, false, room.id, playerId
        }.toJson();
        sendToPlayer(other.playerId, notice);

        bool otherOffline = false;
        {
            std::lock_guard<std::mutex> lock(playersMutex);
            otherOffline = disconnectedPlayers.count(other.playerId) != 0;
        }
        if (otherOffline) {
            bingo::protocol::Message lost;
            lost.type = bingo::protocol::MessageType::PLAYER_CONNECTION_LOST;
            lost.payload = bingo::protocol::PlayerDisconnectedNotification{
                other.playerName + " is still disconnected.",
                room.id, other.playerId, other.playerName
            }.toJson();
            sendToPlayer(playerId, lost);
        }
        break;
    }
}
} // namespace bingo::server
