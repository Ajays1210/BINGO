#include "ClientReceiver.h"
#include "bingo/protocol/Payloads.h"
#include "TerminalRendering.h"
#include "bingo/platform/TerminalInput.h"

#include <boost/asio.hpp>

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <utility>

class ClientReceiveLoop
    : public std::enable_shared_from_this<ClientReceiveLoop> {

private:
    std::shared_ptr<bingo::network::TcpConnection> connection;
    std::shared_ptr<ClientMessageQueue> state;

    void fail(const char* errorMessage, bool report) noexcept {
        if (report) {
            try {
                std::lock_guard<std::mutex> outputLock(
                    bingo::platform::TerminalInput::outputMutex()
                );

                std::cerr << "\nConnection receiver stopped: "
                          << (errorMessage ? errorMessage : "unknown error")
                          << '\n';
            }
            catch (...) {
            }
        }

        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->stop();
        }

        state->condition.notify_all();
    }

    // Only the receive loop writes these fields, so it may read them unlocked.
    std::string nameOf(std::uint64_t playerId) const {
        const auto it = state->playerNames.find(playerId);
        return it != state->playerNames.end()
            ? it->second
            : "Player " + std::to_string(playerId);
    }

    void scheduleNext() {
        try {
            {
                std::lock_guard<std::mutex> lock(state->mutex);

                if (state->isStopped()) {
                    return;
                }
            }

            auto self = shared_from_this();

            connection->asyncReceiveMessage(
                [self](
                    const boost::system::error_code& error,
                    bingo::protocol::Message message
                ) mutable {

                    if (error) {
                        const bool report =
                            error != boost::asio::error::operation_aborted;

                        if (report) {
                            try {
                                const auto text = error.message();
                                self->fail(text.c_str(), true);
                            }
                            catch (...) {
                                self->fail("receive failed", true);
                            }
                        }
                        else {
                            self->fail(nullptr, false);
                        }

                        return;
                    }

                    self->processMessage(std::move(message));
                    self->scheduleNext();
                }
            );
        }
        catch (const std::exception& exception) {
            fail(exception.what(), true);
        }
        catch (...) {
            fail("failed to schedule asynchronous receive", true);
        }
    }

    void processMessage(bingo::protocol::Message message) {
        auto& messageQueue = *state;

        try {
            if (message.requestId == 0) {

                if (message.type ==
    bingo::protocol::MessageType::PLAYER_JOINED) {

                    const auto notification =
                        bingo::protocol::PlayerJoinedNotification::fromJson(
                            message.payload
                        );

                    if (!notification) {
                        throw std::runtime_error(
                            "Invalid PLAYER_JOINED payload"
                        );
                    }

                    const std::string& playerName = notification->playerName;
                    const bool isSelf = notification->isSelf;

                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);

                        messageQueue.terminalNotifications.push_back(
                            isSelf
                                ? "You joined the room. "
                                  "Wait for the other player or mark yourself Ready."
                                : playerName + " joined your room. "
                                  "Mark yourself Ready to start."
                        );
                    }

                    messageQueue.condition.notify_all();
    }

                else if (message.type ==
                         bingo::protocol::MessageType::ROOM_JOINED &&
                         message.requestId == 0) {
                    const auto summary =
                        bingo::protocol::RoomSummaryResponse::fromJson(
                            message.payload
                        );
                    if (!summary) {
                        throw std::runtime_error("Invalid restored ROOM_JOINED payload");
                    }
                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);
                        messageQueue.currentRoomId = summary->roomId;
                        messageQueue.resumedRoom = true;
                        messageQueue.setPhase(ClientPhase::InRoom);
                    }
                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                    bingo::protocol::MessageType::PLAYER_READY) {

                    const auto notification =
                        bingo::protocol::PlayerReadyNotification::fromJson(
                            message.payload
                        );

                    if (!notification) {
                        throw std::runtime_error(
                            "Invalid PLAYER_READY payload"
                        );
                    }

                    const std::string& playerName = notification->playerName;

                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);

                        messageQueue.terminalNotifications.push_back(
                            "Player " + playerName + " is ready!"
                        );
                    }

                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::GAME_START) {

                    const auto gameStart =
                        bingo::protocol::GameStartNotification::fromJson(
                            message.payload
                        );
                    if (!gameStart) {
                        throw std::runtime_error("Invalid GAME_START payload");
                    }

                    const std::uint64_t currentPlayerId =
                        gameStart->currentPlayerId;
                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);
                        if (gameStart->roomId) {
                            messageQueue.currentRoomId = *gameStart->roomId;
                        }
                    }

                    {
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout
                            << "\n=====================================\n";

                        std::cout
                            << "          BINGO GAME STARTED!\n";

                        std::cout
                            << "=====================================\n";

                        const std::uint64_t yourPlayerId =
                            gameStart->playerId;

                        {
                            std::lock_guard<std::mutex> lock(
                                messageQueue.mutex
                            );

                            messageQueue.ownPlayerId = yourPlayerId;
                            messageQueue.playerNames.clear();

                            for (const auto& player : gameStart->players) {
                                messageQueue.playerNames[player.playerId] =
                                    player.playerName;
                            }
                        }

                        for (const auto& [id, name] :
                             messageQueue.playerNames) {
                            if (id != yourPlayerId) {
                                std::cout << "\nYou are playing against "
                                          << name << ".\n";
                            }
                        }

                        if (yourPlayerId == currentPlayerId) {
                            std::cout << "You get the first turn!\n";
                        }
                        else {
                            std::cout << nameOf(currentPlayerId)
                                      << " gets the first turn.\n";
                        }

                        if (gameStart->turnSeconds) {
                            std::cout << "Each turn lasts "
                                      << *gameStart->turnSeconds
                                      << " seconds.\n";
                        }

                        displayBoard(
                            gameStart->boardJson(),
                            nlohmann::json::array()
                        );

                        std::cout << "\nYour board is ready!\n";

                        std::cout
                            << "=====================================\n";

                        std::cout.flush();
                    }

                    // Enable game input only after the complete screen is printed.
                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.currentPlayerId = currentPlayerId;

                        messageQueue.startGame();

                        ++messageQueue.stateVersion;
                    }

                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::TURN_SKIPPED) {

                    const auto notification =
                        bingo::protocol::TurnSkippedNotification::fromJson(
                            message.payload
                        );
                    if (!notification) {
                        throw std::runtime_error("Invalid TURN_SKIPPED payload");
                    }
                    const auto next = notification->nextPlayerId;

                    {
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout << "\nTime ran out. "
                                  << (next == messageQueue.ownPlayerId
                                          ? std::string("Your turn.")
                                          : nameOf(next) + "'s turn.")
                                  << std::endl;
                    }

                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);

                        messageQueue.currentPlayerId = next;
                        ++messageQueue.stateVersion;
                    }

                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::GAME_STATE) {

                    const auto gameState =
                        bingo::protocol::GameStateNotification::fromJson(
                            message.payload
                        );
                    if (!gameState) {
                        throw std::runtime_error("Invalid GAME_STATE payload");
                    }

                    const std::uint64_t callerPlayerId =
                        gameState->callerPlayerId;
                    const int calledNumber = gameState->calledNumber;
                    const std::uint64_t nextPlayerId =
                        gameState->nextPlayerId;
                    const std::size_t completedLines =
                        gameState->completedLines;
                    const bool gameOver = gameState->gameOver;

                    // Print the complete game state before enabling the next turn.
                    {
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout
                            << "\n=====================================\n";

                        std::cout
                            << "          GAME STATE UPDATED\n";

                        std::cout
                            << "=====================================\n";

                        std::cout
                            << (callerPlayerId == messageQueue.ownPlayerId
                                    ? std::string("You")
                                    : nameOf(callerPlayerId))
                            << " called number "
                            << calledNumber << ".\n";

                        std::cout
                            << "Your completed lines: "
                            << std::min<std::size_t>(completedLines, 5) << " / 5\n";

                        displayBoard(
                            gameState->boardJson(),
                            gameState->historyJson()
                        );

                        if (!gameOver) {
                            std::cout
                                << (nextPlayerId == messageQueue.ownPlayerId
                                        ? std::string("Your turn.")
                                        : nameOf(nextPlayerId) + "'s turn.")
                                << '\n';
                        }

                        std::cout
                            << "=====================================\n";

                        std::cout.flush();
                    }

                    // Update shared state only after printing is complete.
                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.currentPlayerId = nextPlayerId;
                        messageQueue.setGameOverPendingNotification(gameOver);

                        ++messageQueue.stateVersion;
                    }

                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::GAME_OVER) {

                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        // Stop accepting game input immediately.
                        messageQueue.setPhase(ClientPhase::GameOverPendingNotification);

                        ++messageQueue.stateVersion;
                    }

                    const auto gameOver =
                        bingo::protocol::GameOverNotification::fromJson(
                            message.payload
                        );
                    if (!gameOver) {
                        throw std::runtime_error("Invalid GAME_OVER payload");
                    }
                    const bool tie = gameOver->tie;

                    {
                        // Print the complete GAME OVER screen first.
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout
                            << "\n=====================================\n";

                        std::cout
                            << "              GAME OVER\n";

                        std::cout
                            << "=====================================\n";

                        if (tie) {
                            std::cout
                                << "The game ended in a TIE!\n";
                        }
                        else if (gameOver->winnerId) {
                            const std::uint64_t winnerId =
                                *gameOver->winnerId;

                            if (winnerId == messageQueue.ownPlayerId) {
                                std::cout << "Congratulations, you win!\n";
                            }
                            else {
                                std::cout << nameOf(winnerId)
                                          << " wins. You lose.\n";
                            }
                        }

                        std::cout
                            << "=====================================\n";

                        std::cout.flush();
                    }

                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        // Notify the main thread only after printing is complete.
                        messageQueue.setGameOverNotificationReceived();
                    }

                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::PLAYER_CONNECTION_LOST) {
                    const auto notification =
                        bingo::protocol::PlayerDisconnectedNotification::fromJson(
                            message.payload
                        );
                    if (!notification) {
                        throw std::runtime_error("Invalid PLAYER_CONNECTION_LOST payload");
                    }
                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);
                        messageQueue.terminalNotifications.push_back(
                            messageQueue.connectionNotice(
                                notification->playerName.value_or("Your opponent"), false));
                    }
                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::PLAYER_RECONNECTED) {
                    const auto notification =
                        bingo::protocol::PlayerJoinedNotification::fromJson(
                            message.payload
                        );
                    if (!notification) {
                        throw std::runtime_error("Invalid PLAYER_RECONNECTED payload");
                    }
                    {
                        std::lock_guard<std::mutex> lock(messageQueue.mutex);
                        messageQueue.terminalNotifications.push_back(
                            messageQueue.connectionNotice(
                                notification->playerName, true));
                    }
                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::PLAYER_DISCONNECTED) {

                    // Step 1: Print the complete disconnection screen first.
                    {
                        std::lock_guard<std::mutex> outputLock(
                            bingo::platform::TerminalInput::outputMutex()
                        );

                        std::cout
                            << "\n=====================================\n";

                        std::cout
                            << "           OPPONENT LEFT\n";

                        std::cout
                            << "=====================================\n";

                        const auto disconnected =
                            bingo::protocol::PlayerDisconnectedNotification::
                                fromJson(message.payload);
                        if (!disconnected) {
                            throw std::runtime_error(
                                "Invalid PLAYER_DISCONNECTED payload"
                            );
                        }

                        if (disconnected->message) {
                            std::cout << *disconnected->message << '\n';
                        }
                        else {
                            std::cout
                                << "The other player disconnected.\n";
                        }

                        std::cout
                            << "The game session has ended.\n";

                        std::cout
                            << "=====================================\n";

                        std::cout.flush();
                    }

                    // Step 2: Update shared state after printing is complete.
                    {
                        std::lock_guard<std::mutex> lock(
                            messageQueue.mutex
                        );

                        messageQueue.setPhase(ClientPhase::OpponentDisconnected);

                        ++messageQueue.stateVersion;
                    }

                    // Step 3: Wake up the main thread.
                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::REMATCH) {

                    const auto rematch =
                        bingo::protocol::RematchNotification::fromJson(
                            message.payload
                        );
                    if (!rematch) {
                        throw std::runtime_error("Invalid REMATCH payload");
                    }
                    const std::string& status = rematch->status;

                    if (status == "waiting") {
                        {
                            std::lock_guard<std::mutex> lock(
                                messageQueue.mutex
                            );

                            messageQueue.terminalNotifications.push_back(
                                "A rematch has been requested!"
                            );
                        }

                        messageQueue.condition.notify_all();
                    }
                }

                return;
            }

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                messageQueue.messages.push_back(std::move(message));
            }

            messageQueue.condition.notify_all();
        }
        catch (const std::exception& exception) {
            fail(exception.what(), true);
        }
    }

public:
    ClientReceiveLoop(
        std::shared_ptr<bingo::network::TcpConnection> connectionValue,
        std::shared_ptr<ClientMessageQueue> queueValue
    )
        : connection(std::move(connectionValue)),
          state(std::move(queueValue)) {
    }

    void start() {
        scheduleNext();
    }
};

std::shared_ptr<ClientReceiveLoop> makeClientReceiveLoop(
    std::shared_ptr<bingo::network::TcpConnection> connection,
    std::shared_ptr<ClientMessageQueue> state
) {
    return std::make_shared<ClientReceiveLoop>(
        std::move(connection),
        std::move(state)
    );
}

void startClientReceiveLoop(
    const std::shared_ptr<ClientReceiveLoop>& receiveLoop
) {
    receiveLoop->start();
}
