
#ifndef BINGO_TCP_CONNECTION_H
#define BINGO_TCP_CONNECTION_H

#include "bingo/protocol/Message.h"

#include <boost/asio.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace bingo::network {

    class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
    public:
        using TcpSocket = boost::asio::ip::tcp::socket;
        using MessageHandler = std::function<void(
            const boost::system::error_code&, bingo::protocol::Message)>;
        using ConnectHandler = std::function<void(
            const boost::system::error_code&)>;
        using SendHandler = std::function<void(const boost::system::error_code&)>;
        using CloseHandler = std::function<void(const boost::system::error_code&)>;
        enum class State { Open, Closing, Closed };
        // Longest a synchronous send may wait for the peer (POSIX only).
        static constexpr std::chrono::seconds SEND_TIMEOUT{5};

    private:
        TcpSocket socket;
        // Serializes final close against shutdown while allowing shutdown to
        // interrupt synchronous reads and writes.
        std::mutex lifecycleMutex;
        std::mutex sendCloseMutex;
        using Strand = boost::asio::strand<boost::asio::any_io_executor>;
        Strand strand;
        enum class Mode { Unselected, Synchronous, Asynchronous };
        std::atomic<Mode> mode{Mode::Unselected};
        std::atomic<State> publishedState{State::Closed};
        bool asyncClosing = false;
        std::shared_ptr<boost::asio::ip::tcp::resolver> resolver;
        bool readActive = false;
        std::size_t activeOperations = 0;
        std::deque<CloseHandler> closeHandlers;
        struct PendingWrite {
            std::shared_ptr<std::vector<std::uint8_t>> frame;
            SendHandler handler;
        };
        std::deque<PendingWrite> writeQueue;
        bool writeActive = false;

        void startWrite();
        void operationFinished();
        void finishCloseIfReady();

    public:
        explicit TcpConnection(boost::asio::io_context& ioContext);
        explicit TcpConnection(TcpSocket&& acceptedSocket);

        void connect(const std::string& host, std::uint16_t port);
        void asyncConnect(const std::string& host, std::uint16_t port,
                          ConnectHandler handler);
        void sendMessage(const bingo::protocol::Message& message);
        bingo::protocol::Message receiveMessage(
                    std::chrono::milliseconds timeout =
                        std::chrono::milliseconds::max()
        );

        // Thread-safe snapshot; true does not guarantee a later send succeeds.
        bool isOpen() const;
        // Interrupt synchronous I/O without closing the socket. This may run
        // concurrently with synchronous send/receive; the I/O owner closes it
        // after its operation returns. Use asyncClose in asynchronous mode.
        void shutdown();
        void close();

        // A connection permanently selects sync or async mode on first use.
        // Async use requires shared ownership (std::make_shared); callbacks
        // retain the connection until completion. Callback exceptions are
        // contained and ignored. At most one read may
        // be outstanding; writes are queued in strand acceptance order.
        void asyncReceiveMessage(MessageHandler handler);
        void asyncSendMessage(const bingo::protocol::Message& message,
                              SendHandler handler = {});
        // Request closure without waiting. The callback overload completes
        // after active I/O callbacks and queued-write cancellation callbacks.
        boost::system::error_code requestClose();
        boost::system::error_code asyncClose(CloseHandler handler = {});
    };

}

#endif
