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

struct ClientMessageQueue {
    std::deque<bingo::protocol::Message> messages;
    std::deque<std::string> terminalNotifications;

    std::mutex mutex;
    std::condition_variable condition;

    bool gameStarted = false;
    bool gameOver = false;
    bool gameOverMessageReceived = false;
    bool opponentDisconnected = false;
    bool stopped = false;
    bool movePending = false;
    bool inputAvailable = false;

    // Counts readers currently inside TerminalInput::readLine. While nonzero,
    // that reader owns notification display and prompt redraw.
    std::size_t activeTerminalReaders = 0;

    std::string inputValue;
    std::string inputError;

    std::uint64_t currentPlayerId = 0;
    std::uint64_t stateVersion = 0;

    // Set from GAME_START so that messages can use names.
    std::uint64_t ownPlayerId = 0;
    std::map<std::uint64_t, std::string> playerNames;

    // Clears the per-game flags. The caller must hold mutex.
    // opponentDisconnected is left for the caller to acknowledge.
    void resetGame() {
        gameStarted = false;
        gameOver = false;
        gameOverMessageReceived = false;
        movePending = false;
        inputAvailable = false;
        inputValue.clear();
        inputError.clear();
    }
};

#endif
