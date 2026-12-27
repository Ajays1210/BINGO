#include "ClientRequests.h"

#include <chrono>
#include <future>
#include <stdexcept>

void sendAsyncAndWait(
    const std::shared_ptr<bingo::network::TcpConnection>& connection,
    const bingo::protocol::Message& message) {
    auto promise = std::make_shared<
        std::promise<boost::system::error_code>>();
    auto future = promise->get_future();
    connection->asyncSendMessage(message,
        [promise](const boost::system::error_code& error) {
            promise->set_value(error);
        });
    if (future.wait_for(std::chrono::seconds(10)) !=
        std::future_status::ready) {
        throw std::runtime_error("Timed out sending message");
    }
    const auto error = future.get();
    if (error) throw boost::system::system_error(error);
}
