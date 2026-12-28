#include "ClientConnection.h"

#include "ClientInput.h"
#include "ClientRequests.h"
#include "bingo/network/Discovery.h"
#include "bingo/protocol/Payloads.h"
#include "bingo/network/Port.h"
#include "bingo/platform/TerminalInput.h"

#include <chrono>
#include <csignal>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>

ClientConnection::ClientConnection()
    : tcpConnection(
          std::make_shared<bingo::network::TcpConnection>(ioContext)),
      signals(ioContext, SIGINT, SIGTERM) {
}

ConnectionStartResult ClientConnection::start(
    int argc,
    char* argv[],
    const std::shared_ptr<ClientMessageQueue>& messages
) {
    std::uint16_t port = 4000;

    if (argc > 3 ||
        (argc == 3 && !bingo::network::parsePort(argv[2], port))) {
        std::cerr << "Usage: bingo_client [SERVER_IP] [PORT]\n";
        return {false, 1, 0};
    }

    // Start signal handling before requesting any terminal input.
    const std::weak_ptr<ClientMessageQueue> weakMessages = messages;

    signals.async_wait(
        [this, weakMessages](
            const boost::system::error_code& error,
            int signal
        ) {
            if (error) {
                return;
            }

            (void)signal;

            if (const auto queue = weakMessages.lock()) {
                {
                    std::lock_guard<std::mutex> lock(queue->mutex);

                    queue->stopped = true;
                    queue->inputAvailable = false;
                }

                queue->condition.notify_all();
            }

            // Interrupt pending connection, send, and receive operations.
            (void)tcpConnection->asyncClose();
        }
    );

    ioWork.emplace(boost::asio::make_work_guard(ioContext));

    ioThread = std::thread([this]() {
        ioContext.run();
    });

    asyncStarted = true;

    const auto getStartupInputState = [&]() {
        std::lock_guard<std::mutex> lock(messages->mutex);

        return messages->stopped
            ? bingo::platform::InputState::STOP
            : bingo::platform::InputState::ENABLED;
    };

    bingo::platform::TerminalInput terminalInput;

    const auto playerNameInput = terminalInput.readLine(
        "Enter your player name: ",
        getStartupInputState,
        {},
        true
    );

    if (!playerNameInput.has_value()) {
        return {false, 130, 0};
    }

    const std::string playerName = *playerNameInput;

    if (playerName.empty()) {
        throw std::runtime_error("Player name cannot be empty");
    }

    if (playerName.size() >
        bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
        std::cerr << "Player name cannot exceed "
                  << bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH
                  << " characters.\n";
        return {false, 1, 0};
    }

    std::cout << "\nConnecting to BINGO Server...\n";

    std::string serverAddress;

    if (argc >= 2) {
        serverAddress = argv[1];
    } else {
        const auto serverAddressInput = terminalInput.readLine(
            "\nEnter BINGO Server IP address "
            "(press Enter to search the network): ",
            getStartupInputState,
            {},
            true
        );

        if (!serverAddressInput.has_value()) {
            return {false, 130, 0};
        }

        serverAddress = *serverAddressInput;

        if (serverAddress.empty()) {
            std::cout << "Searching for a server...\n";

            if (const auto found = bingo::network::discoverServer()) {
                serverAddress = found->host;
                port = found->port;
            }
            else {
                std::cout << "None found. Trying this computer.\n";
                serverAddress = "127.0.0.1";
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(messages->mutex);

        if (messages->stopped) {
            return {false, 130, 0};
        }
    }

    std::cout << "\nConnecting to BINGO Server at "
              << serverAddress << ":" << port << "...\n";

    auto connectPromise = std::make_shared<
        std::promise<boost::system::error_code>>();

    auto connectFuture = connectPromise->get_future();

    tcpConnection->asyncConnect(
        serverAddress,
        port,
        [connectPromise](const boost::system::error_code& error) {
            connectPromise->set_value(error);
        }
    );

    if (connectFuture.wait_for(std::chrono::seconds(15)) !=
        std::future_status::ready) {
        throw std::runtime_error("Timed out connecting to BINGO Server");
    }

    const auto connectError = connectFuture.get();

    if (connectError) {
        {
            std::lock_guard<std::mutex> lock(messages->mutex);

            if (messages->stopped) {
                return {false, 130, 0};
            }
        }

        throw boost::system::system_error(connectError);
    }

    {
        std::lock_guard<std::mutex> lock(messages->mutex);

        if (messages->stopped) {
            return {false, 130, 0};
        }
    }

    std::cout << "Connected to BINGO Server!\n";

    bingo::protocol::Message connectMessage;

    connectMessage.type = bingo::protocol::MessageType::CONNECT;
    connectMessage.requestId = 1;
    connectMessage.payload =
        bingo::protocol::ConnectRequest{playerName}.toJson();

    sendAsyncAndWait(tcpConnection, connectMessage);

    std::cout << "CONNECT message sent successfully!\n";
    std::cout << "\nWaiting for server response...\n";

    receiver = makeClientReceiveLoop(tcpConnection, messages);
    startClientReceiveLoop(receiver);

    const auto connectResponse = waitForResponse(*messages, 1);

    if (connectResponse.type !=
        bingo::protocol::MessageType::CONNECTED) {
        throw std::runtime_error(
            "Server did not send CONNECTED response"
        );
    }

    const auto connected =
        bingo::protocol::ConnectedResponse::fromJson(
            connectResponse.payload
        );

    if (!connected) {
        throw std::runtime_error("Invalid CONNECTED response payload");
    }

    const std::uint64_t playerId = connected->playerId;

    std::cout << "\nSuccessfully connected to BINGO Server!\n";
    std::cout << "Player ID: " << playerId << '\n';

    std::cout << "Player name: "
              << connectResponse.payload.at("player_name")
                     .get<std::string>()
              << '\n';

    return {true, 0, playerId};
}

const std::shared_ptr<bingo::network::TcpConnection>&
ClientConnection::connection() const {
    return tcpConnection;
}