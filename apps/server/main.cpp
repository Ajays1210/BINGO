
#include "bingo/server/TcpServer.h"

#include <iostream>
#include <exception>

int main() {
    try {
        boost::asio::io_context ioContext;

        bingo::server::TcpServer server(ioContext, 4000);

        server.run();
    }
    catch (const std::exception& exception) {
        std::cerr << "Server error: "
                  << exception.what()
                  << '\n';

        return 1;
    }

    return 0;
}
