#ifndef BINGO_CLIENT_CONNECTION_H
#define BINGO_CLIENT_CONNECTION_H

#include "ClientReceiver.h"
#include "ClientState.h"
#include "bingo/network/TcpConnection.h"

#include <boost/asio.hpp>

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <thread>

struct ConnectionStartResult {
    bool connected = false;
    int exitCode = 0;
    std::uint64_t playerId = 0;
    std::string resumeToken{};
    bool resumed = false;
};

class ClientConnection {
public:
    using IoWork = boost::asio::executor_work_guard<
        boost::asio::io_context::executor_type>;

    ClientConnection();

    ConnectionStartResult start(
        int argc,
        char* argv[],
        const std::shared_ptr<ClientMessageQueue>& messages
    );

    const std::shared_ptr<bingo::network::TcpConnection>&
    connection() const;

private:
    friend void stopClientNetworking(ClientConnection& clientConnection);

    boost::asio::io_context ioContext;

    std::shared_ptr<bingo::network::TcpConnection> tcpConnection;
    boost::asio::signal_set signals;

    std::optional<IoWork> ioWork;
    std::thread ioThread;

    bool asyncStarted = false;
    std::atomic<bool> authenticated{false};

    std::shared_ptr<ClientReceiveLoop> receiver;
};

#endif