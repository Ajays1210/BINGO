#ifndef BINGO_GAME_H
#define BINGO_GAME_H

#include "bingo/server/Room.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bingo::server {

class Game {
public:
    static constexpr std::size_t BOARD_SIZE = 5;
    static constexpr int MIN_NUMBER = 1;
    static constexpr int MAX_NUMBER = 25;
    static constexpr std::size_t WINNING_LINES = 5;

    using Board = std::array<
        std::array<int, BOARD_SIZE>,
        BOARD_SIZE
    >;

    enum class MoveStatus {
        ACCEPTED,
        GAME_ALREADY_OVER,
        UNKNOWN_PLAYER,
        NOT_YOUR_TURN,
        INVALID_NUMBER,
        NUMBER_ALREADY_CALLED
    };

    struct MoveResult {
        MoveStatus status = MoveStatus::ACCEPTED;
        int calledNumber = 0;
        std::uint64_t nextPlayerId = 0;
        std::array<std::size_t, 2> completedLines{};
        bool gameOver = false;
        bool tie = false;
        std::optional<std::uint64_t> winnerId;
    };

    struct GamePlayer {
        std::uint64_t playerId = 0;
        std::string playerName;
        Board board{};
    };

private:
    std::array<GamePlayer, Room::MAX_PLAYERS> players{};

    std::array<bool, MAX_NUMBER + 1> calledNumbers{};
    std::vector<int> numberHistory;

    std::size_t startingPlayerIndex = 0;
    std::size_t currentTurn = 0;
    std::uint64_t lastCallerId = 0;

    bool gameOver = false;
    bool tie = false;
    std::optional<std::uint64_t> winnerId;

    void initializePlayers(
        const std::array<RoomPlayer, Room::MAX_PLAYERS>& roomPlayers
    );

    void generateBoard(Board& board);

    bool isValidBoard(const Board& board) const;

    std::size_t countCompletedLines(
        const Board& board
    ) const;

    bool isLineComplete(
        const std::array<int, BOARD_SIZE>& line
    ) const;

public:
    // Normal game: generate random boards.
    // startingPlayerIndex defaults to 0.
    explicit Game(
        const std::array<RoomPlayer, Room::MAX_PLAYERS>& roomPlayers,
        std::size_t startingPlayerIndex = 0
    );

    // Controlled game: use supplied boards.
    Game(
        const std::array<RoomPlayer, Room::MAX_PLAYERS>& roomPlayers,
        const std::array<Board, Room::MAX_PLAYERS>& boards,
        std::size_t startingPlayerIndex = 0
    );

    MoveResult makeMove(
        std::uint64_t playerId,
        int number
    );

    // Passes the turn without calling a number.
    void skipTurn();

    std::uint64_t getCurrentPlayerId() const;

    // Player who called the most recent number; 0 before the first call.
    std::uint64_t getLastCallerId() const;

    std::size_t getStartingPlayerIndex() const;

    const Board* getBoard(std::uint64_t playerId) const;

    std::size_t getCompletedLines(
        std::uint64_t playerId
    ) const;

    const std::vector<int>& getNumberHistory() const;

    bool isGameOver() const;
    bool isTie() const;

    std::optional<std::uint64_t> getWinnerId() const;

    const std::array<GamePlayer, Room::MAX_PLAYERS>&
    getPlayers() const;
};

}

#endif
