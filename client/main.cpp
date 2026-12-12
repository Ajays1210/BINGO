
#include <iostream>
#include <string>
#include <vector>
#include <sstream>
#include <cstring>
#include <cerrno>
#include <cstdlib>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "../common/Protocol.h"
#include "TerminalUI.h"

constexpr int PORT = 4000;
constexpr int BUFFER_SIZE = 1024;

class TerminalMode {
private:
    termios m_original{};
    bool m_active = false;

public:
    TerminalMode() {
        if (tcgetattr(STDIN_FILENO, &m_original) == 0) {
            termios raw = m_original;
            cfmakeraw(&raw);

            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 1;

            if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
                m_active = true;
            }
        }
    }

    ~TerminalMode() {
        restore();
    }

    void restore() {
        if (m_active) {
            tcsetattr(STDIN_FILENO, TCSANOW, &m_original);
            m_active = false;
        }
    }
};

// Read the remaining bytes of an arrow-key escape sequence.
char readArrowKey() {
    char first = '\0';
    char second = '\0';

    pollfd descriptor{};
    descriptor.fd = STDIN_FILENO;
    descriptor.events = POLLIN;

    if (poll(&descriptor, 1, 100) <= 0) {
        return '\0';
    }

    if (read(STDIN_FILENO, &first, 1) != 1) {
        return '\0';
    }

    if (first != '[' && first != 'O') {
        return '\0';
    }

    descriptor.revents = 0;

    if (poll(&descriptor, 1, 100) <= 0) {
        return '\0';
    }

    if (read(STDIN_FILENO, &second, 1) != 1) {
        return '\0';
    }

    if (second == 'A' || second == 'B' ||
        second == 'C' || second == 'D') {
        return second;
    }

    return '\0';
}

bool sendAll(int socketFd, const std::string& message) {
    std::size_t totalSent = 0;

    while (totalSent < message.size()) {
        ssize_t sent = send(
            socketFd,
            message.data() + totalSent,
            message.size() - totalSent,
            MSG_NOSIGNAL
        );

        if (sent <= 0) {
            return false;
        }

        totalSent += static_cast<std::size_t>(sent);
    }

    return true;
}

bool sendLine(int socketFd, const std::string& message) {
    return sendAll(socketFd, Protocol::makeMessage(message));
}

std::vector<int> parseBoard(const std::string& message) {
    std::vector<int> board;
    std::stringstream stream(message);
    std::string value;

    while (std::getline(stream, value, ',')) {
        try {
            std::size_t position = 0;
            int number = std::stoi(value, &position);

            if (position != value.size()) {
                return {};
            }

            board.push_back(number);
        } catch (...) {
            return {};
        }
    }

    if (board.size() != 25) {
        return {};
    }

    return board;
}

int main() {
    int socketFd = socket(AF_INET, SOCK_STREAM, 0);

    if (socketFd < 0) {
        std::cerr << "Socket creation failed.\n";
        return 1;
    }

    sockaddr_in serverAddress{};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(PORT);

    if (inet_pton(AF_INET, "127.0.0.1",
                  &serverAddress.sin_addr) <= 0) {
        std::cerr << "Invalid server address.\n";
        close(socketFd);
        return 1;
    }

    if (connect(
            socketFd,
            reinterpret_cast<sockaddr*>(&serverAddress),
            sizeof(serverAddress)) < 0) {
        std::cerr << "Connection failed. Start the server first.\n";
        close(socketFd);
        return 1;
    }

    TerminalMode terminalMode;
    TerminalUI ui;

    int myPlayer = 0;
    int currentPlayer = 0;
    int numbersCalled = 0;

    bool running = true;
    bool myTurn = false;
    bool inRematchMenu = false;
    bool waitingForRematch = false;

    int rematchSelection = 1;

    std::string receivedData;
    std::string numberInput;

    // Clear the typed number and redraw the input prompt.
    auto resetNumberInput = [&]() {
        numberInput.clear();
        ui.clearInputPrompt();
        ui.showInputPrompt();
    };

    // Submit a move.
    auto submitMove = [&](int number) {
        if (number == 0) {
            if (!numberInput.empty()) {
                resetNumberInput();
                ui.showMessage("Enter a number from 1 to 25.");
            } else {
                ui.showMessage("Select an uncalled number.");
            }
            return;
        }

        if (number < 1 || number > 25) {
            resetNumberInput();
            ui.showMessage("Enter a number from 1 to 25.");
            return;
        }

        if (!sendLine(socketFd, "MOVE:" + std::to_string(number))) {
            running = false;
            return;
        }

        numberInput.clear();

        myTurn = false;

        ui.clearInputPrompt();
        ui.showMessage("");
        ui.setStatus("MOVE SENT");
    };

    auto handleServerMessage = [&](const std::string& message) {
        if (message.rfind("WELCOME:", 0) == 0) {
            myPlayer = std::stoi(message.substr(8));
            ui.setPlayer(myPlayer);

        } else if (message == "WAITING_FOR_PLAYER_2") {
            std::cout << "Waiting for Player 2 to connect...\n";
            std::cout.flush();

        } else if (message.rfind("BOARD:", 0) == 0) {
            std::vector<int> board = parseBoard(message.substr(6));

            if (board.size() == 25) {
                ui.draw(board);
            }

        } else if (message.rfind("PLAYER_MOVED:", 0) == 0) {
            std::stringstream stream(message.substr(13));
            std::string playerText;
            std::string numberText;

            if (std::getline(stream, playerText, ':') &&
                std::getline(stream, numberText)) {
                int player = std::stoi(playerText);
                int number = std::stoi(numberText);

                ui.markNumber(number);
                ui.showMessage("");
                ui.clearInputPrompt();

                numberInput.clear();

                ++numbersCalled;
                ui.updateNumbersCalled(numbersCalled);
                ui.setLastMove(player, number);
            }

        } else if (message.rfind("LINES:", 0) == 0) {
            std::stringstream stream(message.substr(6));
            std::string playerText;
            std::string countText;

            if (std::getline(stream, playerText, ':') &&
                std::getline(stream, countText)) {
                int player = std::stoi(playerText);
                int count = std::stoi(countText);

                if (player == myPlayer) {
                    ui.updateCompletedLines(count);
                }
            }

        } else if (message.rfind("TURN:", 0) == 0) {
            currentPlayer = std::stoi(message.substr(5));
            myTurn = (currentPlayer == myPlayer);

            if (!inRematchMenu) {
                numberInput.clear();

                ui.clearInputPrompt();
                ui.clearSelection();
                ui.showMessage("");
                ui.setStatus(myTurn ? "YOUR TURN" : "OPPONENT'S TURN");
            }

        } else if (message == "INVALID_MOVE") {
            myTurn = true;

            resetNumberInput();

            ui.clearSelection();
            ui.setStatus("YOUR TURN");
            ui.showMessage("Invalid or already-called number.");

        } else if (message == "NOT_YOUR_TURN") {
            myTurn = false;
            ui.showMessage("Wait for your turn.");

        } else if (message.rfind("WINNER:", 0) == 0) {
            int winner = std::stoi(message.substr(7));

            myTurn = false;
            inRematchMenu = true;
            waitingForRematch = false;
            rematchSelection = 1;
            numberInput.clear();

            ui.showGameOver(winner);

        } else if (message == "REMATCH_WAIT") {
            waitingForRematch = true;
            inRematchMenu = false;

            ui.showRematchWaiting();

        } else if (message == "NEW_GAME") {
            inRematchMenu = false;
            waitingForRematch = false;
            myTurn = false;
            numbersCalled = 0;
            numberInput.clear();

            ui.resetForNewGame();

        } else if (message == "SESSION_END") {
            running = false;

            std::cout << "\033[2J\033[H";
            std::cout << "Game session ended.\n";
            std::cout.flush();

        } else if (message == "SERVER_SHUTDOWN") {
            running = false;

            std::cout << "\033[2J\033[H";
            std::cout << "Server disconnected.\n";
            std::cout.flush();

        } else if (message.rfind("MESSAGE:", 0) == 0) {
            ui.showMessage(message.substr(8));

        } else if (message == "UNKNOWN_COMMAND") {
            ui.showMessage("Unknown command.");
        }
    };

    while (running) {
        pollfd descriptors[2]{};

        descriptors[0].fd = socketFd;
        descriptors[0].events = POLLIN;

        descriptors[1].fd = STDIN_FILENO;
        descriptors[1].events =
            (myTurn || inRematchMenu) ? POLLIN : 0;

        int result = poll(descriptors, 2, -1);

        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }

            break;
        }

        if (descriptors[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            running = false;
            break;
        }

        if (descriptors[0].revents & POLLIN) {
            char buffer[BUFFER_SIZE];

            ssize_t bytesReceived = recv(
                socketFd,
                buffer,
                sizeof(buffer),
                0
            );

            if (bytesReceived <= 0) {
                running = false;
                break;
            }

            receivedData.append(
                buffer,
                static_cast<std::size_t>(bytesReceived)
            );

            std::size_t newlinePosition;

            while ((newlinePosition = receivedData.find('\n')) !=
                   std::string::npos) {
                std::string message =
                    receivedData.substr(0, newlinePosition);

                receivedData.erase(0, newlinePosition + 1);

                if (!message.empty() && message.back() == '\r') {
                    message.pop_back();
                }

                handleServerMessage(message);

                if (!running) {
                    break;
                }
            }
        }

        if (!running || !(descriptors[1].revents & POLLIN)) {
            continue;
        }

        char key = '\0';

        if (read(STDIN_FILENO, &key, 1) <= 0) {
            continue;
        }

        // Rematch menu controls.
        if (inRematchMenu) {
            if (waitingForRematch) {
                continue;
            }

            if (key == 27) {
                char arrow = readArrowKey();

                if (arrow == 'A' || arrow == 'B' ||
                    arrow == 'C' || arrow == 'D') {
                    rematchSelection =
                        (rematchSelection == 1) ? 2 : 1;

                    ui.showRematchMenu(rematchSelection);
                }

            } else if (key == '1') {
                rematchSelection = 1;
                ui.showRematchMenu(rematchSelection);

            } else if (key == '2') {
                rematchSelection = 2;
                ui.showRematchMenu(rematchSelection);

            } else if (key == '\r' || key == '\n' || key == ' ') {
                if (rematchSelection == 1) {
                    if (sendLine(socketFd, "REMATCH")) {
                        waitingForRematch = true;
                        inRematchMenu = false;
                        ui.showRematchWaiting();
                    } else {
                        running = false;
                    }
                } else {
                    sendLine(socketFd, "EXIT");
                    running = false;
                }
            }

            continue;
        }

        if (!myTurn) {
            continue;
        }

        // Arrow-key navigation.
        if (key == 27) {
            char arrow = readArrowKey();

            numberInput.clear();
            ui.clearInputPrompt();
            ui.showInputPrompt();
            ui.showMessage("");

            if (arrow == 'A') {
                ui.moveSelection(-1, 0);
            } else if (arrow == 'B') {
                ui.moveSelection(1, 0);
            } else if (arrow == 'C') {
                ui.moveSelection(0, 1);
            } else if (arrow == 'D') {
                ui.moveSelection(0, -1);
            }

            continue;
        }

        // Direct number input.
        if (key >= '0' && key <= '9') {
            if (numberInput.size() < 2) {
                numberInput.push_back(key);
                ui.showInputPrompt(numberInput);
                ui.showMessage("");
            }

        // Backspace.
        } else if (key == 127 || key == 8 || key == '\b') {
            if (!numberInput.empty()) {
                numberInput.pop_back();
                ui.showInputPrompt(numberInput);
                ui.showMessage("");
            }

        // Enter or Space.
        } else if (key == '\r' || key == '\n' || key == ' ') {
            if (!numberInput.empty()) {
                try {
                    std::size_t position = 0;
                    int number = std::stoi(numberInput, &position);

                    if (position != numberInput.size()) {
                        resetNumberInput();
                        ui.showMessage("Invalid number.");
                    } else {
                        submitMove(number);
                    }
                } catch (...) {
                    resetNumberInput();
                    ui.showMessage("Invalid number.");
                }
            } else {
                submitMove(ui.getSelectedNumber());
            }

        // Quit.
        } else if (key == 'q' || key == 'Q') {
            sendLine(socketFd, "QUIT");
            running = false;
        }
    }

    terminalMode.restore();
    close(socketFd);

    std::cout << "\033[0m\033[?25h";
    std::cout << "\033[2J\033[H";
    std::cout.flush();

    return 0;
}
