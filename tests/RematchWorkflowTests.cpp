// Drives the client's rematch menu through a pseudo-terminal, with a plain
// socket standing in for the server.
#include "ClientRematchWorkflow.h"
#include "bingo/protocol/Payloads.h"

#include <boost/asio.hpp>

#include <chrono>
#include <cstdlib>
#include <fcntl.h>
#include <future>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <unistd.h>

using bingo::protocol::Message;
using bingo::protocol::MessageType;
using boost::asio::ip::tcp;
using namespace std::chrono_literals;

namespace {

void require(bool condition, const char* what) {
    if (!condition) {
        std::cerr << what << '\n';
        std::exit(1);
    }
}

} // namespace

int main() {
    const int master = posix_openpt(O_RDWR | O_NOCTTY);
    require(master != -1 && grantpt(master) == 0 && unlockpt(master) == 0,
            "Cannot open a pseudo-terminal");
    const int slave = open(ptsname(master), O_RDWR | O_NOCTTY);
    require(slave != -1 && dup2(slave, STDIN_FILENO) != -1,
            "Cannot use the pseudo-terminal as input");

    boost::asio::io_context io;
    tcp::acceptor acceptor(io, tcp::endpoint(tcp::v4(), 0));
    auto connection = std::make_shared<bingo::network::TcpConnection>(io);
    std::promise<boost::system::error_code> connected;
    connection->asyncConnect(
        "127.0.0.1", acceptor.local_endpoint().port(),
        [&connected](const boost::system::error_code& error) {
            connected.set_value(error);
        });
    auto work = boost::asio::make_work_guard(io);
    std::thread worker([&io] { io.run(); });
    const tcp::socket peer = acceptor.accept();
    require(!connected.get_future().get(), "Cannot connect");

    ClientSession session;
    session.messages = std::make_shared<ClientMessageQueue>();
    session.connection = connection;
    session.inRoom = true;
    session.roomId = 7;
    session.messages->setPhase(ClientPhase::GameOver);

    // The server refuses the rematch (request 2), then accepts the request
    // to leave the room (request 3).
    Message refused;
    refused.type = MessageType::ERROR_MESSAGE;
    refused.requestId = 2;
    refused.payload = {{"message", "Rematch is unavailable."}};
    Message left;
    left.type = MessageType::ROOM_LEFT;
    left.requestId = 3;
    session.messages->messages.push_back(refused);
    session.messages->messages.push_back(left);

    auto result = std::async(std::launch::async, [&session] {
        return runRematchWorkflow(session);
    });

    std::this_thread::sleep_for(200ms);
    require(write(master, "1\n", 2) == 2, "Cannot type the menu choice");

    require(result.get() == RematchWorkflowResult::ReturnToRoom,
            "A refused rematch must return to the room menu");
    require(session.running && !session.inRoom && session.roomId == 0,
            "The client still thinks it is in the room");
    require(session.nextRequestId == 4, "The room was not left");

    work.reset();
    connection->asyncClose();
    worker.join();
    return 0;
}
