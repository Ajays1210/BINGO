#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Frame.h"

#include <boost/asio.hpp>
#include <atomic>
#include <chrono>
#include <iostream>
#include <set>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {
bool readExactUntil(boost::asio::ip::tcp::socket& socket,
                    std::uint8_t* data, std::size_t size) {
    socket.non_blocking(true);
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    std::size_t offset = 0;
    while (offset < size && std::chrono::steady_clock::now() < deadline) {
        boost::system::error_code error;
        const auto count = socket.read_some(
            boost::asio::buffer(data + offset, size - offset), error);
        if (!error) offset += count;
        else if (error != boost::asio::error::would_block &&
                 error != boost::asio::error::try_again) return false;
        else std::this_thread::sleep_for(1ms);
    }
    return offset == size;
}
}

int main() {
    boost::asio::io_context io;
    using Tcp = boost::asio::ip::tcp;
    Tcp::acceptor acceptor(io, Tcp::endpoint(Tcp::v4(), 0));
    Tcp::socket peer(io);
    peer.connect(acceptor.local_endpoint());
    Tcp::socket accepted(io);
    acceptor.accept(accepted);
    auto connection = std::make_shared<bingo::network::TcpConnection>(std::move(accepted));

    std::atomic<int> received{0};
    auto work = boost::asio::make_work_guard(io);
    connection->asyncReceiveMessage([&](const auto& error, auto message) {
        if (!error && message.requestId == 7) ++received;
    });
    std::thread ioThread([&] { io.run(); });

    bingo::protocol::Message inbound;
    inbound.requestId = 7;
    const auto encoded = bingo::protocol::Frame::encode(inbound.serialize());
    boost::asio::write(peer, boost::asio::buffer(encoded.data(), 2));
    std::this_thread::sleep_for(10ms);
    boost::asio::write(peer, boost::asio::buffer(encoded.data() + 2, 2));
    std::this_thread::sleep_for(10ms);
    boost::asio::write(peer, boost::asio::buffer(encoded.data() + 4, encoded.size() - 4));

    std::atomic<int> sends{0};
    constexpr std::uint64_t SEND_COUNT = 32;
    std::vector<std::thread> senders;
    for (std::uint64_t id = 1; id <= SEND_COUNT; ++id) {
        senders.emplace_back([&, id] {
            bingo::protocol::Message message;
            message.requestId = id;
            message.payload = {{"marker", std::string(128, static_cast<char>('a' + id % 26))}};
            connection->asyncSendMessage(message, [&](const auto& error) {
                if (!error) ++sends;
            });
        });
    }
    for (auto& sender : senders) sender.join();

    std::set<std::uint64_t> receivedIds;
    boost::system::error_code readError;
    for (std::uint64_t i = 0; i < SEND_COUNT && !readError; ++i) {
        std::array<std::uint8_t, 4> header{};
        if (!readExactUntil(peer, header.data(), header.size())) {
            readError = boost::asio::error::timed_out;
            break;
        }
        const std::uint32_t length =
            (static_cast<std::uint32_t>(header[0]) << 24) |
            (static_cast<std::uint32_t>(header[1]) << 16) |
            (static_cast<std::uint32_t>(header[2]) << 8) | header[3];
        if (length == 0 || length > bingo::protocol::Frame::MAX_FRAME_SIZE) {
            readError = boost::asio::error::message_size;
            break;
        }
        std::string body(length, '\0');
        if (!readExactUntil(peer, reinterpret_cast<std::uint8_t*>(body.data()),
                            body.size())) {
            readError = boost::asio::error::timed_out;
            break;
        }
        std::string parseError;
        const auto message = bingo::protocol::Message::deserialize(body, parseError);
        if (!message || !message->payload.contains("marker") ||
            message->payload.at("marker") !=
                std::string(128, static_cast<char>('a' + message->requestId % 26))) {
            readError = boost::asio::error::invalid_argument;
            break;
        }
        receivedIds.insert(message->requestId);
    }

    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while ((received.load() != 1 || sends.load() != SEND_COUNT) &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }

    std::atomic<int> closed{0};
    std::atomic<int> cancelledRead{0};
    std::atomic<bool> closeSawReadCompletion{false};
    std::atomic<bool> readSawClosing{false};
    if (!connection->isOpen()) return 1;
    connection->asyncReceiveMessage([&](const auto& error, auto) {
        if (error == boost::asio::error::operation_aborted) {
            ++cancelledRead;
            readSawClosing = !connection->isOpen();
            if (connection->isOpen()) closeSawReadCompletion = false;
        }
    });
    connection->asyncClose([&](const auto& error) {
        if (!error && cancelledRead == 1 && !connection->isOpen()) {
            closeSawReadCompletion = true;
        }
        ++closed;
    });
    connection->asyncClose([&](const auto& error) {
        if (!error) ++closed;
    });
    bingo::protocol::Message afterClose;
    connection->asyncSendMessage(afterClose, [&](const auto& error) {
        if (error == boost::asio::error::operation_aborted) ++closed;
    });
    work.reset();
    ioThread.join();
    peer.close();

    if (received != 1 || sends != SEND_COUNT || receivedIds.size() != SEND_COUNT ||
        closed != 3 || cancelledRead != 1 || !closeSawReadCompletion ||
        !readSawClosing ||
        connection->isOpen() || readError) {
        std::cerr << "TcpConnection asynchronous transport test failed: received="
                  << received << " sends=" << sends << " closed=" << closed
                  << " cancelledRead=" << cancelledRead << " readError="
                  << readError.message() << '\n';
        return 1;
    }

    boost::asio::io_context syncIo;
    bingo::network::TcpConnection syncConnection(syncIo);
    syncConnection.close();
    bool mismatchReported = false;
    syncConnection.asyncClose([&](const auto& error) {
        mismatchReported = error == boost::asio::error::operation_not_supported;
    });
    syncIo.run();
    if (!mismatchReported) return 1;

    boost::asio::io_context asyncIo;
    auto asyncConnection = std::make_shared<bingo::network::TcpConnection>(asyncIo);
    asyncConnection->asyncClose(); // Permanently selects asynchronous mode.
    asyncIo.run();
    bool syncSendRejected = false;
    try {
        asyncConnection->sendMessage(bingo::protocol::Message{});
    } catch (const std::logic_error&) {
        syncSendRejected = true;
    }
    bool syncReceiveRejected = false;
    try {
        static_cast<void>(asyncConnection->receiveMessage());
    } catch (const std::logic_error&) {
        syncReceiveRejected = true;
    }
    bool syncCloseRejected = false;
    try {
        asyncConnection->close();
    } catch (const std::logic_error&) {
        syncCloseRejected = true;
    }
    if (!syncSendRejected || !syncReceiveRejected || !syncCloseRejected) return 1;

    boost::asio::io_context writeIo;
    Tcp::acceptor writeAcceptor(writeIo, Tcp::endpoint(Tcp::v4(), 0));
    Tcp::socket writePeer(writeIo);
    writePeer.connect(writeAcceptor.local_endpoint());
    Tcp::socket writeAccepted(writeIo);
    writeAcceptor.accept(writeAccepted);
    auto writeConnection = std::make_shared<bingo::network::TcpConnection>(std::move(writeAccepted));
    auto writeWork = boost::asio::make_work_guard(writeIo);
    std::thread writeIoThread([&] { writeIo.run(); });
    std::atomic<int> writeCompleted{0};
    std::atomic<bool> closeAfterWrite{false};
    boost::system::error_code writeResult;
    bingo::protocol::Message largeMessage;
    largeMessage.payload = {{"large", std::string(900'000, 'x')}};
    writeConnection->asyncSendMessage(largeMessage, [&](const auto& error) {
        writeResult = error;
        ++writeCompleted;
    });
    writeConnection->asyncClose([&](const auto& error) {
        closeAfterWrite = !error && writeCompleted == 1;
    });
    writeWork.reset();
    writeIoThread.join();
    writePeer.close();
    if (!closeAfterWrite || writeConnection->isOpen()) {
        std::cerr << "write-close order failed: write=" << writeCompleted
                  << " close=" << closeAfterWrite
                  << " open=" << writeConnection->isOpen()
                  << " error=" << writeResult.message() << '\n';
        return 1;
    }

    std::cout << "TcpConnection asynchronous transport test passed\n";
    return 0;
}
