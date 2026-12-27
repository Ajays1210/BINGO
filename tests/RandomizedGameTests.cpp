
#include "bingo/server/Game.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>

namespace {

using bingo::server::Game;
using bingo::server::Room;
using bingo::server::RoomPlayer;

constexpr std::size_t GAME_COUNT = 1000;

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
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

            if (found[static_cast<std::size_t>(number)]) {
                return false;
            }

            found[static_cast<std::size_t>(number)] = true;
        }
    }

    for (int number = Game::MIN_NUMBER;
         number <= Game::MAX_NUMBER;
         ++number) {
        if (!found[static_cast<std::size_t>(number)]) {
            return false;
        }
    }

    return true;
}

void runRandomizedGame(
    std::size_t gameIndex,
    std::mt19937& generator,
    std::size_t& totalMoves,
    std::size_t& totalWins,
    std::size_t& totalTies
) {
    const std::array<RoomPlayer, Room::MAX_PLAYERS> players = {{
        {1, "Player 1", false},
        {2, "Player 2", false}
    }};

    std::uniform_int_distribution<std::size_t> startingPlayerDistribution(
        0,
        Room::MAX_PLAYERS - 1
    );

    const std::size_t startingPlayer =
        startingPlayerDistribution(generator);

    // Each game generates two independently random boards.
    Game game(players, startingPlayer);

    const Game::Board* player1Board = game.getBoard(1);
    const Game::Board* player2Board = game.getBoard(2);

    require(
        player1Board != nullptr && player2Board != nullptr,
        "Game " + std::to_string(gameIndex) +
        ": Missing player board"
    );

    require(
        isValidBoard(*player1Board),
        "Game " + std::to_string(gameIndex) +
        ": Player 1 has an invalid board"
    );

    require(
        isValidBoard(*player2Board),
        "Game " + std::to_string(gameIndex) +
        ": Player 2 has an invalid board"
    );

    // Generate a random order of all 25 numbers.
    std::array<int, Game::MAX_NUMBER> numbers{};

    std::iota(
        numbers.begin(),
        numbers.end(),
        Game::MIN_NUMBER
    );

    std::shuffle(
        numbers.begin(),
        numbers.end(),
        generator
    );

    std::array<bool, Game::MAX_NUMBER + 1> calledNumbers{};

    std::size_t acceptedMoves = 0;
    Game::MoveResult lastResult;

    for (int number : numbers) {
        if (game.isGameOver()) {
            break;
        }

        const std::uint64_t currentPlayer =
            game.getCurrentPlayerId();

        const std::uint64_t otherPlayer =
            currentPlayer == 1 ? 2 : 1;

        const std::size_t historySize =
            game.getNumberHistory().size();

        // Test 1: Reject a move from the wrong player.
        const auto wrongTurnResult =
            game.makeMove(otherPlayer, number);

        require(
            wrongTurnResult.status ==
                Game::MoveStatus::NOT_YOUR_TURN,
            "Game " + std::to_string(gameIndex) +
            ": Wrong player's move was accepted"
        );

        require(
            game.getCurrentPlayerId() == currentPlayer &&
            game.getNumberHistory().size() == historySize,
            "Game " + std::to_string(gameIndex) +
            ": Wrong-turn request changed game state"
        );

        // Test 2: Accept the correct player's valid move.
        lastResult = game.makeMove(currentPlayer, number);

        require(
            lastResult.status == Game::MoveStatus::ACCEPTED,
            "Game " + std::to_string(gameIndex) +
            ": Valid move was rejected"
        );

        require(
            !calledNumbers[static_cast<std::size_t>(number)],
            "Game " + std::to_string(gameIndex) +
            ": Number was called more than once"
        );

        calledNumbers[static_cast<std::size_t>(number)] = true;
        ++acceptedMoves;

        // Test 3: Verify number history.
        require(
            game.getNumberHistory().size() == acceptedMoves,
            "Game " + std::to_string(gameIndex) +
            ": Incorrect number history size"
        );

        require(
            game.getNumberHistory().back() == number,
            "Game " + std::to_string(gameIndex) +
            ": Incorrect number in history"
        );

        // Test 4: Verify completed lines for both players.
        require(
            lastResult.completedLines[0] ==
                game.getCompletedLines(1),
            "Game " + std::to_string(gameIndex) +
            ": Player 1 line count mismatch"
        );

        require(
            lastResult.completedLines[1] ==
                game.getCompletedLines(2),
            "Game " + std::to_string(gameIndex) +
            ": Player 2 line count mismatch"
        );

        require(
            lastResult.completedLines[0] <= 12 &&
            lastResult.completedLines[1] <= 12,
            "Game " + std::to_string(gameIndex) +
            ": Invalid completed line count"
        );

        // Test 5: Reject a previously called number.
        // Only possible while the game is still active.
        if (!game.isGameOver()) {
            const std::uint64_t nextPlayer =
                game.getCurrentPlayerId();

            const std::size_t previousHistorySize =
                game.getNumberHistory().size();

            const auto duplicateResult =
                game.makeMove(nextPlayer, number);

            require(
                duplicateResult.status ==
                    Game::MoveStatus::NUMBER_ALREADY_CALLED,
                "Game " + std::to_string(gameIndex) +
                ": Duplicate number was not rejected"
            );

            require(
                game.getCurrentPlayerId() == nextPlayer &&
                game.getNumberHistory().size() ==
                    previousHistorySize,
                "Game " + std::to_string(gameIndex) +
                ": Duplicate move changed game state"
            );
        }

        ++totalMoves;
    }

    // Test 6: Every game must eventually finish.
    require(
        game.isGameOver(),
        "Game " + std::to_string(gameIndex) +
        ": Game did not finish after all numbers were available"
    );

    require(
        acceptedMoves >= 1 &&
        acceptedMoves <= Game::MAX_NUMBER,
        "Game " + std::to_string(gameIndex) +
        ": Invalid number of accepted moves"
    );

    // Test 7: Verify the final winning condition.
    const bool player1Won =
        game.getCompletedLines(1) >= Game::WINNING_LINES;

    const bool player2Won =
        game.getCompletedLines(2) >= Game::WINNING_LINES;

    require(
        lastResult.gameOver,
        "Game " + std::to_string(gameIndex) +
        ": Final move did not report game over"
    );

    require(
        lastResult.tie == (player1Won && player2Won),
        "Game " + std::to_string(gameIndex) +
        ": Incorrect tie result"
    );

    if (player1Won && player2Won) {
        require(
            !game.getWinnerId().has_value(),
            "Game " + std::to_string(gameIndex) +
            ": Tie incorrectly has a winner"
        );

        ++totalTies;
    }
    else {
        require(
            player1Won || player2Won,
            "Game " + std::to_string(gameIndex) +
            ": Game ended without a winner or tie"
        );

        const std::uint64_t expectedWinner =
            player1Won ? 1 : 2;

        require(
            game.getWinnerId() ==
                std::optional<std::uint64_t>(expectedWinner),
            "Game " + std::to_string(gameIndex) +
            ": Incorrect winner"
        );

        ++totalWins;
    }

    // Test 8: Reject every move after game over.
    const std::size_t finalHistorySize =
        game.getNumberHistory().size();

    const auto afterGameResult =
        game.makeMove(game.getCurrentPlayerId(), 1);

    require(
        afterGameResult.status ==
            Game::MoveStatus::GAME_ALREADY_OVER,
        "Game " + std::to_string(gameIndex) +
        ": Move accepted after game over"
    );

    require(
        game.getNumberHistory().size() == finalHistorySize,
        "Game " + std::to_string(gameIndex) +
        ": Post-game move changed history"
    );
}

} // namespace

int main() {
    try {
        // Fixed seed makes the random move sequences reproducible.
        std::mt19937 generator(0xB1B60u);

        std::size_t totalMoves = 0;
        std::size_t totalWins = 0;
        std::size_t totalTies = 0;

        std::cout << "\nBINGO Randomized Gameplay Tests\n";
        std::cout << "-------------------------------\n";

        for (std::size_t gameIndex = 1;
             gameIndex <= GAME_COUNT;
             ++gameIndex) {

            runRandomizedGame(
                gameIndex,
                generator,
                totalMoves,
                totalWins,
                totalTies
            );

            if (gameIndex % 100 == 0) {
                std::cout << "Completed "
                          << gameIndex
                          << " games\n";
            }
        }

        require(
            totalWins + totalTies == GAME_COUNT,
            "Final game count does not match"
        );

        std::cout << "-------------------------------\n";
        std::cout << "Games completed: " << GAME_COUNT << '\n';
        std::cout << "Games with a winner: " << totalWins << '\n';
        std::cout << "Tied games: " << totalTies << '\n';
        std::cout << "Accepted moves: " << totalMoves << '\n';
        std::cout << "\n[PASS] All randomized gameplay tests passed\n";

        return 0;
    }
    catch (const std::exception& exception) {
        std::cerr << "\n[FAIL] " << exception.what() << '\n';
        return 1;
    }
}
