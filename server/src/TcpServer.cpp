
#include "bingo/server/TcpServer.h"

#include "bingo/network/TcpConnection.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <unordered_set>
#include <vector>

namespace bingo::server {

TcpServer::TcpServer(
    boost::asio::io_context& ioContext,
    std::uint16_t port
)
    : acceptor(
        ioContext,
        boost::asio::ip::tcp::endpoint(
            boost::asio::ip::tcp::v4(),
            port
        )
    ) {
}

std::uint16_t TcpServer::getPort() const {
    return acceptor.local_endpoint().port();
}

void TcpServer::stop() {
    // Prevent multiple shutdown attempts.
    if (stopping.exchange(true)) {
        return;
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

    // Stop accepting new connections.
    boost::system::error_code error;
    acceptor.close(error);

    if (error) {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cerr << "Error closing server acceptor: "
                  << error.message() << '\n';
    }

    // Take snapshots while holding the registry locks.
    // Never close sockets while holding these registry locks.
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

    // Close registered player connections while holding their send mutex.
    // This prevents shutdown from racing with sendToPlayer().
    std::unordered_set<
        std::shared_ptr<bingo::network::TcpConnection>
    > registeredConnections;

    for (const auto& session : sessions) {
        if (!session || !session->connection) {
            continue;
        }

        registeredConnections.insert(session->connection);

        std::lock_guard<std::mutex> lock(session->sendMutex);
        session->connection->close();
    }

    // Also close connections that have not completed the CONNECT handshake.
    for (const auto& connection : connections) {
        if (registeredConnections.find(connection) ==
            registeredConnections.end()) {
            connection->close();
        }
    }

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "Server shutdown initiated.\n";
    }
}

void TcpServer::run() {
    std::cout << "BINGO Server is listening on port "
              << acceptor.local_endpoint().port()
              << '\n';

    // Allow the accept loop to periodically check the shutdown flag.
    boost::system::error_code error;
    acceptor.non_blocking(true, error);

    if (error) {
        throw std::runtime_error(
            "Failed to enable non-blocking accept: " + error.message()
        );
    }

    while (!stopping.load()) {
        // Reap client threads whose handlers have finished.
        std::vector<ClientThread> finishedThreads;

        {
            std::lock_guard<std::mutex> lock(clientThreadsMutex);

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

        bingo::network::TcpConnection::TcpSocket socket(
            acceptor.get_executor()
        );

        boost::system::error_code acceptError;
        acceptor.accept(socket, acceptError);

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
            std::move(socket)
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

            clientThread.thread = std::thread(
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

    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "All client threads have finished.\n";
    }
}



}
