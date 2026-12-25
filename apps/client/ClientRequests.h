#ifndef BINGO_CLIENT_REQUESTS_H
#define BINGO_CLIENT_REQUESTS_H

#include "bingo/network/TcpConnection.h"

void sendAsyncAndWait(
    const std::shared_ptr<bingo::network::TcpConnection>& connection,
    const bingo::protocol::Message& message);

#endif
