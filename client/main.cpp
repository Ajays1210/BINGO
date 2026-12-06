
#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <string>

int main() {
    // ---------- Create client socket ----------
    int clientSocket = socket(AF_INET, SOCK_STREAM, 0);

    if (clientSocket == -1) {
        std::cerr << "Socket creation failed!\n";
        return 1;
    }

    std::cout << "Client socket created successfully!\n";

    // ---------- Configure server address ----------
    struct sockaddr_in serverAddress{};

    serverAddress.sin_family = AF_INET;
    serverAddress.sin_port = htons(4000);

    inet_pton(AF_INET, "127.0.0.1", &serverAddress.sin_addr);

    // ---------- Connect to server ----------
    if (connect(clientSocket,
                reinterpret_cast<struct sockaddr*>(&serverAddress),
                sizeof(serverAddress)) == -1) {
        std::cerr << "Connection failed!\n";
        close(clientSocket);
        return 1;
    }

    std::cout << "Connected to server successfully!\n";

    // ---------- Send moves and receive responses ----------
    std::string input;
    std::string responseBuffer;
    char receiveBuffer[1024];

    while (true) {
        std::cout << "\nEnter a number (1-25) or q to quit: ";
        std::getline(std::cin, input);

        if (input == "q") {
            break;
        }

        std::string message = "MOVE:" + input + "\n";

        ssize_t bytesSent = send(
            clientSocket,
            message.c_str(),
            message.size(),
            0
        );

        if (bytesSent == -1) {
            std::cerr << "Message sending failed!\n";
            break;
        }

        // Wait for the server's response
        bool responseReceived = false;

        while (!responseReceived) {
            int bytesReceived = recv(
                clientSocket,
                receiveBuffer,
                sizeof(receiveBuffer),
                0
            );

            if (bytesReceived <= 0) {
                std::cout << "Server disconnected!\n";
                close(clientSocket);
                return 1;
            }

            responseBuffer.append(receiveBuffer, bytesReceived);

            size_t position = responseBuffer.find('\n');

            if (position != std::string::npos) {
                std::string response =
                    responseBuffer.substr(0, position);

                responseBuffer.erase(0, position + 1);

                std::cout << "Server response: "
                          << response << "\n";

                responseReceived = true;
            }
        }
    }

    // ---------- Close connection ----------
    close(clientSocket);

    std::cout << "Disconnected from server.\n";

    return 0;
}
