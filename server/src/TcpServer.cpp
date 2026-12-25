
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
        // Complete is the normal repeated-stop case. InProgress can only be
        // observed by a recursive call from the current shutdown owner,
        // because concurrent callers block on shutdownMutex.
        return;
    }

    shutdownState = ShutdownState::InProgress;
    stopping.store(true);

    try {
        if (shutdownHook) {
            shutdownHook();
        }

        {
            // Synchronize with the condition-variable predicate's mutex so a
            // move handler cannot miss the shutdown wakeup.
            std::lock_guard<std::mutex> lock(roomMembershipMutex);
        }
        gameStartupCondition.notify_all();

        {
            std::lock_guard<std::mutex> lock(outputMutex);
            std::cout << "\nShutting down BINGO Server...\n";
        }

        // Stop accepting new connections. The accept loop holds the same
        // mutex around its non-blocking accept call.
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

        // Take snapshots while holding the registry locks. Never operate on
        // sockets while holding these registry locks.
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

        // Shutdown wakes active reads and interrupts synchronous writes. It
        // does not close sockets; handlers close after their reads return.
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

        // Also wake connections that have not completed CONNECT.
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
        std::lock_guard<std::mutex> lock(roomMembershipMutex);
    }
    catch (...) {
        completed = false;
    }
    gameStartupCondition.notify_all();

    try {
        boost::system::error_code error;
        std::lock_guard<std::mutex> lock(acceptorMutex);
        if (acceptor.is_open()) {
            acceptor.close(error);
        }
        if (error) {
            completed = false;
        }
    }
    catch (...) {
        completed = false;
    }

    try {
        std::lock_guard<std::mutex> lock(activeConnectionsMutex);
        for (const auto& connection : activeConnections) {
            try {
                connection->shutdown();
            }
            catch (...) {
                completed = false;
            }
        }
    }
    catch (...) {
        completed = false;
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

        // A non-blocking accept lets stop() acquire acceptorMutex promptly.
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

    try {
        while (!stopping.load()) {
            // Reap client threads whose handlers have finished.
            std::vector<ClientThread> finishedThreads;

            {
                std::lock_guard<std::mutex> lock(clientThreadsMutex);

                // Allocate for every possible completed entry before moving
                // any thread out of the shared vector. If reserve throws,
                // clientThreads still owns all joinable threads.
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

            // Join outside the mutex.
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

            auto client = std::make_shared<bingo::network::TcpConnection>(
                std::move(*socket)
            );

            // Register the connection before starting its handler.
            {
                std::lock_guard<std::mutex> lock(activeConnectionsMutex);

                if (stopping.load()) {
                    client->close();
                    break;
                }

                activeConnections.insert(client);
            }

            {
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cout << "\nNew client connection accepted.\n";
            }

            // Store the thread and track when its handler finishes.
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

        // stop() preserves its own exception after attempting fallback. The
        // run exception remains authoritative; this final no-throw attempt
        // also covers a failure to enter or complete the serialized stop.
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

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Waiting for client threads to finish...\n";
    }

    // Move remaining threads out of the shared list.
    std::vector<ClientThread> threadsToJoin;

    {
        std::lock_guard<std::mutex> lock(clientThreadsMutex);
        threadsToJoin.swap(clientThreads);
    }

    // Join remaining client handlers outside the mutex.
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



}
