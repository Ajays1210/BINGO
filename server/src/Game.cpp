#include "bingo/server/Game.h"

#include <algorithm>
#include <mutex>
#include <numeric>
#include <random>
#include <stdexcept>

namespace bingo::server {

Game::Game(
    const std::array<RoomPlayer, Room::MAX_PLAYERS>& roomPlayers,
    std::size_t initialPlayerIndex
) {
    if (initialPlayerIndex >= Room::MAX_PLAYERS) {
        throw std::invalid_argument("Invalid starting player index");
    }

    this->startingPlayerIndex = initialPlayerIndex;
    currentTurn = initialPlayerIndex;

    initializePlayers(roomPlayers);

    for (auto& player : players) {
        generateBoard(player.board);
    }
}

Game::Game(
    const std::array<RoomPlayer, Room::MAX_PLAYERS>& roomPlayers,
    const std::array<Board, Room::MAX_PLAYERS>& boards,
    std::size_t initialPlayerIndex
) {
    if (initialPlayerIndex >= Room::MAX_PLAYERS) {
        throw std::invalid_argument("Invalid starting player index");
    }

    this->startingPlayerIndex = initialPlayerIndex;
    currentTurn = initialPlayerIndex;

    initializePlayers(roomPlayers);

    for (std::size_t i = 0; i < players.size(); ++i) {
        if (!isValidBoard(boards[i])) {
            throw std::invalid_argument("Invalid BINGO board");
        }

        players[i].board = boards[i];
    }
}

void Game::initializePlayers(
    const std::array<RoomPlayer, Room::MAX_PLAYERS>& roomPlayers
) {
    for (std::size_t i = 0; i < Room::MAX_PLAYERS; ++i) {
        if (roomPlayers[i].playerId == 0 ||
            roomPlayers[i].playerName.empty()) {
            throw std::invalid_argument("Invalid player information");
        }

        if (i > 0 &&
            roomPlayers[i].playerId == roomPlayers[0].playerId) {
            throw std::invalid_argument("Duplicate player ID");
        }

        players[i].playerId = roomPlayers[i].playerId;
        players[i].playerName = roomPlayers[i].playerName;
    }
}

void Game::generateBoard(Board& board) {
    std::array<int, MAX_NUMBER> numbers{};

    std::iota(
        numbers.begin(),
        numbers.end(),
        MIN_NUMBER
    );

    static std::random_device randomDevice;
    static std::mt19937 generator(randomDevice());
    static std::mutex generatorMutex;

    {
        std::lock_guard<std::mutex> lock(generatorMutex);

        std::shuffle(
            numbers.begin(),
            numbers.end(),
            generator
        );
    }

    std::size_t index = 0;

    for (std::size_t row = 0; row < BOARD_SIZE; ++row) {
        for (std::size_t column = 0; column < BOARD_SIZE; ++column) {
            board[row][column] = numbers[index++];
        }
    }
}

bool Game::isValidBoard(const Board& board) const {
    std::array<bool, MAX_NUMBER + 1> found{};

    for (const auto& row : board) {
        for (int number : row) {
            if (number < MIN_NUMBER || number > MAX_NUMBER) {
                return false;
            }

            if (found[number]) {
                return false;
            }

            found[number] = true;
        }
    }

    return true;
}

bool Game::isLineComplete(
    const std::array<int, BOARD_SIZE>& line
) const {
    for (int number : line) {
        if (!calledNumbers[number]) {
            return false;
        }
    }

    return true;
}

std::size_t Game::countCompletedLines(
    const Board& board
) const {
    std::size_t completedLines = 0;

    // Check horizontal lines.
    for (std::size_t row = 0; row < BOARD_SIZE; ++row) {
        if (isLineComplete(board[row])) {
            ++completedLines;
        }
    }

    // Check vertical lines.
    for (std::size_t column = 0; column < BOARD_SIZE; ++column) {
        std::array<int, BOARD_SIZE> line{};

        for (std::size_t row = 0; row < BOARD_SIZE; ++row) {
            line[row] = board[row][column];
        }

        if (isLineComplete(line)) {
            ++completedLines;
        }
    }

    // Check main diagonal.
    std::array<int, BOARD_SIZE> mainDiagonal{};

    for (std::size_t i = 0; i < BOARD_SIZE; ++i) {
        mainDiagonal[i] = board[i][i];
    }

    if (isLineComplete(mainDiagonal)) {
        ++completedLines;
    }

    // Check opposite diagonal.
    std::array<int, BOARD_SIZE> oppositeDiagonal{};

    for (std::size_t i = 0; i < BOARD_SIZE; ++i) {
        oppositeDiagonal[i] = board[i][BOARD_SIZE - 1 - i];
    }

    if (isLineComplete(oppositeDiagonal)) {
        ++completedLines;
    }

    return completedLines;
}

Game::MoveResult Game::makeMove(
    std::uint64_t playerId,
    int number
) {
    MoveResult result;

    result.calledNumber = number;

    if (gameOver) {
        result.status = MoveStatus::GAME_ALREADY_OVER;
        return result;
    }

    // Find the player.
    std::size_t playerIndex = Room::MAX_PLAYERS;

    for (std::size_t i = 0; i < players.size(); ++i) {
        if (players[i].playerId == playerId) {
            playerIndex = i;
            break;
        }
    }

    if (playerIndex == Room::MAX_PLAYERS) {
        result.status = MoveStatus::UNKNOWN_PLAYER;
        return result;
    }

    // Validate turn.
    if (playerIndex != currentTurn) {
        result.status = MoveStatus::NOT_YOUR_TURN;
        return result;
    }

    // Validate number.
    if (number < MIN_NUMBER || number > MAX_NUMBER) {
        result.status = MoveStatus::INVALID_NUMBER;
        return result;
    }

    if (calledNumbers[number]) {
        result.status = MoveStatus::NUMBER_ALREADY_CALLED;
        return result;
    }

    // Accept the move.
    calledNumbers[number] = true;
    numberHistory.push_back(number);
    lastCallerId = playerId;

    // Update completed lines for both players.
    for (std::size_t i = 0; i < players.size(); ++i) {
        result.completedLines[i] =
            countCompletedLines(players[i].board);
    }

    const bool firstPlayerWon =
        result.completedLines[0] >= WINNING_LINES;

    const bool secondPlayerWon =
        result.completedLines[1] >= WINNING_LINES;

    if (firstPlayerWon && secondPlayerWon) {
        gameOver = true;
        tie = true;
    }
    else if (firstPlayerWon) {
        gameOver = true;
        winnerId = players[0].playerId;
    }
    else if (secondPlayerWon) {
        gameOver = true;
        winnerId = players[1].playerId;
    }

    // Change turn only if the game is still running.
    if (!gameOver) {
        currentTurn = (currentTurn + 1) % Room::MAX_PLAYERS;
    }

    result.status = MoveStatus::ACCEPTED;
    result.gameOver = gameOver;
    result.tie = tie;
    result.winnerId = winnerId;
    result.nextPlayerId = getCurrentPlayerId();

    return result;
}

void Game::skipTurn() {
    if (!gameOver) {
        currentTurn = (currentTurn + 1) % Room::MAX_PLAYERS;
    }
}

std::uint64_t Game::getCurrentPlayerId() const {
    return players[currentTurn].playerId;
}

std::uint64_t Game::getLastCallerId() const {
    return lastCallerId;
}

std::size_t Game::getStartingPlayerIndex() const {
    return startingPlayerIndex;
}

const Game::Board* Game::getBoard(
    std::uint64_t playerId
) const {
    for (const auto& player : players) {
        if (player.playerId == playerId) {
            return &player.board;
        }
    }

    return nullptr;
}

std::size_t Game::getCompletedLines(
    std::uint64_t playerId
) const {
    for (const auto& player : players) {
        if (player.playerId == playerId) {
            return countCompletedLines(player.board);
        }
    }

    return 0;
}

const std::vector<int>& Game::getNumberHistory() const {
    return numberHistory;
}

bool Game::isGameOver() const {
    return gameOver;
}

bool Game::isTie() const {
    return tie;
}

std::optional<std::uint64_t> Game::getWinnerId() const {
    return winnerId;
}

const std::array<Game::GamePlayer, Room::MAX_PLAYERS>&
Game::getPlayers() const {
    return players;
}

}
