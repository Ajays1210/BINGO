
#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <string>
#include <cstring>
#include <poll.h>
#include <exception>

#include "../common/Game.h"

int main() {
    // ---------- Create server socket ----------
    int serverSocket = socket(AF_INET, SOCK_STREAM, 0);

    if (serverSocket == -1) {
        std::cerr << "Socket creation failed!\n";
        return 1;
    }

    int reuseAddress = 1;
    setsockopt(serverSocket, SOL_SOCKET, SO_REUSEADDR,
               &reuseAddress, sizeof(reuseAddress));

    // ---------- Create both player boards ----------
    Game player1Game;
    Game player2Game;

    std::cout << "\nPlayer 1 board:\n";
    player1Game.displayBoard();

    std::cout << "\nPlayer 2 board:\n";
    player2Game.displayBoard();

    // ---------- Configure server address ----------
    struct sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(4000);
    inet_pton(AF_INET, "127.0.0.1", &serverAddress.sin_addr);

    // ---------- Bind socket ----------
    if (bind(serverSocket,
             reinterpret_cast<struct sockaddr*>(&serverAddress),
             sizeof(serverAddress)) == -1) {
        std::cerr << "Bind failed!\n";
        close(serverSocket);
        return 1;
    }

    std::cout << "Server address bound successfully!\n";

    // ---------- Start listening ----------
    if (listen(serverSocket, 5) == -1) {
        std::cerr << "Listen failed!\n";
        close(serverSocket);
        return 1;
    }

    std::cout << "Server is listening...\n";

    // ---------- Accept two clients ----------
    int clientSockets[2];
    struct pollfd clientPolls[2]{};

    for (int i = 0; i < 2; ++i) {
        std::cout << "Waiting for Player " << i + 1 << "...\n";

        clientSockets[i] = accept(serverSocket, nullptr, nullptr);

        if (clientSockets[i] == -1) {
            std::cerr << "Accept failed!\n";

            for (int j = 0; j < i; ++j) {
                close(clientSockets[j]);
            }

            close(serverSocket);
            return 1;
        }

        clientPolls[i].fd = clientSockets[i];
        clientPolls[i].events = POLLIN;

        std::cout << "Player " << i + 1 << " connected!\n";
    }

    // ---------- Prepare game state ----------
    std::string messageBuffers[2];
    char receiveBuffer[1024];

    bool calledNumbers[26] = {};
    int currentPlayer = 1;
    bool gameOver = false;

    // ---------- Monitor both clients ----------
    while (!gameOver) {
        int pollResult = poll(clientPolls, 2, -1);

        if (pollResult == -1) {
            std::cerr << "Poll failed!\n";
            break;
        }

        for (int i = 0; i < 2; ++i) {
            if (clientPolls[i].revents & POLLIN) {
                int bytesReceived = recv(
                    clientSockets[i],
                    receiveBuffer,
                    sizeof(receiveBuffer),
                    0
                );

                if (bytesReceived <= 0) {
                    if (bytesReceived == 0) {
                        std::cout << "Player " << i + 1
                                  << " disconnected. Game over!\n";
                    } else {
                        std::cerr << "Receive failed!\n";
                    }

                    gameOver = true;
                    break;
                }

                messageBuffers[i].append(
                    receiveBuffer,
                    bytesReceived
                );

                // Process every complete newline-terminated message
                size_t position;

                while ((position = messageBuffers[i].find('\n'))
                       != std::string::npos) {

                    std::string message =
                        messageBuffers[i].substr(0, position);

                    std::string response;

                    std::cout << "\nPlayer " << i + 1
                              << " sent: " << message << "\n";

                    // ---------- Process MOVE command ----------
                    if (message.find("MOVE:") == 0) {

                        if (i + 1 != currentPlayer) {
                            std::cout << "Not Player "
                                      << i + 1 << "'s turn!\n";

                            response = "NOT_YOUR_TURN\n";
                        } else {
                            std::string numberText = message.substr(5);

                            try {
                                size_t charactersUsed = 0;
                                int number = std::stoi(
                                    numberText,
                                    &charactersUsed
                                );

                                if (charactersUsed != numberText.size()) {
                                    std::cout << "Invalid move format!\n";
                                    response = "INVALID_MOVE\n";
                                } else if (number < 1 || number > 25 ||
                                           calledNumbers[number]) {
                                    std::cout << "Invalid or already "
                                                 "called number!\n";
                                    response = "INVALID_MOVE\n";
                                } else {
                                    calledNumbers[number] = true;

                                    player1Game.markNumber(number);
                                    player2Game.markNumber(number);

                                    std::cout << "Number " << number
                                              << " marked on both boards!\n";

                                    response = "MOVE_ACCEPTED:" +
                                               std::to_string(number) + "\n";

                                    currentPlayer =
                                        (currentPlayer == 1) ? 2 : 1;

                                    std::cout << "Now Player "
                                              << currentPlayer
                                              << "'s turn!\n";

                                    std::cout << "\nPlayer 1 board:\n";
                                    player1Game.displayBoard();

                                    std::cout << "\nPlayer 2 board:\n";
                                    player2Game.displayBoard();
                                }
                            } catch (const std::exception&) {
                                std::cout << "Invalid number received!\n";
                                response = "INVALID_MOVE\n";
                            }
                        }
                    } else {
                        std::cout << "Unknown command received!\n";
                        response = "UNKNOWN_COMMAND\n";
                    }

                    // ---------- Send response to the requesting client ----------
                    ssize_t bytesSent = send(
                        clientSockets[i],
                        response.c_str(),
                        response.size(),
                        0
                    );

                    if (bytesSent == -1) {
                        std::cerr << "Response sending failed!\n";
                        gameOver = true;
                        break;
                    }

                    std::cout << "Response sent: " << response;

                    // Remove the processed message from the buffer
                    messageBuffers[i].erase(0, position + 1);

                    if (gameOver) {
                        break;
                    }
                }
            } else if (clientPolls[i].revents &
                       (POLLHUP | POLLERR | POLLNVAL)) {
                std::cout << "Player " << i + 1
                          << " disconnected. Game over!\n";

                gameOver = true;
                break;
            }

            if (gameOver) {
                break;
            }
        }
    }

    // ---------- Close sockets ----------
    for (int i = 0; i < 2; ++i) {
        close(clientSockets[i]);
    }

    close(serverSocket);

    std::cout << "Server closed.\n";

    return 0;
}
