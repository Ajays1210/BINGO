#pragma once

#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Message.h"

#include <chrono>

// Reads the next message, ignoring the PLAYER_JOINED notice that a room's
// creator receives. RoomNotificationTests checks that notice itself.
inline bingo::protocol::Message receiveSkippingJoin(
    bingo::network::TcpConnection& connection,
    std::chrono::milliseconds timeout = std::chrono::milliseconds::max()
) {
    auto message = connection.receiveMessage(timeout);

    while (message.type == bingo::protocol::MessageType::PLAYER_JOINED) {
        message = connection.receiveMessage(timeout);
    }

    return message;
}
