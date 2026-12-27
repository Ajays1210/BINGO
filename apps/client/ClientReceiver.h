#ifndef BINGO_CLIENT_RECEIVER_H
#define BINGO_CLIENT_RECEIVER_H
#include "ClientState.h"
#include "bingo/network/TcpConnection.h"
#include <memory>
class ClientReceiveLoop;
std::shared_ptr<ClientReceiveLoop> makeClientReceiveLoop(
    std::shared_ptr<bingo::network::TcpConnection>,
    std::shared_ptr<ClientMessageQueue>);
void startClientReceiveLoop(const std::shared_ptr<ClientReceiveLoop>&);
#endif
