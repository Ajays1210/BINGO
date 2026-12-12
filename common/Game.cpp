
#include "Game.h"

#include <iostream>
#include <numeric>
#include <algorithm>
#include <random>

Game::Game() {
    std::iota(board.begin(), board.end(), 1);
    marked.fill(false);

    std::random_device rd;
    std::mt19937 generator(rd());

    std::shuffle(board.begin(), board.end(), generator);
}

void Game::displayBoard() const {
    std::cout << "\n       B       I       N       G       O\n";

    for (int row = 0; row < 5; ++row) {
        for (int column = 0; column < 5; ++column) {
            int index = row * 5 + column;

            std::cout << "      ";

            if (marked[index]) {
                std::cout << "##";
            } else {
                std::cout.width(2);
                std::cout << board[index];
            }
        }

        std::cout << '\n';
    }
}

bool Game::markNumber(int number) {
    if (number < 1 || number > 25) {
        return false;
    }

    for (int i = 0; i < 25; ++i) {
        if (board[i] == number) {
            if (marked[i]) {
                return false;
            }

            marked[i] = true;
            return true;
        }
    }

    return false;
}

int Game::countCompletedRows() const {
    int count = 0;

    for (int row = 0; row < 5; ++row) {
        bool completed = true;

        for (int column = 0; column < 5; ++column) {
            int index = row * 5 + column;

            if (!marked[index]) {
                completed = false;
                break;
            }
        }

        if (completed) {
            ++count;
        }
    }

    return count;
}

int Game::countCompletedColumns() const {
    int count = 0;

    for (int column = 0; column < 5; ++column) {
        bool completed = true;

        for (int row = 0; row < 5; ++row) {
            int index = row * 5 + column;

            if (!marked[index]) {
                completed = false;
                break;
            }
        }

        if (completed) {
            ++count;
        }
    }

    return count;
}

int Game::countCompletedDiagonals() const {
    int count = 0;
    bool firstDiagonal = true;
    bool secondDiagonal = true;

    for (int i = 0; i < 5; ++i) {
        if (!marked[i * 5 + i]) {
            firstDiagonal = false;
        }

        if (!marked[i * 5 + (4 - i)]) {
            secondDiagonal = false;
        }
    }

    if (firstDiagonal) {
        ++count;
    }

    if (secondDiagonal) {
        ++count;
    }

    return count;
}

int Game::countCompletedLines() const {
    return countCompletedRows()
         + countCompletedColumns()
         + countCompletedDiagonals();
}

bool Game::checkWinner() const {
    return countCompletedLines() >= 5;
}

const std::array<int, 25>& Game::getBoard() const {
    return board;
}

bool Game::isMarked(int number) const {
    for (int i = 0; i < 25; ++i) {
        if (board[i] == number) {
            return marked[i];
        }
    }

    return false;
}
