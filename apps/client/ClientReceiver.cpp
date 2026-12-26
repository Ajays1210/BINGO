
#include "ClientReceiver.h"
#include "TerminalRendering.h"
#include "bingo/platform/TerminalInput.h"

#include <boost/asio.hpp>

#include <iostream>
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
            state->stopped = true;
        }

        state->condition.notify_all();
    }

    void scheduleNext() {
        try {
            {
                std::lock_guard<std::mutex> lock(state->mutex);

                if (state->stopped) {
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
                    bingo::protocol::MessageType::PLAYER_READY) {

                    const std::string playerName =
                        message.payload.at("player_name").get<std::string>();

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

                    const std::uint64_t currentPlayerId =
                        message.payload.at("current_player_id")
                            .get<std::uint64_t>();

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

                        const auto& players =
                            message.payload.at("players");

                        std::cout << "\nPlayers:\n";

                        for (const auto& player : players) {
                            std::cout
                                << "Player "
                                << player.at("player_id")
                                       .get<std::uint64_t>()
                                << ": "
                                << player.at("player_name")
                                       .get<std::string>()
                                << '\n';
                        }

                        const std::uint64_t yourPlayerId =
                            message.payload.at("player_id")
                                .get<std::uint64_t>();

                        std::cout
                            << "\nYour Player ID: "
                            << yourPlayerId << '\n';

                        std::cout
                            << "First turn belongs to Player "
                            << currentPlayerId << ".\n";

                        if (yourPlayerId == currentPlayerId) {
                            std::cout << "You get the first turn!\n";
                        }
                        else {
                            std::cout
                                << "Waiting for the other player's turn.\n";
                        }

                        displayBoard(
                            message.payload.at("board"),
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

                        messageQueue.gameStarted = true;
                        messageQueue.gameOver = false;
                        messageQueue.gameOverMessageReceived = false;
                        messageQueue.opponentDisconnected = false;

                        messageQueue.movePending = false;
                        messageQueue.inputAvailable = false;

                        messageQueue.inputValue.clear();
                        messageQueue.inputError.clear();

                        ++messageQueue.stateVersion;
                    }

                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::GAME_STATE) {

                    const std::uint64_t callerPlayerId =
                        message.payload.at("caller_player_id")
                            .get<std::uint64_t>();

                    const int calledNumber =
                        message.payload.at("called_number")
                            .get<int>();

                    const std::uint64_t nextPlayerId =
                        message.payload.at("next_player_id")
                            .get<std::uint64_t>();

                    const std::size_t completedLines =
                        message.payload.at("completed_lines")
                            .get<std::size_t>();

                    const bool gameOver =
                        message.payload.at("game_over")
                            .get<bool>();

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
                            << "Player "
                            << callerPlayerId
                            << " called number "
                            << calledNumber << ".\n";

                        std::cout
                            << "Your completed lines: "
                            << completedLines << " / 5\n";

                        displayBoard(
                            message.payload.at("board"),
                            message.payload.at("number_history")
                        );

                        if (!gameOver) {
                            std::cout
                                << "Next turn: Player "
                                << nextPlayerId << ".\n";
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
                        messageQueue.gameOver = gameOver;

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
                        messageQueue.gameOver = true;

                        ++messageQueue.stateVersion;
                    }

                    const bool tie =
                        message.payload.at("tie").get<bool>();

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
                        else if (
                            !message.payload.at("winner_id").is_null()
                        ) {
                            const std::uint64_t winnerId =
                                message.payload.at("winner_id")
                                    .get<std::uint64_t>();

                            std::cout
                                << "Congratulations!\n";

                            std::cout
                                << "Player "
                                << winnerId
                                << " wins the game!\n";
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
                        messageQueue.gameOverMessageReceived = true;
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
                            << "       OPPONENT DISCONNECTED\n";

                        std::cout
                            << "=====================================\n";

                        if (
                            message.payload.contains("message") &&
                            message.payload.at("message").is_string()
                        ) {
                            std::cout
                                << message.payload.at("message")
                                       .get<std::string>()
                                << '\n';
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

                        messageQueue.opponentDisconnected = true;
                        messageQueue.gameOver = true;

                        ++messageQueue.stateVersion;
                    }

                    // Step 3: Wake up the main thread.
                    messageQueue.condition.notify_all();
                }

                else if (message.type ==
                         bingo::protocol::MessageType::REMATCH) {

                    const std::string status =
                        message.payload.at("status").get<std::string>();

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
