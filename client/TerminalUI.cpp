
#include "TerminalUI.h"

#include <iostream>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cstdlib>
#include <unistd.h>

TerminalUI::TerminalUI()
    : m_player(0),
      m_numbersCalled(0),
      m_completedLines(0),
      m_selectedIndex(12),
      m_drawn(false),
      m_rematchScreen(false),
      m_hasSelection(false),
      m_status("WAITING"),
      m_lastMove("P1  --->  --"),
      m_marked(25, false) {
}

void TerminalUI::printAt(int row, int column, const std::string& text) {
    std::cout << "\033[" << row << ";" << column << "H";
    std::cout << text;
    std::cout.flush();
}

void TerminalUI::clearScreen() {
    std::cout << "\033[2J\033[H";
    std::cout.flush();
}

void TerminalUI::setPlayer(int player) {
    m_player = player;

    if (m_drawn && !m_rematchScreen) {
        drawStatusPanel();
    }
}

void TerminalUI::playHashAnimation() {
    std::cout << "\033[?25l";

    const int startRow = 1;
    const int startColumn = 5;
    const int boardHeight = 13;
    const int boardWidth = 41;

    for (int row = 0; row < boardHeight; ++row) {
        printAt(startRow + row, startColumn,
                std::string(boardWidth, '#'));
        usleep(90000);
    }

    usleep(700000);

    for (int row = 0; row < boardHeight; ++row) {
        printAt(startRow + row, startColumn,
                std::string(boardWidth, ' '));
        usleep(80000);
    }

    std::cout.flush();
}

std::string TerminalUI::makeCell(int index) const {
    std::ostringstream cell;

    if (m_marked[index]) {
        cell << "|\033[42;30m       \033[0m|";
    } else if (m_hasSelection && index == m_selectedIndex) {
        cell << "|\033[47;30m"
             << "  " << std::setw(2) << m_board[index] << "   "
             << "\033[0m|";
    } else {
        cell << "|"
             << "  " << std::setw(2) << m_board[index] << "   "
             << "|";
    }

    return cell.str();
}

void TerminalUI::drawHeader() {
    const std::string letters = "BINGO";

    printAt(1, 5, "+-------+-------+-------+-------+-------+");

    for (int column = 0; column < 5; ++column) {
        int position = 6 + column * 8;

        std::string heading = "   ";
        heading += letters[column];
        heading += "   ";

        if (column < m_completedLines) {
            printAt(2, position, "\033[42;30m" + heading + "\033[0m");
        } else {
            printAt(2, position, "\033[47;30m" + heading + "\033[0m");
        }
    }

    printAt(2, 5, "|");
    printAt(2, 13, "|");
    printAt(2, 21, "|");
    printAt(2, 29, "|");
    printAt(2, 37, "|");
    printAt(2, 45, "|");

    printAt(3, 5, "+-------+-------+-------+-------+-------+");
}

void TerminalUI::drawBoard() {
    for (int row = 0; row < 5; ++row) {
        int cellRow = 4 + row * 2;
        int separatorRow = cellRow + 1;

        for (int column = 0; column < 5; ++column) {
            int index = row * 5 + column;
            int cellColumn = 5 + column * 8;

            printAt(cellRow, cellColumn, makeCell(index));
        }

        if (row < 4) {
            printAt(separatorRow, 5,
                    "+-------+-------+-------+-------+-------+");
        }
    }

    printAt(13, 5, "+-------+-------+-------+-------+-------+");
}

void TerminalUI::drawInstructions() {
    printAt(15, 5, "Instructions:");
    printAt(16, 5, "-------------");
    printAt(17, 5, "Arrow keys : Move");
    printAt(18, 5, "Enter / Space : Call selected number");
    printAt(19, 5, "1-25 + Enter : Direct number input");
}

void TerminalUI::drawStatusPanel() {
    printAt(1, 55,
        "GAME STATUS (PLAYER " + std::to_string(m_player) + ")");

    printAt(2, 55, "---------------------------");

    printAt(3, 55,
        "Numbers called    : " + std::to_string(m_numbersCalled));

    printAt(4, 55,
        "Completed lines   : " + std::to_string(m_completedLines));

    printAt(6, 55, "LAST MOVE");
    printAt(7, 55, m_lastMove);

    printAt(9, 55, m_status + "                    ");

    if (m_status == "YOUR TURN") {
        showInputPrompt();
    } else {
        clearInputPrompt();
    }
}

void TerminalUI::drawSelection() {
    if (!m_drawn || m_rematchScreen || !m_hasSelection) {
        return;
    }

    int row = 4 + (m_selectedIndex / 5) * 2;
    int column = 5 + (m_selectedIndex % 5) * 8;

    printAt(row, column, makeCell(m_selectedIndex));
}

void TerminalUI::draw(const std::vector<int>& board) {
    if (board.size() != 25) {
        return;
    }

    if (!m_drawn) {
        std::cout << "\033[8;25;110t";
        std::cout.flush();
        usleep(200000);
        clearScreen();
    }

    m_board = board;
    m_marked.assign(25, false);

    m_numbersCalled = 0;
    m_completedLines = 0;
    m_selectedIndex = 12;
    m_hasSelection = false;

    m_rematchScreen = false;
    m_drawn = true;

    drawStatusPanel();
    drawInstructions();

    playHashAnimation();

    drawHeader();
    drawBoard();

    std::cout << "\033[?25l";
    std::cout.flush();
}

void TerminalUI::markNumber(int number) {
    if (!m_drawn || m_rematchScreen) {
        return;
    }

    for (int i = 0; i < 25; ++i) {
        if (m_board[i] == number && !m_marked[i]) {
            m_marked[i] = true;

            int row = 4 + (i / 5) * 2;
            int column = 5 + (i % 5) * 8;

            printAt(row, column, makeCell(i));
            break;
        }
    }
}

void TerminalUI::moveSelection(int rowChange, int columnChange) {
    if (!m_drawn || m_rematchScreen || m_board.size() != 25) {
        return;
    }

    int currentRow = m_selectedIndex / 5;
    int currentColumn = m_selectedIndex % 5;

    int bestIndex = -1;
    int bestPrimaryDistance = 6;
    int bestSecondaryDistance = 6;

    for (int i = 0; i < 25; ++i) {
        if (i == m_selectedIndex || m_marked[i]) {
            continue;
        }

        int row = i / 5;
        int column = i % 5;

        int primaryDistance = 0;
        int secondaryDistance = 0;

        if (columnChange > 0) {
            primaryDistance = (column - currentColumn + 5) % 5;
            secondaryDistance = std::abs(row - currentRow);
        } else if (columnChange < 0) {
            primaryDistance = (currentColumn - column + 5) % 5;
            secondaryDistance = std::abs(row - currentRow);
        } else if (rowChange > 0) {
            primaryDistance = (row - currentRow + 5) % 5;
            secondaryDistance = std::abs(column - currentColumn);
        } else if (rowChange < 0) {
            primaryDistance = (currentRow - row + 5) % 5;
            secondaryDistance = std::abs(column - currentColumn);
        }

        if (primaryDistance == 0) {
            primaryDistance = 5;
        }

        if (primaryDistance < bestPrimaryDistance ||
            (primaryDistance == bestPrimaryDistance &&
             secondaryDistance < bestSecondaryDistance)) {
            bestPrimaryDistance = primaryDistance;
            bestSecondaryDistance = secondaryDistance;
            bestIndex = i;
        }
    }

    if (bestIndex == -1) {
        return;
    }

    if (m_hasSelection) {
        int previousRow = 4 + (m_selectedIndex / 5) * 2;
        int previousColumn = 5 + (m_selectedIndex % 5) * 8;

        m_hasSelection = false;
        printAt(previousRow, previousColumn, makeCell(m_selectedIndex));
    }

    m_selectedIndex = bestIndex;
    m_hasSelection = true;

    drawSelection();
}

void TerminalUI::clearSelection() {
    if (!m_drawn || m_rematchScreen) {
        m_hasSelection = false;
        return;
    }

    if (!m_hasSelection) {
        return;
    }

    int row = 4 + (m_selectedIndex / 5) * 2;
    int column = 5 + (m_selectedIndex % 5) * 8;

    m_hasSelection = false;

    printAt(row, column, makeCell(m_selectedIndex));
}

int TerminalUI::getSelectedNumber() const {
    if (!m_hasSelection || m_board.size() != 25 ||
        m_marked[m_selectedIndex]) {
        return 0;
    }

    return m_board[m_selectedIndex];
}

void TerminalUI::setSelectedNumber(int number) {
    for (int i = 0; i < 25; ++i) {
        if (m_board[i] == number && !m_marked[i]) {
            clearSelection();

            m_selectedIndex = i;
            m_hasSelection = true;

            drawSelection();
            return;
        }
    }
}

void TerminalUI::updateNumbersCalled(int count) {
    m_numbersCalled = count;

    if (m_drawn && !m_rematchScreen) {
        printAt(3, 55,
            "Numbers called    : " +
            std::to_string(m_numbersCalled) + "   ");
    }
}

void TerminalUI::updateCompletedLines(int count) {
    m_completedLines = std::max(0, std::min(count, 5));

    if (m_drawn && !m_rematchScreen) {
        printAt(4, 55,
            "Completed lines   : " +
            std::to_string(m_completedLines) + "   ");

        drawHeader();
    }
}

void TerminalUI::setLastMove(int player, int number) {
    m_lastMove = "P" + std::to_string(player) +
                 "  --->  " + std::to_string(number);

    if (m_drawn && !m_rematchScreen) {
        printAt(6, 55, "LAST MOVE");
        printAt(7, 55, m_lastMove + "          ");
    }
}

void TerminalUI::setStatus(const std::string& status) {
    m_status = status;

    if (!m_drawn || m_rematchScreen) {
        return;
    }

    printAt(9, 55, m_status + "                    ");

    if (m_status == "YOUR TURN") {
        showInputPrompt();
    } else {
        clearInputPrompt();
    }

    std::cout << "\033[?25l";
    std::cout.flush();
}

void TerminalUI::showInputPrompt(const std::string& input) {
    if (!m_drawn || m_rematchScreen) {
        return;
    }

    printAt(10, 55, "Enter number (1-25): " + input + "       ");

    std::cout << "\033[?25l";
    std::cout.flush();
}

void TerminalUI::clearInputPrompt() {
    if (!m_drawn || m_rematchScreen) {
        return;
    }

    printAt(10, 55, "                              ");
}

void TerminalUI::showMessage(const std::string& message) {
    if (m_drawn && !m_rematchScreen) {
        printAt(12, 55, std::string(55, ' '));

        if (!message.empty()) {
            printAt(12, 55, message);
        }
    }
}

void TerminalUI::drawRematchFrame() {
    const std::string border =
        "+---------------------------------------+";

    printAt(1, 5, border);
    printAt(13, 5, border);

    for (int row = 2; row < 13; ++row) {
        printAt(row, 5, "|");
        printAt(row, 6, std::string(39, ' '));
        printAt(row, 45, "|");
    }
}

void TerminalUI::showGameOver(int winner) {
    if (!m_drawn) {
        return;
    }

    m_rematchScreen = true;
    m_hasSelection = false;

    playHashAnimation();
    drawRematchFrame();

    const std::string heading = "### GAME OVER ###";
    const std::string winnerText =
        "PLAYER " + std::to_string(winner) + " WINS!";

    const int headingColumn =
        6 + (39 - static_cast<int>(heading.size())) / 2;

    const int winnerColumn =
        6 + (39 - static_cast<int>(winnerText.size())) / 2;

    printAt(4, headingColumn, heading);
    printAt(5, winnerColumn, winnerText);

    showRematchMenu(1);

    std::cout << "\033[?25l";
    std::cout.flush();
}

void TerminalUI::showRematchWaiting() {
    if (!m_rematchScreen) {
        return;
    }

    printAt(6, 6, std::string(39, ' '));
    printAt(7, 6, std::string(39, ' '));

    const std::string waiting = "Waiting for the other player...";
    int column = 6 + (39 - static_cast<int>(waiting.size())) / 2;

    printAt(7, column, waiting);
    std::cout.flush();
}

void TerminalUI::showRematchMenu(int selectedOption) {
    if (!m_rematchScreen) {
        return;
    }

    const std::string rematch = "1. REMATCH";
    const std::string exit = "2. EXIT";

    const int menuColumn =
        6 + (39 - static_cast<int>(rematch.size())) / 2;

    printAt(6, 6, std::string(39, ' '));
    printAt(7, 6, std::string(39, ' '));

    if (selectedOption == 1) {
        printAt(6, menuColumn, "\033[42;30m" + rematch + "\033[0m");
        printAt(7, menuColumn, exit);
    } else {
        printAt(6, menuColumn, rematch);
        printAt(7, menuColumn, "\033[41;97m" + exit + "\033[0m");
    }

    std::cout.flush();
}

void TerminalUI::resetForNewGame() {
    m_numbersCalled = 0;
    m_completedLines = 0;
    m_selectedIndex = 12;
    m_hasSelection = false;

    m_status = "WAITING";
    m_lastMove = "P1  --->  --";

    m_marked.assign(25, false);

    m_drawn = false;
    m_rematchScreen = false;
}

bool TerminalUI::isDrawn() const {
    return m_drawn;
}

bool TerminalUI::isRematchScreen() const {
    return m_rematchScreen;
}
