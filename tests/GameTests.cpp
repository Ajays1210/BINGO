
#include "bingo/server/Game.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using bingo::server::Game;
using bingo::server::RoomPlayer;
using bingo::server::Room;

int passedTests = 0;
int failedTests = 0;

void expect(bool condition, const std::string& testName) {
    if (condition) {
        std::cout << "[PASS] " << testName << '\n';
        ++passedTests;
    }
    else {
        std::cout << "[FAIL] " << testName << '\n';
        ++failedTests;
    }
}

bool isValidBoard(const Game::Board& board) {
    std::array<bool, Game::MAX_NUMBER + 1> found{};

    for (const auto& row : board) {
        for (int number : row) {
            if (number < Game::MIN_NUMBER ||
                number > Game::MAX_NUMBER) {
                return false;
            }

            if (found[number]) {
                return false;
            }

            found[number] = true;
        }
    }

    for (int number = Game::MIN_NUMBER;
         number <= Game::MAX_NUMBER;
         ++number) {
        if (!found[number]) {
            return false;
        }
    }

    return true;
}

Game::Board makeSequentialBoard() {
    Game::Board board{};

    int number = Game::MIN_NUMBER;

    for (std::size_t row = 0; row < Game::BOARD_SIZE; ++row) {
        for (std::size_t column = 0; column < Game::BOARD_SIZE; ++column) {
            board[row][column] = number++;
        }
    }

    return board;
}

bool playNumbers(
    Game& game,
    const std::array<int, Game::BOARD_SIZE>& numbers
) {
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        const std::uint64_t playerId = (i % 2 == 0) ? 1 : 2;

        const auto result = game.makeMove(playerId, numbers[i]);

        if (result.status != Game::MoveStatus::ACCEPTED) {
            return false;
        }
    }

    return true;
}

int main() {
    const std::array<RoomPlayer, 2> players = {{
        {1, "Player 1", false},
        {2, "Player 2", false}
    }};

    // Existing tests: randomly generated boards.
    Game game(players);

    // Test 1: Both boards are valid.
    const Game::Board* player1Board = game.getBoard(1);
    const Game::Board* player2Board = game.getBoard(2);

    expect(
        player1Board != nullptr && player2Board != nullptr,
        "Boards exist for both players"
    );

    expect(
        player1Board != nullptr && isValidBoard(*player1Board),
        "Player 1 board contains numbers 1-25 exactly once"
    );

    expect(
        player2Board != nullptr && isValidBoard(*player2Board),
        "Player 2 board contains numbers 1-25 exactly once"
    );

    // Test 2: Unknown player has no board.
    expect(
        game.getBoard(3) == nullptr,
        "Unknown player has no board"
    );

    // Test 3: Player 1 gets the first turn.
    expect(
        game.getCurrentPlayerId() == 1,
        "Player 1 gets the first turn"
    );

    // Test 4: Initial game state.
    expect(
        !game.isGameOver(),
        "Game is initially active"
    );

    expect(
        !game.isTie(),
        "Game is not initially a tie"
    );

    expect(
        !game.getWinnerId().has_value(),
        "Game initially has no winner"
    );

    // Test 5: Reject an unknown player.
    auto result = game.makeMove(3, 5);

    expect(
        result.status == Game::MoveStatus::UNKNOWN_PLAYER,
        "Reject move from unknown player"
    );

    // Test 6: Reject a move from the wrong player.
    result = game.makeMove(2, 5);

    expect(
        result.status == Game::MoveStatus::NOT_YOUR_TURN,
        "Reject move from player whose turn has not started"
    );

    // Test 7: Reject numbers below the valid range.
    result = game.makeMove(1, 0);

    expect(
        result.status == Game::MoveStatus::INVALID_NUMBER,
        "Reject number below 1"
    );

    // Test 8: Reject numbers above the valid range.
    result = game.makeMove(1, 26);

    expect(
        result.status == Game::MoveStatus::INVALID_NUMBER,
        "Reject number above 25"
    );

    // Test 9: Accept Player 1's first move.
    result = game.makeMove(1, 5);

    expect(
        result.status == Game::MoveStatus::ACCEPTED,
        "Accept valid move from Player 1"
    );

    expect(
        game.getCurrentPlayerId() == 2,
        "Turn changes to Player 2"
    );

    expect(
        game.getNumberHistory().size() == 1 &&
        game.getNumberHistory()[0] == 5,
        "Accepted number is stored in history"
    );

    // Test 10: Reject a previously called number.
    result = game.makeMove(2, 5);

    expect(
        result.status == Game::MoveStatus::NUMBER_ALREADY_CALLED,
        "Reject previously called number"
    );

    expect(
        game.getCurrentPlayerId() == 2,
        "Invalid move does not change the turn"
    );

    // Test 11: Accept Player 2's move.
    result = game.makeMove(2, 10);

    expect(
        result.status == Game::MoveStatus::ACCEPTED,
        "Accept valid move from Player 2"
    );

    expect(
        game.getCurrentPlayerId() == 1,
        "Turn changes back to Player 1"
    );

    // Test 12: Check number history.
    expect(
        game.getNumberHistory().size() == 2,
        "Number history contains two accepted moves"
    );

    expect(
        game.getNumberHistory()[0] == 5 &&
        game.getNumberHistory()[1] == 10,
        "Number history preserves move order"
    );

    // Test 13: Check completed lines initially.
    expect(
        game.getCompletedLines(1) == 0,
        "Player 1 initially has zero completed lines"
    );

    expect(
        game.getCompletedLines(2) == 0,
        "Player 2 initially has zero completed lines"
    );

    // Test 14: Unknown player completed lines.
    expect(
        game.getCompletedLines(3) == 0,
        "Unknown player has zero completed lines"
    );

    // Deterministic tests use predefined boards.
    const Game::Board sequentialBoard = makeSequentialBoard();

    const std::array<Game::Board, 2> identicalBoards = {
        sequentialBoard,
        sequentialBoard
    };

    // Test 15: Horizontal line detection.
    {
        Game horizontalGame(players, identicalBoards);

        const bool movesAccepted = playNumbers(
            horizontalGame,
            {1, 2, 3, 4, 5}
        );

        expect(
            movesAccepted &&
            horizontalGame.getCompletedLines(1) == 1 &&
            horizontalGame.getCompletedLines(2) == 1,
            "Detect horizontal line"
        );
    }

    // Test 16: Vertical line detection.
    {
        Game verticalGame(players, identicalBoards);

        const bool movesAccepted = playNumbers(
            verticalGame,
            {1, 6, 11, 16, 21}
        );

        expect(
            movesAccepted &&
            verticalGame.getCompletedLines(1) == 1 &&
            verticalGame.getCompletedLines(2) == 1,
            "Detect vertical line"
        );
    }

    // Test 17: Main diagonal detection.
    {
        Game diagonalGame(players, identicalBoards);

        const bool movesAccepted = playNumbers(
            diagonalGame,
            {1, 7, 13, 19, 25}
        );

        expect(
            movesAccepted &&
            diagonalGame.getCompletedLines(1) == 1 &&
            diagonalGame.getCompletedLines(2) == 1,
            "Detect main diagonal"
        );
    }

    // Test 18: Opposite diagonal detection.
    {
        Game diagonalGame(players, identicalBoards);

        const bool movesAccepted = playNumbers(
            diagonalGame,
            {5, 9, 13, 17, 21}
        );

        expect(
            movesAccepted &&
            diagonalGame.getCompletedLines(1) == 1 &&
            diagonalGame.getCompletedLines(2) == 1,
            "Detect opposite diagonal"
        );
    }

    // Test 19: Player 1 wins.
    {
        Game::Board secondBoard = sequentialBoard;

        // Place numbers 22-25 on four different diagonal positions.
        std::swap(secondBoard[0][0], secondBoard[4][1]);
        std::swap(secondBoard[1][1], secondBoard[4][2]);
        std::swap(secondBoard[2][2], secondBoard[4][3]);
        std::swap(secondBoard[3][3], secondBoard[4][4]);

        const std::array<Game::Board, 2> winningBoards = {
            sequentialBoard,
            secondBoard
        };

        Game winningGame(players, winningBoards);

        Game::MoveResult winningResult;

        // Players alternate while numbers 1 through 21 are called.
        for (int number = 1; number <= 21; ++number) {
            const std::uint64_t playerId =
                (number % 2 == 1) ? 1 : 2;

            winningResult = winningGame.makeMove(playerId, number);
        }

        expect(
            winningResult.gameOver &&
            winningResult.winnerId == std::optional<std::uint64_t>(1),
            "Player 1 wins after completing five lines"
        );

        expect(
            winningResult.completedLines[0] >= Game::WINNING_LINES &&
            winningResult.completedLines[1] < Game::WINNING_LINES,
            "Only Player 1 reaches the winning condition"
        );
    }

    // Test 20: Tie detection.
    {
        Game tieGame(players, identicalBoards);

        Game::MoveResult tieResult;

        for (int number = 1; number <= 21; ++number) {
            const std::uint64_t playerId =
                (number % 2 == 1) ? 1 : 2;

            tieResult = tieGame.makeMove(playerId, number);
        }

        expect(
            tieResult.gameOver && tieResult.tie,
            "Detect a tie when both players complete five lines"
        );

        expect(
            !tieResult.winnerId.has_value(),
            "Tie game has no winner"
        );
    }

    // Test 21: Reject an invalid board containing a duplicate number.
    {
        Game::Board invalidBoard = sequentialBoard;
        invalidBoard[0][0] = invalidBoard[0][1];

        const std::array<Game::Board, 2> invalidBoards = {
            invalidBoard,
            sequentialBoard
        };

        bool exceptionThrown = false;

        try {
            Game invalidGame(players, invalidBoards);
        }
        catch (const std::invalid_argument&) {
            exceptionThrown = true;
        }

        expect(
            exceptionThrown,
            "Reject board containing duplicate numbers"
        );
    }

    // Test 22: Reject an invalid board containing an out-of-range number.
    {
        Game::Board invalidBoard = sequentialBoard;
        invalidBoard[0][0] = 0;

        const std::array<Game::Board, 2> invalidBoards = {
            invalidBoard,
            sequentialBoard
        };

        bool exceptionThrown = false;

        try {
            Game invalidGame(players, invalidBoards);
        }
        catch (const std::invalid_argument&) {
            exceptionThrown = true;
        }

        expect(
            exceptionThrown,
            "Reject board containing an out-of-range number"
        );
    }

    // Test 23: Reject a player with ID zero.
    {
        auto invalidPlayers = players;
        invalidPlayers[0].playerId = 0;

        bool exceptionThrown = false;

        try {
            Game invalidGame(invalidPlayers);
        }
        catch (const std::invalid_argument&) {
            exceptionThrown = true;
        }

        expect(
            exceptionThrown,
            "Reject player with ID zero"
        );
    }

    // Test 24: Reject an empty player name.
    {
        auto invalidPlayers = players;
        invalidPlayers[0].playerName = "";

        bool exceptionThrown = false;

        try {
            Game invalidGame(invalidPlayers);
        }
        catch (const std::invalid_argument&) {
            exceptionThrown = true;
        }

        expect(
            exceptionThrown,
            "Reject player with empty name"
        );
    }

    // Test 25: Reject duplicate player IDs.
    {
        auto invalidPlayers = players;
        invalidPlayers[1].playerId = invalidPlayers[0].playerId;

        bool exceptionThrown = false;

        try {
            Game invalidGame(invalidPlayers);
        }
        catch (const std::invalid_argument&) {
            exceptionThrown = true;
        }

        expect(
            exceptionThrown,
            "Reject duplicate player IDs"
        );
    }

    // Test 26: Reject an invalid starting-player index.
    {
        bool exceptionThrown = false;

        try {
            Game invalidGame(players, Room::MAX_PLAYERS);
        }
        catch (const std::invalid_argument&) {
            exceptionThrown = true;
        }

        expect(
            exceptionThrown,
            "Reject invalid starting-player index"
        );
    }

    // Test 27: Reject an invalid starting-player index with supplied boards.
    {
        bool exceptionThrown = false;

        try {
            Game invalidGame(
                players,
                identicalBoards,
                Room::MAX_PLAYERS
            );
        }
        catch (const std::invalid_argument&) {
            exceptionThrown = true;
        }

        expect(
            exceptionThrown,
            "Reject invalid starting-player index with supplied boards"
        );
    }

    // Test 28: Concurrent game creation.
    {
        constexpr std::size_t THREAD_COUNT = 8;
        constexpr std::size_t GAMES_PER_THREAD = 100;

        std::atomic<bool> allBoardsValid{true};
        std::vector<std::thread> threads;

        threads.reserve(THREAD_COUNT);

        for (std::size_t i = 0; i < THREAD_COUNT; ++i) {
            threads.emplace_back([&players, &allBoardsValid]() {
                try {
                    for (std::size_t gameIndex = 0;
                         gameIndex < GAMES_PER_THREAD;
                         ++gameIndex) {
                        const Game concurrentGame(players);

                        const Game::Board* firstBoard =
                            concurrentGame.getBoard(1);

                        const Game::Board* secondBoard =
                            concurrentGame.getBoard(2);

                        if (firstBoard == nullptr ||
                            secondBoard == nullptr ||
                            !isValidBoard(*firstBoard) ||
                            !isValidBoard(*secondBoard)) {
                            allBoardsValid.store(false);
                            return;
                        }
                    }
                }
                catch (...) {
                    allBoardsValid.store(false);
                }
            });
        }

        for (auto& thread : threads) {
            thread.join();
        }

        expect(
            allBoardsValid.load(),
            "Concurrent game creation produces valid boards"
        );

        std::cout << "Concurrent test created "
                  << THREAD_COUNT * GAMES_PER_THREAD
                  << " games across "
                  << THREAD_COUNT
                  << " threads\n";
    }

    // Test summary.
    std::cout << "\nGame Tests\n";
    std::cout << "-------------------------\n";
    std::cout << "Passed: " << passedTests << '\n';
    std::cout << "Failed: " << failedTests << '\n';
    std::cout << "-------------------------\n";
    std::cout << "Total: "
              << passedTests + failedTests << '\n';

    return failedTests == 0 ? 0 : 1;
}
