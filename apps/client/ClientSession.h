#ifndef BINGO_CLIENT_SESSION_H
#define BINGO_CLIENT_SESSION_H

#include "ClientState.h"
#include "bingo/network/TcpConnection.h"

#include <cstdint>
#include <memory>
#include <thread>

// Queue fields remain protected by ClientMessageQueue::mutex. These values
// are owned by and accessed only from the application/workflow thread.
struct ClientSession {
    std::shared_ptr<ClientMessageQueue> messages;
    std::shared_ptr<bingo::network::TcpConnection> connection;
    std::thread inputThread;
    std::uint64_t playerId = 0;
    std::uint64_t nextRequestId = 2;
    std::uint64_t roomId = 0;
    bool inRoom = false;
    bool running = true;
};

enum class RoomWorkflowResult {
    StartGame,
    Exit,
    ConnectionStopped
};

enum class GameWorkflowResult {
    ShowRematch,
    ReturnToRoom,
    Exit,
    ConnectionStopped
};

enum class RematchWorkflowResult {
    StartGame,
    ReturnToRoom,
    Exit,
    ConnectionStopped
};

#endif
