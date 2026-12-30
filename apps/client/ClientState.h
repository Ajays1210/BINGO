#ifndef BINGO_CLIENT_STATE_H
#define BINGO_CLIENT_STATE_H

#include "bingo/protocol/Message.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <utility>

enum class ClientPhase {
    Connected,
    InRoom,
    Playing,
    GameOverPendingNotification,
    GameOver,
    OpponentDisconnected,
    Stopped
};

enum class ClientInputPhase {
    Disabled,
    Available,
    MovePending
};

struct ClientMessageQueue {
    std::deque<bingo::protocol::Message> messages;
    std::deque<std::string> terminalNotifications;

    std::mutex mutex;
    std::condition_variable condition;

    ClientPhase phase = ClientPhase::Connected;
    ClientInputPhase inputPhase = ClientInputPhase::Disabled;

    // Counts readers currently inside TerminalInput::readLine. While nonzero,
    // that reader owns notification display and prompt redraw.
    std::size_t activeTerminalReaders = 0;

    std::string inputValue;
    std::string inputError;

    std::uint64_t currentPlayerId = 0;
    std::uint64_t currentRoomId = 0;
    bool resumedRoom = false;
    std::uint64_t stateVersion = 0;

    // Set from GAME_START so that messages can use names.
    std::uint64_t ownPlayerId = 0;
    std::map<std::uint64_t, std::string> playerNames;

    bool isGameStarted() const {
        return phase == ClientPhase::Playing ||
               phase == ClientPhase::GameOverPendingNotification ||
               phase == ClientPhase::GameOver;
    }

    bool isGameOver() const {
        return phase == ClientPhase::GameOverPendingNotification ||
               phase == ClientPhase::GameOver;
    }

    bool isGameOverMessageReceived() const {
        return phase == ClientPhase::GameOver;
    }

    bool isOpponentDisconnected() const {
        return phase == ClientPhase::OpponentDisconnected;
    }

    bool isStopped() const {
        return phase == ClientPhase::Stopped;
    }

    bool isMovePending() const {
        return inputPhase == ClientInputPhase::MovePending;
    }

    bool hasInputAvailable() const {
        return inputPhase == ClientInputPhase::Available;
    }

    void setPhase(ClientPhase nextPhase) {
        phase = nextPhase;
    }

    void startGame() {
        phase = ClientPhase::Playing;
        inputPhase = ClientInputPhase::Disabled;
        inputValue.clear();
        inputError.clear();
    }

    void setGameOverPendingNotification(bool gameOver) {
        phase = gameOver
            ? ClientPhase::GameOverPendingNotification
            : ClientPhase::Playing;
    }

    void setGameOverNotificationReceived() {
        phase = ClientPhase::GameOver;
    }

    void stop() {
        phase = ClientPhase::Stopped;
        inputPhase = ClientInputPhase::Disabled;
        inputValue.clear();
    }

    void publishInput(std::string value) {
        inputValue = std::move(value);
        inputPhase = ClientInputPhase::Available;
    }

    void clearInput() {
        inputPhase = ClientInputPhase::Disabled;
        inputValue.clear();
    }

    void markMovePending() {
        inputPhase = ClientInputPhase::MovePending;
    }

    void clearMovePending() {
        if (inputPhase == ClientInputPhase::MovePending) {
            inputPhase = ClientInputPhase::Disabled;
        }
    }

    // Clears the per-game state while retaining room membership.
    void resetGame() {
        phase = ClientPhase::InRoom;
        inputPhase = ClientInputPhase::Disabled;
        inputValue.clear();
        inputError.clear();
    }

    // Resets for a rematch unless the opponent has left or the connection has
    // stopped, which a plain reset would overwrite. Call with mutex held.
    bool beginRematch() {
        if (isOpponentDisconnected() || isStopped()) {
            return false;
        }
        resetGame();
        return true;
    }

    // One line about the opponent's connection, worded for where the player
    // is now. Call with mutex held.
    std::string connectionNotice(
        const std::string& name, bool reconnected
    ) const {
        const bool playing = isGameStarted() && !isGameOver();
        if (reconnected) {
            return name + (playing ? " reconnected. The game has resumed."
                                   : " reconnected.");
        }
        return name + (playing
            ? " lost connection. The game is paused while they reconnect."
            : " lost connection. Waiting for them to reconnect.");
    }

    // A disconnected opponent ends the room as well as the game.
    void acknowledgeOpponentDisconnect() {
        resetGame();
        phase = ClientPhase::Connected;
    }
};

#endif
