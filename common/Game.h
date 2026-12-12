
#ifndef GAME_H
#define GAME_H

#include <array>

class Game {
private:
    std::array<int, 25> board;
    std::array<bool, 25> marked;

public:
    Game();

    void displayBoard() const;
    bool markNumber(int number);

    int countCompletedRows() const;
    int countCompletedColumns() const;
    int countCompletedDiagonals() const;
    int countCompletedLines() const;

    bool checkWinner() const;

    const std::array<int, 25>& getBoard() const;
    bool isMarked(int number) const;
};

#endif
