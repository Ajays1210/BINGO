#include "ClientInput.h"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <future>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void pushNotification(ClientMessageQueue& queue, std::string value) {
    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        queue.terminalNotifications.push_back(std::move(value));
    }
    queue.condition.notify_all();
}
}

int main() try {
    ClientMessageQueue queue;
    std::ostringstream captured;
    auto* original = std::cout.rdbuf(captured.rdbuf());

    pushNotification(queue, "Player Opponent is ready!");
    pushNotification(queue, "A rematch has been requested!");
    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        bingo::protocol::Message response;
        response.type = bingo::protocol::MessageType::ROOM_CREATED;
        response.requestId = 42;
        queue.messages.push_back(response);
    }
    const auto response = waitForResponse(queue, 42);
    std::cout.rdbuf(original);

    require(response.type == bingo::protocol::MessageType::ROOM_CREATED,
            "Notification handling changed request response matching");
    require(response.requestId == 42,
            "Notification was returned as a request response");
    require(captured.str().find("Player Opponent is ready!") != std::string::npos,
            "PLAYER_READY notification was not displayed");
    require(captured.str().find("A rematch has been requested!") != std::string::npos,
            "REMATCH notification was not displayed");
    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        require(queue.terminalNotifications.empty(),
                "Delivered notifications remained queued");
    }

    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        queue.stopped = true;
    }
    queue.condition.notify_all();
    const auto stoppedResponse = waitForResponse(queue, 43);
    require(stoppedResponse.type == bingo::protocol::MessageType::ERROR_MESSAGE,
            "Shutdown did not release a response waiter");

    std::promise<void> stateWaitFinished;
    auto stateWaitFuture = stateWaitFinished.get_future();
    std::thread stateWaiter([&] {
        waitForClientState(queue, [](const auto& state) { return state.stopped; });
        stateWaitFinished.set_value();
    });
    require(stateWaitFuture.wait_for(std::chrono::seconds(1)) ==
                std::future_status::ready,
            "Shutdown left a state waiter blocked");
    stateWaiter.join();

    std::cout << "Client notification delivery tests passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
