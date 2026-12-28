#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"
#include "bingo/protocol/Payloads.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

namespace bingo::server {

void TcpServer::handleClient(
    std::shared_ptr<bingo::network::TcpConnection> client
) {
    std::uint64_t playerId = 0;
    std::string playerName;

    try {
        // Step 1: Receive CONNECT.
        const auto message = client->receiveMessage(
    std::chrono::seconds(5)
        );

        if (message.type != bingo::protocol::MessageType::CONNECT) {
            throw std::runtime_error("Expected CONNECT message");
        }

        if (message.requestId == 0) {
            throw std::runtime_error(
                "CONNECT request ID cannot be zero"
            );
        }

        const auto connectRequest =
            bingo::protocol::ConnectRequest::fromJson(message.payload);

        if (!connectRequest) {
            throw std::runtime_error("Invalid player name");
        }

        playerName = connectRequest->playerName;

        if (playerName.empty()) {
            throw std::runtime_error("Player name cannot be empty");
        }

        if (playerName.size() >
            bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
            throw std::runtime_error("Player name exceeds maximum length");
        }

        // Names are printed on the server's and the opponent's terminals, so
        // accept printable ASCII only (what the client lets a user type).
        for (const char character : playerName) {
            if (character < ' ' || character > '~') {
                throw std::runtime_error(
                    "Player name contains unsupported characters"
                );
            }
        }

        playerId = nextPlayerId.fetch_add(1);

        auto session = std::make_shared<ClientSession>();
        session->connection = client;
        session->lastActive.store(
            std::chrono::steady_clock::now().time_since_epoch().count()
        );

        std::size_t connectedPlayers;

        {
            std::lock_guard<std::mutex> lock(playersMutex);

            // Do not register a player after shutdown has started.
            if (stopping.load()) {
                throw std::runtime_error(
                    "Server is shutting down"
                );
            }

            players[playerId] = playerName;
            clientSessions[playerId] = session;

            connectedPlayers = players.size();
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);

            std::cout << "\nPlayer connected!\n";
            std::cout << "Player ID: " << playerId << '\n';
            std::cout << "Player name: " << playerName << '\n';
            std::cout << "Connected players: "
                      << connectedPlayers << '\n';
        }

        // Step 2: Send CONNECTED.
        bingo::protocol::Message response;

        response.type = bingo::protocol::MessageType::CONNECTED;
        response.requestId = message.requestId;

        response.payload = bingo::protocol::ConnectedResponse{
            playerId,
            playerName
        }.toJson();

        response.payload["status"] = "success";
        response.payload["message"] = "Connected to BINGO Server";

        if (!sendToPlayer(playerId, response)) {
            throw std::runtime_error(
                "Failed to send CONNECTED response"
            );
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);

            std::cout << "CONNECTED response sent to Player "
                      << playerId << ".\n";
        }

        // Step 3: Process requests until the client disconnects.
        while (true) {
            const auto request = client->receiveMessage();
            session->lastActive.store(
                std::chrono::steady_clock::now().time_since_epoch().count()
            );

            processClientRequest(playerId, playerName, request);
        }
    }
    catch (const std::exception& exception) {
        {
            std::lock_guard<std::mutex> lock(outputMutex);

            if (playerId != 0) {
                std::cout << "\nPlayer " << playerId
                          << " disconnected.\n";
            }
            else {
                std::cout << "\nClient connection rejected or closed.\n";
            }

            std::cout << "Reason: " << exception.what() << '\n';
        }
    }

    cleanupClient(playerId, playerName, client);
}

} // namespace bingo::server
