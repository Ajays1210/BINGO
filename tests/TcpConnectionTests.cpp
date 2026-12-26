#include "bingo/network/TcpConnection.h"
#include "bingo/protocol/Frame.h"

#include <boost/asio.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <future>
#include <set>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/ioctl.h>
#endif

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

bool nativeBytesAvailable(
    boost::asio::ip::tcp::socket::native_handle_type socket,
    std::size_t& available) {
#ifdef _WIN32
    u_long bytes = 0;
    if (ioctlsocket(socket, FIONREAD, &bytes) != 0) {
        return false;
    }
    available = static_cast<std::size_t>(bytes);
#else
    int bytes = 0;
    if (ioctl(socket, FIONREAD, &bytes) != 0 || bytes < 0) {
        return false;
    }
    available = static_cast<std::size_t>(bytes);
#endif
    return true;
}

bool waitForAvailableBytes(
    boost::asio::ip::tcp::socket::native_handle_type socket,
    std::size_t expected,
    bool shouldBeAvailable,
    std::chrono::steady_clock::duration timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        std::size_t available = 0;
        if (!nativeBytesAvailable(socket, available)) {
            return false;
        }
        if ((shouldBeAvailable && available >= expected) ||
            (!shouldBeAvailable && available == 0)) {
            return true;
        }
        std::this_thread::sleep_for(1ms);
    }
    return false;
}
}

int main() {
    boost::asio::io_context io;
    using Tcp = boost::asio::ip::tcp;
    Tcp::acceptor acceptor(io, Tcp::endpoint(Tcp::v4(), 0));
    Tcp::socket peer(io);
    peer.connect(Tcp::endpoint(
        boost::asio::ip::address_v4::loopback(),
        acceptor.local_endpoint().port()
        )
    );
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

    // Serialization failure must still invoke the asynchronous send callback.
    std::promise<boost::system::error_code> serializationFailurePromise;
    auto serializationFailureFuture =
        serializationFailurePromise.get_future();

    bingo::protocol::Message invalidMessage;

    invalidMessage.type =
        static_cast<bingo::protocol::MessageType>(999);

    connection->asyncSendMessage(
        invalidMessage,
        [&serializationFailurePromise](
            const boost::system::error_code& error
        ) {
            serializationFailurePromise.set_value(error);
        }
    );

    if (serializationFailureFuture.wait_for(1s) !=
        std::future_status::ready) {

        std::cerr
            << "Serialization failure did not invoke send callback\n";

        return 1;
        }

    const auto serializationError = serializationFailureFuture.get();

    if (!serializationError) {
        std::cerr
            << "Invalid message unexpectedly serialized successfully\n";

        return 1;
    }

    std::cout
        << "Serialization failure callback test passed\n";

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
    if (!mismatchReported) { std::cerr << "sync mismatch failed\n"; return 1; }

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
    if (!syncSendRejected || !syncReceiveRejected || !syncCloseRejected) { std::cerr << "mode mismatch failed\n"; return 1; }

    boost::asio::io_context writeIo;
    Tcp::acceptor writeAcceptor(writeIo, Tcp::endpoint(Tcp::v4(), 0));
    Tcp::socket writePeer(writeIo);
    writePeer.connect(Tcp::endpoint(
        boost::asio::ip::address_v4::loopback(),
        writeAcceptor.local_endpoint().port()
        )
    );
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

    {
        boost::asio::io_context connectIo;
        Tcp::acceptor connectAcceptor(connectIo, Tcp::endpoint(Tcp::v4(), 0));
        Tcp::socket acceptedPeer(connectIo);
        std::promise<boost::system::error_code> acceptPromise;
        auto acceptFuture = acceptPromise.get_future();
        connectAcceptor.async_accept(acceptedPeer,
            [&](const boost::system::error_code& error) {
                acceptPromise.set_value(error);
            });
        auto connect = std::make_shared<bingo::network::TcpConnection>(connectIo);
        std::promise<boost::system::error_code> connectPromise;
        auto connectFuture = connectPromise.get_future();
        int connectCallbacks = 0;
        connect->asyncConnect("127.0.0.1", connectAcceptor.local_endpoint().port(),
            [&](const auto& error) {
                ++connectCallbacks;
                connectPromise.set_value(error);
            });
        connectIo.run_for(3s);
        if (connectFuture.wait_for(0s) != std::future_status::ready ||
            acceptFuture.wait_for(0s) != std::future_status::ready ||
            connectFuture.get() || acceptFuture.get() ||
            connectCallbacks != 1 || !connect->isOpen()) { std::cerr << "success connect failed\n"; return 1; }
        connect->asyncClose();
        connectIo.restart();
        connectIo.run_for(1s);
        if (connect->isOpen()) return 1;
    }

    {
        boost::asio::io_context resolveIo;
        auto failedConnection =
            std::make_shared<bingo::network::TcpConnection>(resolveIo);
        std::promise<boost::system::error_code> resultPromise;
        auto resultFuture = resultPromise.get_future();
        failedConnection->asyncConnect("invalid.invalid", 4000,
            [&](const auto& error) { resultPromise.set_value(error); });
        resolveIo.run_for(4s);
        if (resultFuture.wait_for(0s) != std::future_status::ready ||
            !resultFuture.get() || failedConnection->isOpen()) { std::cerr << "resolve test failed\n"; return 1; }
    }

    // Exercise resolver endpoint iteration when localhost yields both IPv6
    // and IPv4 endpoints. The listener is IPv4-only, so async_connect must
    // safely move on from an incompatible first endpoint where necessary.
    {
        boost::asio::io_context localhostIo;
        Tcp::acceptor localhostAcceptor(localhostIo,
                                        Tcp::endpoint(Tcp::v4(), 0));
        Tcp::socket acceptedPeer(localhostIo);
        std::promise<boost::system::error_code> acceptPromise;
        auto acceptFuture = acceptPromise.get_future();
        localhostAcceptor.async_accept(acceptedPeer,
            [&](const boost::system::error_code& error) {
                acceptPromise.set_value(error);
            });
        auto localhostConnection =
            std::make_shared<bingo::network::TcpConnection>(localhostIo);
        std::promise<boost::system::error_code> connectPromise;
        auto connectFuture = connectPromise.get_future();
        localhostConnection->asyncConnect(
            "localhost", localhostAcceptor.local_endpoint().port(),
            [&](const boost::system::error_code& error) {
                connectPromise.set_value(error);
            });
        localhostIo.run_for(3s);
        if (connectFuture.wait_for(0s) != std::future_status::ready ||
            acceptFuture.wait_for(0s) != std::future_status::ready ||
            connectFuture.get() || acceptFuture.get() ||
            !localhostConnection->isOpen()) {
            std::cerr << "localhost mixed-family connect failed\n";
            return 1;
        }
        localhostConnection->asyncClose();
        localhostIo.restart();
        localhostIo.run_for(1s);
    }

    {
        boost::asio::io_context refuseIo;
        Tcp::acceptor unused(refuseIo, Tcp::endpoint(Tcp::v4(), 0));
        const auto refusedPort = unused.local_endpoint().port();
        unused.close();
        auto refusedConnection =
            std::make_shared<bingo::network::TcpConnection>(refuseIo);
        std::promise<boost::system::error_code> resultPromise;
        auto resultFuture = resultPromise.get_future();
        refusedConnection->asyncConnect("127.0.0.1", refusedPort,
            [&](const auto& error) { resultPromise.set_value(error); });
        refuseIo.run_for(3s);
        if (resultFuture.wait_for(0s) != std::future_status::ready ||
            !resultFuture.get() || refusedConnection->isOpen()) { std::cerr << "refusal test failed\n"; return 1; }
    }

    {
        boost::asio::io_context cancelIo;
        auto cancelledConnection =
            std::make_shared<bingo::network::TcpConnection>(cancelIo);
        std::promise<boost::system::error_code> connectPromise;
        auto connectFuture = connectPromise.get_future();
        std::promise<boost::system::error_code> closePromise;
        auto closeFuture = closePromise.get_future();
        std::atomic<int> connectCallbacks{0};
        std::atomic<int> closeCallbacks{0};
        cancelledConnection->asyncConnect("localhost", 4000,
            [&](const auto& error) {
                ++connectCallbacks;
                connectPromise.set_value(error);
            });
        if (cancelledConnection->asyncClose([&](const auto& error) {
                ++closeCallbacks;
                closePromise.set_value(error);
            })) return 1;
        cancelIo.run_for(3s);
        if (connectFuture.wait_for(0s) != std::future_status::ready ||
            closeFuture.wait_for(0s) != std::future_status::ready ||
            !connectFuture.get() || closeFuture.get() ||
            connectCallbacks != 1 || closeCallbacks != 1 ||
            cancelledConnection->isOpen()) { std::cerr << "cancel test failed\n"; return 1; }
    }

    {
        boost::asio::io_context syncConnectIo;
        Tcp::acceptor syncAcceptor(syncConnectIo, Tcp::endpoint(Tcp::v4(), 0));
        Tcp::socket acceptedPeer(syncConnectIo);
        std::promise<boost::system::error_code> acceptPromise;
        auto acceptFuture = acceptPromise.get_future();
        syncAcceptor.async_accept(acceptedPeer,
            [&](const boost::system::error_code& error) {
                acceptPromise.set_value(error);
            });
        auto syncConnectedClient =
            std::make_shared<bingo::network::TcpConnection>(syncConnectIo);
        std::thread acceptThread([&] { syncConnectIo.run(); });
        try {
            syncConnectedClient->connect(
                "127.0.0.1", syncAcceptor.local_endpoint().port());
        } catch (const boost::system::system_error& error) {
            std::cerr << "synchronous IPv4 connect threw: " << error.what()
                      << '\n';
            syncConnectedClient->close();
            syncConnectIo.stop();
            acceptThread.join();
            return 1;
        }
        if (acceptFuture.wait_for(3s) != std::future_status::ready ||
            acceptFuture.get() || !syncConnectedClient->isOpen()) {
            std::cerr << "sync connect failed\n";
            syncConnectedClient->close();
            acceptThread.join();
            return 1;
        }
        syncConnectedClient->close();
        syncConnectIo.stop();
        acceptThread.join();
    }

    // Isolate synchronous receive interruption from server handler cleanup.
    // Queue a partial frame before starting receiveMessage(), then observe the
    // accepted socket's receive queue drain. With no fourth header byte sent,
    // receiveMessage() has consumed the partial header and must wait for more.
    {
        boost::asio::io_context shutdownIo;
        Tcp::acceptor shutdownAcceptor(
            shutdownIo, Tcp::endpoint(Tcp::v4(), 0));
        Tcp::socket shutdownPeer(shutdownIo);
        shutdownPeer.connect(Tcp::endpoint(
            boost::asio::ip::address_v4::loopback(),
            shutdownAcceptor.local_endpoint().port()));
        Tcp::socket shutdownAccepted(shutdownIo);
        shutdownAcceptor.accept(shutdownAccepted);

        if (shutdownAccepted.non_blocking()) {
            std::cerr << "Accepted socket unexpectedly uses non-blocking mode\n";
            return 1;
        }

        const auto acceptedNativeHandle = shutdownAccepted.native_handle();
        const std::array<std::uint8_t, 3> partialHeader{0, 0, 0};
        boost::asio::write(
            shutdownPeer, boost::asio::buffer(partialHeader));
        if (!waitForAvailableBytes(
                acceptedNativeHandle, partialHeader.size(), true, 1s)) {
            std::cerr << "Could not establish partial frame for synchronous "
                         "receive shutdown test\n";
            return 1;
        }

        auto blockedConnection =
            std::make_shared<bingo::network::TcpConnection>(
                std::move(shutdownAccepted));
        std::promise<void> receiveEnteredPromise;
        auto receiveEntered = receiveEnteredPromise.get_future();
        std::promise<void> receiveFinishedPromise;
        auto receiveFinished = receiveFinishedPromise.get_future();
        std::exception_ptr receiveException;
        std::chrono::steady_clock::time_point receiveFinishedAt;

        std::thread receiveThread([
            blockedConnection,
            &receiveEnteredPromise,
            &receiveFinishedPromise,
            &receiveException,
            &receiveFinishedAt] {
            receiveEnteredPromise.set_value();
            try {
                static_cast<void>(blockedConnection->receiveMessage());
            } catch (...) {
                receiveException = std::current_exception();
            }
            receiveFinishedAt = std::chrono::steady_clock::now();
            receiveFinishedPromise.set_value();
        });

        if (receiveEntered.wait_for(1s) != std::future_status::ready ||
            !waitForAvailableBytes(
                acceptedNativeHandle, partialHeader.size(), false, 1s)) {
            shutdownPeer.close();
            if (receiveFinished.wait_for(2s) != std::future_status::ready) {
                std::cerr << "Receive setup cleanup did not complete\n";
                std::cerr.flush();
                std::_Exit(1);
            }
            receiveThread.join();
            std::cerr << "Synchronous receive did not consume the partial "
                         "frame before shutdown\n";
            return 1;
        }

        // Give the exact-read loop time to enter its wait for the final byte.
        if (receiveFinished.wait_for(25ms) == std::future_status::ready) {
            receiveThread.join();
            blockedConnection->close();
            shutdownPeer.close();
            std::cerr << "Synchronous receive unexpectedly completed without "
                         "a complete frame\n";
            return 1;
        }

        std::promise<void> shutdownFinishedPromise;
        auto shutdownFinished = shutdownFinishedPromise.get_future();
        std::chrono::steady_clock::duration shutdownDuration{};
        std::chrono::steady_clock::time_point shutdownStartedAt;
        std::exception_ptr shutdownException;
        std::thread shutdownThread([
            blockedConnection,
            &shutdownFinishedPromise,
            &shutdownDuration,
            &shutdownStartedAt,
            &shutdownException] {
            shutdownStartedAt = std::chrono::steady_clock::now();
            try {
                blockedConnection->shutdown();
            } catch (...) {
                shutdownException = std::current_exception();
                shutdownDuration = std::chrono::steady_clock::now() -
                    shutdownStartedAt;
                shutdownFinishedPromise.set_value();
                return;
            }
            shutdownDuration = std::chrono::steady_clock::now() -
                shutdownStartedAt;
            shutdownFinishedPromise.set_value();
        });

        if (shutdownFinished.wait_for(1s) != std::future_status::ready) {
            std::cerr << "TcpConnection::shutdown() itself did not complete "
                         "within one second\n";
            std::cerr.flush();
            std::_Exit(1);
        }
        shutdownThread.join();

        if (shutdownException) {
            shutdownPeer.close();
            if (receiveFinished.wait_for(2s) != std::future_status::ready) {
                std::cerr << "Shutdown exception cleanup did not release the "
                             "blocked read\n";
                std::cerr.flush();
                std::_Exit(1);
            }
            receiveThread.join();
            blockedConnection->close();
            std::cerr << "TcpConnection::shutdown() threw during blocked "
                         "receive test\n";
            return 1;
        }

        const bool receiveInterrupted =
            receiveFinished.wait_for(1s) == std::future_status::ready;
        if (!receiveInterrupted) {
            // Closing the peer is only test cleanup: it distinguishes a
            // blocked synchronous read from a delayed server cleanup path.
            shutdownPeer.close();
            if (receiveFinished.wait_for(2s) != std::future_status::ready) {
                std::cerr << "Peer close did not release the blocked read; "
                             "terminating the isolated test process\n";
                std::cerr.flush();
                std::_Exit(1);
            }
        }

        receiveThread.join();
        blockedConnection->close();
        boost::system::error_code peerCloseError;
        shutdownPeer.close(peerCloseError);

        if (!receiveException) {
            std::cerr << "Synchronous receive returned without reporting the "
                         "shutdown or peer-close error\n";
            return 1;
        }

        if (!receiveInterrupted) {
            std::cerr << "TcpConnection::shutdown() returned in "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(
                             shutdownDuration).count()
                      << " ms, but did not promptly interrupt the blocked "
                         "synchronous receive; peer close released it\n";
            return 1;
        }

        std::cout << "Synchronous receive exited "
                  << std::chrono::duration_cast<std::chrono::milliseconds>(
                         receiveFinishedAt - shutdownStartedAt).count()
                  << " ms after shutdown began; shutdown() took "
                  << std::chrono::duration_cast<std::chrono::milliseconds>(
                         shutdownDuration).count()
                  << " ms\n";
    }

    std::cout << "TcpConnection asynchronous transport test passed\n";
    return 0;
}
