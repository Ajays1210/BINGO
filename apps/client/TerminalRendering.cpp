#include "TerminalRendering.h"
#include <iostream>
#include <iomanip>
#include <set>
#include <stdexcept>

void displayBoard(
    const nlohmann::json& board,
    const nlohmann::json& history
) {
    if (!board.is_array() || board.size() != 5) {
        throw std::runtime_error("Invalid BINGO board received");
    }

    std::set<int> calledNumbers;

    for (const auto& number : history) {
        calledNumbers.insert(number.get<int>());
    }

    std::cout << "\n========== YOUR BINGO BOARD ==========\n\n";
    std::cout << "       B      I      N      G      O\n";
    std::cout << "     -----------------------------------\n";

    for (std::size_t row = 0; row < 5; ++row) {
        if (!board.at(row).is_array() ||
            board.at(row).size() != 5) {
            throw std::runtime_error("Invalid BINGO board row");
        }

        std::cout << "  " << row + 1 << "  |";

        for (std::size_t column = 0; column < 5; ++column) {
            const int number =
                board.at(row).at(column).get<int>();

            if (calledNumbers.find(number) != calledNumbers.end()) {
                std::cout << " [" << std::setw(2) << number << "] ";
            }
            else {
                std::cout << "  " << std::setw(2) << number << "  ";
            }

            std::cout << "|";
        }

        std::cout << '\n';
        std::cout << "     -----------------------------------\n";
    }

    std::cout << "\nNumbers called: ";

    if (calledNumbers.empty()) {
        std::cout << "None";
    }
    else {
        for (int number : calledNumbers) {
            std::cout << number << " ";
        }
    }

    std::cout << "\n\n======================================\n";
}
