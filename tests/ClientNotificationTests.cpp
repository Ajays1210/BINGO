#include "ClientInput.h"

#include <chrono>
#include <future>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace {

class CoutRedirect {
public:
    explicit CoutRedirect(std::ostream& destination)
        : original(std::cout.rdbuf(destination.rdbuf())) {}

    ~CoutRedirect() {
        std::cout.rdbuf(original);
    }

    CoutRedirect(const CoutRedirect&) = delete;
    CoutRedirect& operator=(const CoutRedirect&) = delete;

private:
    std::streambuf* original;
};

class ThreadJoiner {
public:
    explicit ThreadJoiner(std::thread& value) : thread(value) {}

    ~ThreadJoiner() {
        if (thread.joinable()) {
            thread.join();
        }
    }

private:
    std::thread& thread;
};

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void pushNotification(ClientMessageQueue& queue, std::string value) {
    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        queue.terminalNotifications.push_back(std::move(value));
    }

    queue.condition.notify_all();
}

} // namespace

int main() try {
    ClientMessageQueue lifecycle;
    require(!lifecycle.isGameStarted() && !lifecycle.isGameOver() &&
                !lifecycle.isStopped(),
            "Initial client lifecycle state is invalid");

    lifecycle.setPhase(ClientPhase::InRoom);
    lifecycle.startGame();
    require(lifecycle.isGameStarted() && !lifecycle.isGameOver(),
            "GAME_START did not enter the playing state");

    lifecycle.setGameOverPendingNotification(true);
    require(lifecycle.isGameOver() &&
                !lifecycle.isGameOverMessageReceived(),
            "GAME_STATE did not enter the pending game-over state");

    lifecycle.setGameOverNotificationReceived();
    require(lifecycle.isGameOverMessageReceived(),
            "GAME_OVER notification was not recorded");

    lifecycle.publishInput("7");
    require(lifecycle.hasInputAvailable(),
            "Published keyboard input was not made available");
    lifecycle.markMovePending();
    require(lifecycle.isMovePending() &&
                !lifecycle.hasInputAvailable(),
            "Move reservation did not update the input state");
    lifecycle.clearMovePending();

    lifecycle.setPhase(ClientPhase::OpponentDisconnected);
    require(lifecycle.isOpponentDisconnected(),
            "Opponent disconnect state was not recorded");
    lifecycle.acknowledgeOpponentDisconnect();
    require(!lifecycle.isOpponentDisconnected() &&
                !lifecycle.isGameStarted(),
            "Opponent disconnect acknowledgement did not reset the room");

    // Choosing "rematch" must not erase a departure that has just arrived.
    lifecycle.setPhase(ClientPhase::OpponentDisconnected);
    require(!lifecycle.beginRematch() && lifecycle.isOpponentDisconnected(),
            "Rematch overwrote the opponent's departure");
    lifecycle.setPhase(ClientPhase::GameOver);
    require(lifecycle.beginRematch() && !lifecycle.isGameStarted(),
            "Rematch did not reset a finished game");

    // Connection notices mention a game only while one is being played.
    lifecycle.setPhase(ClientPhase::InRoom);
    require(lifecycle.connectionNotice("Bob", false).find("game") ==
                std::string::npos &&
                lifecycle.connectionNotice("Bob", true) == "Bob reconnected.",
            "A lobby notice mentions a game");
    lifecycle.setPhase(ClientPhase::Playing);
    require(lifecycle.connectionNotice("Bob", false) ==
                "Bob lost connection. The game is paused while they reconnect.",
            "Wrong notice during a game");

    lifecycle.stop();
    require(lifecycle.isStopped(),
            "Client stop did not enter the stopped state");
    require(!lifecycle.beginRematch() && lifecycle.isStopped(),
            "Rematch overwrote the stopped state");

    ClientMessageQueue queue;
    std::ostringstream captured;
    CoutRedirect redirect(captured);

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

    require(response.type == bingo::protocol::MessageType::ROOM_CREATED,
            "Notification handling changed request response matching");
    require(response.requestId == 42,
            "Notification was returned as a request response");
    require(captured.str().find("Player Opponent is ready!") !=
                std::string::npos,
            "PLAYER_READY notification was not displayed");
    require(captured.str().find("A rematch has been requested!") !=
                std::string::npos,
            "REMATCH notification was not displayed");

    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        require(queue.terminalNotifications.empty(),
                "Delivered notifications remained queued");
    }

    // A live terminal reader owns notification display and prompt redraw.
    // A response waiter must leave its notification queue untouched.
    ClientMessageQueue activeInputQueue;
    {
        std::lock_guard<std::mutex> lock(activeInputQueue.mutex);
        activeInputQueue.activeTerminalReaders = 1;
        activeInputQueue.terminalNotifications.push_back(
            "Opponent is ready while input is active");
        bingo::protocol::Message activeResponse;
        activeResponse.type = bingo::protocol::MessageType::ROOM_JOINED;
        activeResponse.requestId = 77;
        activeInputQueue.messages.push_back(activeResponse);
    }

    const auto activeResponse = waitForResponse(activeInputQueue, 77);
    require(activeResponse.type == bingo::protocol::MessageType::ROOM_JOINED,
            "Active-input response was not matched");
    {
        std::lock_guard<std::mutex> lock(activeInputQueue.mutex);
        require(activeInputQueue.terminalNotifications.size() == 1,
                "Response waiter stole a notification from the active input reader");
        activeInputQueue.activeTerminalReaders = 0;
    }

    // A late response for an earlier request cannot satisfy a different ID.
    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        queue.stop();
        bingo::protocol::Message late;
        late.type = bingo::protocol::MessageType::ROOM_CREATED;
        late.requestId = 41;
        queue.messages.push_back(late);
    }

    queue.condition.notify_all();
    const auto missing = waitForResponse(queue, 44);
    require(missing.type == bingo::protocol::MessageType::ERROR_MESSAGE &&
                missing.requestId == 44,
            "Late response satisfied a different request ID");

    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        require(queue.messages.size() == 1 &&
                    queue.messages.front().requestId == 41,
                "Late response was removed or reclassified as a notification");
        queue.setPhase(ClientPhase::Connected);

        bingo::protocol::Message expected;
        expected.type = bingo::protocol::MessageType::ROOM_JOINED;
        expected.requestId = 45;
        queue.messages.push_back(expected);
    }

    const auto matched = waitForResponse(queue, 45);
    require(matched.type == bingo::protocol::MessageType::ROOM_JOINED,
            "Normal request matching changed after a late response");
    require(captured.str().find("ROOM_CREATED") == std::string::npos,
            "Late response was displayed as a terminal notification");

    // Response waiters wake independently for receiver stop and opponent leave.
    for (const bool opponentDisconnect : {false, true}) {
        ClientMessageQueue waiting;
        std::promise<bingo::protocol::Message> resultPromise;
        auto resultFuture = resultPromise.get_future();
        std::promise<void> enteredPromise;
        auto enteredFuture = enteredPromise.get_future();

        std::thread waiter([&] {
            enteredPromise.set_value();
            resultPromise.set_value(waitForResponse(waiting, 91));
        });
        ThreadJoiner waiterJoiner(waiter);

        require(enteredFuture.wait_for(std::chrono::seconds(1)) ==
                    std::future_status::ready,
                "Response waiter did not start");

        {
            std::lock_guard<std::mutex> lock(waiting.mutex);
            if (opponentDisconnect) {
                waiting.setPhase(ClientPhase::OpponentDisconnected);
            }
            else {
                waiting.stop();
            }
        }

        waiting.condition.notify_all();
        require(resultFuture.wait_for(std::chrono::seconds(1)) ==
                    std::future_status::ready,
                "Response waiter remained blocked after disconnect/stop");

        const auto disconnected = resultFuture.get();
        require(disconnected.type ==
                    bingo::protocol::MessageType::ERROR_MESSAGE &&
                    disconnected.requestId == 91,
                "Disconnect/stop produced an invalid response-wait result");
        require(disconnected.payload.at("message").get<std::string>() ==
                    (opponentDisconnect
                        ? "Your opponent disconnected"
                        : "Connection to BINGO Server was lost"),
                "Disconnect/stop produced the wrong connection message");

        waiter.join();
    }

    // State waiters wake on receiver shutdown and opponent disconnect.
    for (const bool opponentDisconnect : {false, true}) {
        ClientMessageQueue waiting;
        std::promise<void> finishedPromise;
        auto finishedFuture = finishedPromise.get_future();

        std::thread waiter([&] {
            waitForClientState(waiting, [](const auto& state) {
                return state.isStopped() || state.isOpponentDisconnected() ||
                       state.stateVersion > 0;
            });
            finishedPromise.set_value();
        });
        ThreadJoiner waiterJoiner(waiter);

        {
            std::lock_guard<std::mutex> lock(waiting.mutex);
            if (opponentDisconnect) {
                waiting.setPhase(ClientPhase::OpponentDisconnected);
            }
            else {
                waiting.stop();
            }
        }

        waiting.condition.notify_all();
        require(finishedFuture.wait_for(std::chrono::seconds(1)) ==
                    std::future_status::ready,
                "Game-state waiter remained blocked after disconnect/stop");

        waiter.join();
    }

    {
        std::lock_guard<std::mutex> lock(queue.mutex);
        queue.stop();
    }

    queue.condition.notify_all();
    const auto stoppedResponse = waitForResponse(queue, 43);
    require(stoppedResponse.type == bingo::protocol::MessageType::ERROR_MESSAGE,
            "Shutdown did not release a response waiter");

    std::promise<void> repeatedStopFinished;
    auto repeatedStopFuture = repeatedStopFinished.get_future();

    std::thread repeatedStopWaiter([&] {
        waitForClientState(queue, [](const auto& state) {
            return state.isStopped();
        });
        repeatedStopFinished.set_value();
    });
    ThreadJoiner repeatedStopJoiner(repeatedStopWaiter);

    for (int i = 0; i < 3; ++i) {
        {
            std::lock_guard<std::mutex> lock(queue.mutex);
            queue.stop();
        }
        queue.condition.notify_all();
    }

    require(repeatedStopFuture.wait_for(std::chrono::seconds(1)) ==
                std::future_status::ready,
            "Repeated stop notifications left a state waiter blocked");

    repeatedStopWaiter.join();

    std::cout << "Client notification delivery tests passed\n";
    return 0;
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
