#include "ClientInput.h"

#include "bingo/platform/TerminalInput.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

class TerminalInputActivity {
private:
    ClientMessageQueue& messageQueue;

public:
    explicit TerminalInputActivity(ClientMessageQueue& queue)
        : messageQueue(queue) {
        std::lock_guard<std::mutex> lock(messageQueue.mutex);
        ++messageQueue.activeTerminalReaders;
    }

    ~TerminalInputActivity() {
        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);
            if (messageQueue.activeTerminalReaders > 0) {
                --messageQueue.activeTerminalReaders;
            }
        }

        messageQueue.condition.notify_all();
    }

    TerminalInputActivity(const TerminalInputActivity&) = delete;
    TerminalInputActivity& operator=(const TerminalInputActivity&) = delete;
};

bool canDisplayQueuedNotifications(const ClientMessageQueue& queue) {
    return queue.activeTerminalReaders == 0 &&
           !queue.terminalNotifications.empty();
}

} // namespace

std::vector<std::string> takeTerminalNotifications(
    ClientMessageQueue& messageQueue
) {
    std::vector<std::string> notifications;

    {
        std::lock_guard<std::mutex> lock(messageQueue.mutex);
        notifications.assign(
            messageQueue.terminalNotifications.begin(),
            messageQueue.terminalNotifications.end());
        messageQueue.terminalNotifications.clear();
    }

    return notifications;
}

void displayTerminalNotifications(
    const std::vector<std::string>& notifications
) {
    if (notifications.empty()) {
        return;
    }

    std::lock_guard<std::mutex> outputLock(
        bingo::platform::TerminalInput::outputMutex());

    for (const auto& notification : notifications) {
        std::cout << "\n" << notification << '\n';
    }

    std::cout.flush();
}

void waitForClientState(
    ClientMessageQueue& queue,
    const std::function<bool(const ClientMessageQueue&)>& complete
) {
    std::unique_lock<std::mutex> lock(queue.mutex);

    while (!complete(queue)) {
        queue.condition.wait(lock, [&] {
            return complete(queue) ||
                   canDisplayQueuedNotifications(queue);
        });

        if (complete(queue)) {
            break;
        }

        std::vector<std::string> notifications(
            queue.terminalNotifications.begin(),
            queue.terminalNotifications.end());
        queue.terminalNotifications.clear();

        lock.unlock();
        displayTerminalNotifications(notifications);
        lock.lock();
    }
}

bingo::protocol::Message waitForResponse(
    ClientMessageQueue& messageQueue,
    std::uint64_t requestId
) {
    std::unique_lock<std::mutex> lock(messageQueue.mutex);
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::seconds(15);

    while (true) {
        const bool completed = messageQueue.condition.wait_until(
            lock,
            deadline,
            [&] {
                return canDisplayQueuedNotifications(messageQueue) ||
                       messageQueue.isStopped() ||
                       messageQueue.isOpponentDisconnected() ||
                       std::any_of(
                           messageQueue.messages.begin(),
                           messageQueue.messages.end(),
                           [&](const auto& message) {
                               return message.requestId == requestId;
                           });
            });

        if (!completed) {
            throw std::runtime_error(
                "Timed out waiting for server response");
        }

        if (canDisplayQueuedNotifications(messageQueue)) {
            std::vector<std::string> notifications(
                messageQueue.terminalNotifications.begin(),
                messageQueue.terminalNotifications.end());
            messageQueue.terminalNotifications.clear();

            lock.unlock();
            displayTerminalNotifications(notifications);
            lock.lock();
            continue;
        }

        break;
    }

    for (auto it = messageQueue.messages.begin();
         it != messageQueue.messages.end(); ++it) {
        if (it->requestId == requestId) {
            auto response = std::move(*it);
            messageQueue.messages.erase(it);
            return response;
        }
    }

    bingo::protocol::Message disconnectedResponse;
    disconnectedResponse.type =
        bingo::protocol::MessageType::ERROR_MESSAGE;
    disconnectedResponse.requestId = requestId;
    disconnectedResponse.payload = {
        {"message", messageQueue.isOpponentDisconnected()
            ? "Your opponent disconnected"
            : "Connection to BINGO Server was lost"}
    };

    return disconnectedResponse;
}

std::optional<std::string> readMenuInput(
    ClientMessageQueue& messageQueue,
    const std::string& prompt,
    bool stopOnRestore
) {
    TerminalInputActivity activity(messageQueue);
    bingo::platform::TerminalInput terminalInput;

    return terminalInput.readLine(
        prompt,
        [&] {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            if (messageQueue.isStopped() ||
                messageQueue.isOpponentDisconnected() ||
                (stopOnRestore && (messageQueue.resumedRoom ||
                                   messageQueue.isGameStarted()))) {
                return bingo::platform::InputState::STOP;
            }

            return bingo::platform::InputState::ENABLED;
        },
        [&] { return takeTerminalNotifications(messageQueue); }
    );
}

void receiveKeyboardInput(
    ClientMessageQueue& messageQueue,
    std::uint64_t playerId
) {
    TerminalInputActivity activity(messageQueue);

    try {
        bingo::platform::TerminalInput terminalInput;

        while (true) {
            const auto input = terminalInput.readLine(
                "\nEnter a number between 1 and 25: ",
                [&] {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);

                    if (messageQueue.isStopped() ||
                        messageQueue.isGameOver() ||
                        messageQueue.isOpponentDisconnected()) {
                        return bingo::platform::InputState::STOP;
                    }

                    if (!messageQueue.isGameStarted() ||
                        messageQueue.currentPlayerId != playerId ||
                        messageQueue.isMovePending() ||
                        messageQueue.hasInputAvailable()) {
                        return bingo::platform::InputState::DISABLED;
                    }

                    return bingo::platform::InputState::ENABLED;
                },
                [&] { return takeTerminalNotifications(messageQueue); }
            );

            if (!input.has_value()) {
                break;
            }

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.isStopped() ||
                    messageQueue.isGameOver() ||
                        messageQueue.isOpponentDisconnected()) {
                    break;
                }

                if (messageQueue.currentPlayerId != playerId ||
                    messageQueue.isMovePending() ||
                    messageQueue.hasInputAvailable()) {
                    continue;
                }

                messageQueue.publishInput(*input);
            }

            messageQueue.condition.notify_all();
        }
    }
    catch (const std::exception& exception) {
        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);
            messageQueue.inputError = exception.what();
            messageQueue.stop();
        }

        messageQueue.condition.notify_all();
    }
}
