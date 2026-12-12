#ifndef TERMINAL_UI_H
#define TERMINAL_UI_H

#include <vector>
#include <string>

class TerminalUI {
private:
    int m_player;
    int m_numbersCalled;
    int m_completedLines;
    int m_selectedIndex;

    bool m_drawn;
    bool m_rematchScreen;
    bool m_hasSelection;

    std::string m_status;
    std::string m_lastMove;

    std::vector<int> m_board;
    std::vector<bool> m_marked;

    void printAt(int row, int column, const std::string& text);
    std::string makeCell(int index) const;

    void drawHeader();
    void drawBoard();
    void drawStatusPanel();
    void drawInstructions();
    void drawSelection();
    void drawRematchFrame();

    void playHashAnimation();
    void clearScreen();

public:
    TerminalUI();

    void setPlayer(int player);

    void draw(const std::vector<int>& board);
    void markNumber(int number);

    void moveSelection(int rowChange, int columnChange);
    void clearSelection();

    int getSelectedNumber() const;
    void setSelectedNumber(int number);

    void updateNumbersCalled(int count);
    void updateCompletedLines(int count);
    void setLastMove(int player, int number);
    void setStatus(const std::string& status);

    void showInputPrompt(const std::string& input = "");
    void clearInputPrompt();
    void showMessage(const std::string& message);

    void showGameOver(int winner);
    void showRematchWaiting();
    void showRematchMenu(int selectedOption);

    void resetForNewGame();

    bool isDrawn() const;
    bool isRematchScreen() const;
};

#endif