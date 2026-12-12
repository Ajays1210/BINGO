
#include <iostream>
#include <string>
#include <sstream>
#include <cstring>
#include <cerrno>
#include <poll.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "../common/Game.h"
#include "../common/Protocol.h"

constexpr int PORT = 4000;
constexpr int PLAYER_COUNT = 2;
constexpr int BUFFER_SIZE = 1024;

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

bool broadcast(
    const int clientSockets[PLAYER_COUNT],
    const std::string& message
) {
    bool success = true;

    for (int i = 0; i < PLAYER_COUNT; ++i) {
        if (clientSockets[i] >= 0) {
            if (!sendLine(clientSockets[i], message)) {
                success = false;
            }
        }
    }

    return success;
}

std::string createBoardMessage(const Game& game) {
    std::string message = "BOARD:";

    const auto& board = game.getBoard();

    for (std::size_t i = 0; i < board.size(); ++i) {
        message += std::to_string(board[i]);

        if (i + 1 < board.size()) {
            message += ",";
        }
    }

    return message;
}

bool parseMove(const std::string& text, int& number) {
    if (text.empty()) {
        return false;
    }

    try {
        std::size_t position = 0;
        number = std::stoi(text, &position);

        return position == text.size();
    } catch (...) {
        return false;
    }
}

int main() {
    int serverSocket = socket(AF_INET, SOCK_STREAM, 0);

    if (serverSocket < 0) {
        std::cerr << "Socket creation failed.\n";
        return 1;
    }

    int reuseAddress = 1;

    if (setsockopt(
            serverSocket,
            SOL_SOCKET,
            SO_REUSEADDR,
            &reuseAddress,
            sizeof(reuseAddress)) < 0) {
        std::cerr << "SO_REUSEADDR failed.\n";
        close(serverSocket);
        return 1;
    }

    sockaddr_in serverAddress{};
    serverAddress.sin_family = AF_INET;
    serverAddress.sin_addr.s_addr = INADDR_ANY;
    serverAddress.sin_port = htons(PORT);

    if (bind(
            serverSocket,
            reinterpret_cast<sockaddr*>(&serverAddress),
            sizeof(serverAddress)) < 0) {
        std::cerr << "Bind failed. Is the port already in use?\n";
        close(serverSocket);
        return 1;
    }

    if (listen(serverSocket, PLAYER_COUNT) < 0) {
        std::cerr << "Listen failed.\n";
        close(serverSocket);
        return 1;
    }

    std::cout << "BINGO server waiting for two players on port "
              << PORT << "...\n";

    int clientSockets[PLAYER_COUNT] = {-1, -1};

    for (int i = 0; i < PLAYER_COUNT; ++i) {
        sockaddr_in clientAddress{};
        socklen_t clientLength = sizeof(clientAddress);

        clientSockets[i] = accept(
            serverSocket,
            reinterpret_cast<sockaddr*>(&clientAddress),
            &clientLength
        );

        if (clientSockets[i] < 0) {
            std::cerr << "Client connection failed.\n";

            for (int j = 0; j < PLAYER_COUNT; ++j) {
                if (clientSockets[j] >= 0) {
                    close(clientSockets[j]);
                }
            }

            close(serverSocket);
            return 1;
        }

        sendLine(clientSockets[i], "WELCOME:" + std::to_string(i + 1));

        std::cout << "Player " << i + 1 << " connected.\n";

        if (i == 0) {
            sendLine(clientSockets[i], "WAITING_FOR_PLAYER_2");
        }
    }

    Game playerGames[PLAYER_COUNT];

    bool calledNumbers[26]{};
    bool rematchVotes[PLAYER_COUNT]{};

    int currentPlayer = 1;
    int numbersCalled = 0;

    bool gameRunning = true;
    bool gameOver = false;

    std::string receivedData[PLAYER_COUNT];

    for (int i = 0; i < PLAYER_COUNT; ++i) {
        sendLine(clientSockets[i], createBoardMessage(playerGames[i]));
    }

    broadcast(clientSockets, "TURN:1");

    while (gameRunning) {
        pollfd descriptors[PLAYER_COUNT]{};

        for (int i = 0; i < PLAYER_COUNT; ++i) {
            descriptors[i].fd = clientSockets[i];
            descriptors[i].events = POLLIN;
        }

        int pollResult = poll(descriptors, PLAYER_COUNT, -1);

        if (pollResult < 0) {
            if (errno == EINTR) {
                continue;
            }

            break;
        }

        for (int i = 0; i < PLAYER_COUNT && gameRunning; ++i) {
            if (descriptors[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                gameRunning = false;
                break;
            }

            if (!(descriptors[i].revents & POLLIN)) {
                continue;
            }

            char buffer[BUFFER_SIZE];

            ssize_t bytesReceived = recv(
                clientSockets[i],
                buffer,
                sizeof(buffer),
                0
            );

            if (bytesReceived <= 0) {
                gameRunning = false;
                break;
            }

            receivedData[i].append(
                buffer,
                static_cast<std::size_t>(bytesReceived)
            );

            std::size_t newlinePosition;

            while ((newlinePosition = receivedData[i].find('\n')) !=
                   std::string::npos && gameRunning) {
                std::string message =
                    receivedData[i].substr(0, newlinePosition);

                receivedData[i].erase(0, newlinePosition + 1);

                if (!message.empty() && message.back() == '\r') {
                    message.pop_back();
                }

                if (message == "QUIT" || message == "EXIT") {
                    broadcast(clientSockets, "SESSION_END");
                    gameRunning = false;
                    break;
                }

                if (gameOver) {
                    if (message == "REMATCH") {
                        if (!rematchVotes[i]) {
                            rematchVotes[i] = true;

                            sendLine(clientSockets[i], "REMATCH_WAIT");
                        }

                        if (rematchVotes[0] && rematchVotes[1]) {
                            playerGames[0] = Game();
                            playerGames[1] = Game();

                            std::memset(calledNumbers, 0, sizeof(calledNumbers));

                            numbersCalled = 0;
                            currentPlayer = 1;

                            rematchVotes[0] = false;
                            rematchVotes[1] = false;

                            gameOver = false;

                            broadcast(clientSockets, "NEW_GAME");

                            for (int player = 0;
                                 player < PLAYER_COUNT;
                                 ++player) {
                                sendLine(
                                    clientSockets[player],
                                    createBoardMessage(playerGames[player])
                                );
                            }

                            broadcast(clientSockets, "TURN:1");
                        }
                    } else if (message == "MOVE:") {
                        sendLine(clientSockets[i], "UNKNOWN_COMMAND");
                    } else {
                        sendLine(clientSockets[i], "UNKNOWN_COMMAND");
                    }

                    continue;
                }

                if (message.rfind("MOVE:", 0) != 0) {
                    sendLine(clientSockets[i], "UNKNOWN_COMMAND");
                    continue;
                }

                if (i + 1 != currentPlayer) {
                    sendLine(clientSockets[i], "NOT_YOUR_TURN");
                    continue;
                }

                int number = 0;

                if (!parseMove(message.substr(5), number) ||
                    number < 1 ||
                    number > 25 ||
                    calledNumbers[number]) {
                    sendLine(clientSockets[i], "INVALID_MOVE");
                    continue;
                }

                calledNumbers[number] = true;
                ++numbersCalled;

                for (int player = 0; player < PLAYER_COUNT; ++player) {
                    playerGames[player].markNumber(number);
                }

                broadcast(
                    clientSockets,
                    "PLAYER_MOVED:" +
                    std::to_string(currentPlayer) + ":" +
                    std::to_string(number)
                );

                for (int player = 0; player < PLAYER_COUNT; ++player) {
                    broadcast(
                        clientSockets,
                        "LINES:" +
                        std::to_string(player + 1) + ":" +
                        std::to_string(
                            playerGames[player].countCompletedLines()
                        )
                    );
                }

                if (playerGames[i].checkWinner()) {
                    broadcast(
                        clientSockets,
                        "WINNER:" + std::to_string(currentPlayer)
                    );

                    gameOver = true;
                    rematchVotes[0] = false;
                    rematchVotes[1] = false;

                    break;
                }

                currentPlayer = (currentPlayer == 1) ? 2 : 1;

                broadcast(
                    clientSockets,
                    "TURN:" + std::to_string(currentPlayer)
                );
            }
        }
    }

    broadcast(clientSockets, "SERVER_SHUTDOWN");

    for (int i = 0; i < PLAYER_COUNT; ++i) {
        if (clientSockets[i] >= 0) {
            close(clientSockets[i]);
        }
    }

    close(serverSocket);

    std::cout << "BINGO server stopped.\n";

    return 0;
}
