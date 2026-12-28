#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"

#include <atomic>
#include <chrono>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <unordered_set>
#include <vector>

namespace bingo::server {

TcpServer::TcpServer(
    boost::asio::io_context& ioContext,
    std::uint16_t port,
    ClientThreadLauncher threadLauncher,
    ShutdownHook shutdownAction
)
    : acceptor(
        ioContext,
        boost::asio::ip::tcp::endpoint(
            boost::asio::ip::tcp::v4(),
            port
        )
    ),
      clientThreadLauncher(std::move(threadLauncher)),
      shutdownHook(std::move(shutdownAction)) {
    if (!this->clientThreadLauncher) {
        this->clientThreadLauncher = [](std::function<void()> handler) {
            return std::thread(std::move(handler));
        };
    }
}

std::uint16_t TcpServer::getPort() const {
    std::lock_guard<std::mutex> lock(acceptorMutex);
    return acceptor.local_endpoint().port();
}

void TcpServer::stop() {
    std::unique_lock<std::recursive_mutex> shutdownLock(shutdownMutex);

    if (shutdownState == ShutdownState::Complete ||
        shutdownState == ShutdownState::InProgress) {
        return;
    }

    shutdownState = ShutdownState::InProgress;
    stopping.store(true);

    try {
        if (shutdownHook) {
            shutdownHook();
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);
            std::cout << "\nShutting down BINGO Server...\n";
        }

        boost::system::error_code error;
        {
            std::lock_guard<std::mutex> lock(acceptorMutex);
            if (acceptor.is_open()) {
                acceptor.close(error);
            }
        }

        if (error) {
            std::lock_guard<std::mutex> lock(outputMutex);
            std::cerr << "Error closing server acceptor: "
                      << error.message() << '\n';
        }

        std::vector<std::shared_ptr<ClientSession>> sessions;
        std::vector<std::shared_ptr<bingo::network::TcpConnection>>
            connections;

        {
            std::lock_guard<std::mutex> lock(playersMutex);

            sessions.reserve(clientSessions.size());

            for (const auto& [playerId, session] : clientSessions) {
                (void)playerId;
                sessions.push_back(session);
            }
        }

        {
            std::lock_guard<std::mutex> lock(activeConnectionsMutex);

            connections.reserve(activeConnections.size());

            for (const auto& connection : activeConnections) {
                connections.push_back(connection);
            }
        }

        std::unordered_set<
            std::shared_ptr<bingo::network::TcpConnection>
        > registeredConnections;

        for (const auto& session : sessions) {
            if (!session || !session->connection) {
                continue;
            }

            registeredConnections.insert(session->connection);
            session->connection->shutdown();
        }

        for (const auto& connection : connections) {
            if (registeredConnections.find(connection) ==
                registeredConnections.end()) {
                connection->shutdown();
            }
        }

        {
            std::lock_guard<std::mutex> lock(outputMutex);
            std::cout << "Server shutdown initiated.\n";
        }

        shutdownState = ShutdownState::Complete;
    }
    catch (...) {
        const auto shutdownException = std::current_exception();
        shutdownState = forceShutdownNoThrow()
            ? ShutdownState::Complete
            : ShutdownState::Failed;
        shutdownLock.unlock();
        std::rethrow_exception(shutdownException);
    }
}

bool TcpServer::forceShutdownNoThrow() noexcept {
    bool completed = true;

    try {
        boost::system::error_code error;
        {
            std::lock_guard<std::mutex> lock(acceptorMutex);
            if (acceptor.is_open()) {
                acceptor.close(error);
            }
        }

        if (error) {
            completed = false;
        }
    }
    catch (...) {
        completed = false;
    }

    // Snapshot the registry while holding its mutex.
    // Never call connection methods while holding activeConnectionsMutex:
    // client cleanup may need that mutex after closing its connection.
    std::vector<std::shared_ptr<bingo::network::TcpConnection>>
        connections;

    try {
        {
            std::lock_guard<std::mutex> lock(activeConnectionsMutex);

            connections.reserve(activeConnections.size());

            for (const auto& connection : activeConnections) {
                connections.push_back(connection);
            }
        }
    }
    catch (...) {
        completed = false;
    }

    // Interrupt connections only after releasing activeConnectionsMutex.
    for (const auto& connection : connections) {
        if (!connection) {
            continue;
        }

        try {
            connection->shutdown();
        }
        catch (...) {
            completed = false;
        }
    }

    return completed;
}

void TcpServer::run() {
    std::uint16_t listeningPort = 0;
    boost::system::error_code error;

    {
        std::lock_guard<std::mutex> lock(acceptorMutex);

        if (stopping.load() || !acceptor.is_open()) {
            return;
        }

        listeningPort = acceptor.local_endpoint().port();
        acceptor.non_blocking(true, error);
    }

    if (error) {
        throw std::runtime_error(
            "Failed to enable non-blocking accept: " + error.message()
        );
    }

    std::cout << "BINGO Server is listening on port "
              << listeningPort << '\n';

    std::exception_ptr runException;
    std::thread timerThread;

    try {
        timerThread = std::thread([this]() { runTimers(); });

        while (!stopping.load()) {
            std::vector<ClientThread> finishedThreads;

            {
                std::lock_guard<std::mutex> lock(clientThreadsMutex);

                finishedThreads.reserve(clientThreads.size());

                auto it = clientThreads.begin();

                while (it != clientThreads.end()) {
                    if (it->finished && it->finished->load()) {
                        finishedThreads.push_back(std::move(*it));
                        it = clientThreads.erase(it);
                    }
                    else {
                        ++it;
                    }
                }
            }

            for (auto& clientThread : finishedThreads) {
                if (clientThread.thread.joinable()) {
                    clientThread.thread.join();
                }
            }

            std::optional<bingo::network::TcpConnection::TcpSocket> socket;
            boost::system::error_code acceptError;

            {
                std::lock_guard<std::mutex> lock(acceptorMutex);

                if (stopping.load()) {
                    break;
                }

                socket.emplace(acceptor.get_executor());
                acceptor.accept(*socket, acceptError);
            }

            if (acceptError) {
                if (stopping.load()) {
                    break;
                }

                if (acceptError == boost::asio::error::would_block ||
                    acceptError == boost::asio::error::try_again) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(100)
                    );
                    continue;
                }

                std::lock_guard<std::mutex> lock(outputMutex);
                std::cerr << "Accept error: "
                          << acceptError.message() << '\n';
                continue;
            }

            std::shared_ptr<bingo::network::TcpConnection> client;

            try {
                client = std::make_shared<bingo::network::TcpConnection>(
                    std::move(*socket)
                );
            }
            catch (const boost::system::system_error& socketError) {
                // A socket-option failure affects only this accepted client.
                // TcpConnection closes the moved socket during construction
                // unwinding, so keep the accept loop alive for later clients.
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cerr << "Failed to configure accepted client socket: "
                          << socketError.what() << '\n';
                continue;
            }

            {
                std::lock_guard<std::mutex> lock(activeConnectionsMutex);

                if (stopping.load()) {
                    client->close();
                    break;
                }

                if (activeConnections.size() >= MAX_CONNECTIONS) {
                    client->close();
                    continue;
                }

                activeConnections.insert(client);
            }

            {
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cout << "\nNew client connection accepted.\n";
            }

            try {
                auto finished = std::make_shared<std::atomic<bool>>(false);

                std::lock_guard<std::mutex> lock(clientThreadsMutex);

                clientThreads.emplace_back();

                auto& clientThread = clientThreads.back();
                clientThread.finished = finished;

                clientThread.thread = clientThreadLauncher(
                    [this, client, finished]() {
                        struct CompletionGuard {
                            std::shared_ptr<std::atomic<bool>> flag;

                            ~CompletionGuard() {
                                flag->store(true);
                            }
                        };

                        CompletionGuard guard{finished};
                        handleClient(client);
                    }
                );
            }
            catch (...) {
                {
                    std::lock_guard<std::mutex> lock(clientThreadsMutex);

                    if (!clientThreads.empty() &&
                        !clientThreads.back().thread.joinable()) {
                        clientThreads.pop_back();
                    }
                }

                {
                    std::lock_guard<std::mutex> lock(activeConnectionsMutex);
                    activeConnections.erase(client);
                }

                client->close();
                throw;
            }
        }
    }
    catch (...) {
        runException = std::current_exception();

        try {
            stop();
        }
        catch (...) {
            const bool shutdownCompleted = forceShutdownNoThrow();

            try {
                std::lock_guard<std::recursive_mutex> lock(shutdownMutex);
                shutdownState = shutdownCompleted
                    ? ShutdownState::Complete
                    : ShutdownState::Failed;
            }
            catch (...) {
            }
        }
    }

    // Every path out of the accept loop has requested shutdown.
    if (timerThread.joinable()) {
        timerThread.join();
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Waiting for client threads to finish...\n";
    }

    std::vector<ClientThread> threadsToJoin;

    {
        std::lock_guard<std::mutex> lock(clientThreadsMutex);
        threadsToJoin.swap(clientThreads);
    }

    for (auto& clientThread : threadsToJoin) {
        if (clientThread.thread.joinable()) {
            clientThread.thread.join();
        }
    }

    if (runException) {
        std::rethrow_exception(runException);
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "All client threads have finished.\n";
    }
}

} // namespace bingo::server
