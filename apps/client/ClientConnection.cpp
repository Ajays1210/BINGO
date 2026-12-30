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
#include <filesystem>
#include <fstream>
#include <functional>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

ClientConnection::ClientConnection()
    : tcpConnection(
          std::make_shared<bingo::network::TcpConnection>(ioContext)),
      signals(ioContext, SIGINT, SIGTERM) {
}

namespace {

std::filesystem::path sessionFilePath(
    const std::string& server, std::uint16_t port, const std::string& name
) {
    const std::string file = "session-" + std::to_string(std::hash<std::string>{}(
        server + '\n' + std::to_string(port) + '\n' + name)) + ".txt";
#ifdef _WIN32
    const char* base = std::getenv("APPDATA");
    if (base == nullptr || *base == '\0') return {};
    return std::filesystem::path(base) / "BINGO" / file;
#else
    const char* base = std::getenv("HOME");
    if (base == nullptr || *base == '\0') return {};
    return std::filesystem::path(base) / ".config" / "bingo" / file;
#endif
}

std::string loadResumeToken(
    const std::string& server, std::uint16_t port, const std::string& name
) {
    const auto path = sessionFilePath(server, port, name);
    if (path.empty()) return {};
    std::ifstream input(path);
    std::string savedServer, savedName, token;
    unsigned savedPort = 0;
    if (!std::getline(input, savedServer) || !(input >> savedPort)) return {};
    input.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    if (!std::getline(input, savedName) || !std::getline(input, token)) return {};
    return savedServer == server && savedPort == port && savedName == name
        ? token : std::string{};
}

void saveResumeToken(
    const std::string& server, std::uint16_t port,
    const std::string& name, const std::string& token
) {
    const auto path = sessionFilePath(server, port, name);
    if (path.empty() || token.empty()) return;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return;
    {
        std::ofstream output(path, std::ios::trunc);
        if (!output) return;
        output << server << '\n' << port << '\n' << name << '\n' << token << '\n';
    }
    std::filesystem::permissions(
        path, std::filesystem::perms::owner_read |
              std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace, error
    );
}

} // namespace

ConnectionStartResult ClientConnection::start(
    int argc,
    char* argv[],
    const std::shared_ptr<ClientMessageQueue>& messages
) {
    std::uint16_t port = 4000;

    if (argc > 3 ||
        (argc == 3 && !bingo::network::parsePort(argv[2], port))) {
        std::cerr << "Usage: bingo_client [SERVER_IP] [PORT]\n";
        return {false, 1, 0, {}, false};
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

            // Ctrl+C is a deliberate exit, so leave the room before closing.
            if (authenticated) {
                bingo::protocol::Message leave;
                leave.type = bingo::protocol::MessageType::LEAVE_ROOM;
                leave.requestId = 0x7fffffff;
                tcpConnection->asyncSendMessage(
                    leave,
                    [connection = tcpConnection](
                        const boost::system::error_code&) {
                        (void)connection->asyncClose();
                    });
            }

            if (const auto queue = weakMessages.lock()) {
                {
                    std::lock_guard<std::mutex> lock(queue->mutex);

                    queue->stop();
                }

                queue->condition.notify_all();
            }

            // Interrupt pending connection, send, and receive operations.
            if (!authenticated) {
                (void)tcpConnection->asyncClose();
            }
        }
    );

    ioWork.emplace(boost::asio::make_work_guard(ioContext));

    ioThread = std::thread([this]() {
        ioContext.run();
    });

    asyncStarted = true;

    const auto getStartupInputState = [&]() {
        std::lock_guard<std::mutex> lock(messages->mutex);

        return messages->isStopped()
            ? bingo::platform::InputState::STOP
            : bingo::platform::InputState::ENABLED;
    };

    bingo::platform::TerminalInput terminalInput;

    std::string playerName;

    while (true) {
        const auto playerNameInput = terminalInput.readLine(
            "Enter your player name: ",
            getStartupInputState,
            {},
            true
        );

        if (!playerNameInput.has_value()) {
            return {false, 130, 0, {}, false};
        }

        playerName = *playerNameInput;

        if (playerName.empty()) {
            std::cout << "Player name cannot be empty.\n";
        }
        else if (playerName.size() >
                 bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH) {
            std::cout << "Player name cannot exceed "
                      << bingo::protocol::Message::MAX_PLAYER_NAME_LENGTH
                      << " characters.\n";
        }
        else {
            break;
        }
    }

    const auto isStopped = [&]() {
        std::lock_guard<std::mutex> lock(messages->mutex);
        return messages->isStopped();
    };

    const std::uint16_t requestedPort = port;
    std::string serverAddress;

    // An address typed at the prompt can be corrected, so keep asking until
    // one works. An address from the command line fails at once.
    while (true) {
        port = requestedPort;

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
                return {false, 130, 0, {}, false};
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

        if (isStopped()) {
            return {false, 130, 0, {}, false};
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

        boost::system::error_code connectError =
            boost::asio::error::timed_out;

        if (connectFuture.wait_for(std::chrono::seconds(15)) ==
            std::future_status::ready) {
            connectError = connectFuture.get();
        }

        if (isStopped()) {
            return {false, 130, 0, {}, false};
        }

        if (!connectError) {
            break;
        }

        if (argc >= 2) {
            throw boost::system::system_error(connectError);
        }

        std::cout << "Could not connect: " << connectError.message() << '\n';

        // The old socket may still be connecting. Replace it on the I/O
        // thread, which is also where the signal handler reads it.
        std::promise<void> replaced;
        boost::asio::post(ioContext, [this, &replaced]() {
            (void)tcpConnection->asyncClose();
            tcpConnection =
                std::make_shared<bingo::network::TcpConnection>(ioContext);
            replaced.set_value();
        });
        replaced.get_future().wait();
    }

    std::cout << "Connected to BINGO Server!\n";

    const std::string resumeToken =
        loadResumeToken(serverAddress, port, playerName);

    bingo::protocol::Message connectMessage;

    connectMessage.type = bingo::protocol::MessageType::CONNECT;
    connectMessage.requestId = 1;
    connectMessage.payload =
        bingo::protocol::ConnectRequest{playerName,
            resumeToken.empty() ? std::nullopt
                                : std::optional<std::string>(resumeToken)
        }.toJson();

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

    authenticated = true;

    const std::uint64_t playerId = connected->playerId;
    if (connected->resumeToken) {
        saveResumeToken(
            serverAddress, port, playerName, *connected->resumeToken
        );
    }

    std::cout << "\nSuccessfully connected to BINGO Server!\n";
    if (connected->resumed) {
        std::cout << "Previous game session restored.\n";
    }
    else if (!resumeToken.empty() && !connected->resumeToken) {
        std::cout << "Your earlier session is still connected, so this is a "
                     "new one. If that connection was lost, restart the client "
                     "in a few seconds to resume it.\n";
    }
    // Let the restored room or game arrive before drawing any menu.
    if (connected->resumed) {
        std::unique_lock<std::mutex> lock(messages->mutex);
        messages->condition.wait_for(lock, std::chrono::milliseconds(500), [&] {
            return messages->resumedRoom || messages->isGameStarted() ||
                   messages->isStopped();
        });
    }

    std::cout << "Player ID: " << playerId << '\n';

    std::cout << "Player name: "
              << connected->playerName << '\n';

    return {true, 0, playerId,
            connected->resumeToken.value_or(std::string{}),
            connected->resumed};
}

const std::shared_ptr<bingo::network::TcpConnection>&
ClientConnection::connection() const {
    return tcpConnection;
}