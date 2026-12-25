#include "ClientInput.h"
#include "bingo/platform/TerminalInput.h"
#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
bingo::protocol::Message waitForResponse(
    ClientMessageQueue& messageQueue,
    std::uint64_t requestId
) {
    std::unique_lock<std::mutex> lock(messageQueue.mutex);

    const bool completed = messageQueue.condition.wait_for(
        lock,
        std::chrono::seconds(15),
        [&]() {
            for (const auto& message : messageQueue.messages) {
                if (message.requestId == requestId) {
                    return true;
                }
            }

            return messageQueue.stopped ||
                   messageQueue.opponentDisconnected;
        }
    );

    if (!completed) {
        throw std::runtime_error(
            "Timed out waiting for server response"
        );
    }

    for (auto it = messageQueue.messages.begin();
         it != messageQueue.messages.end();
         ++it) {

        if (it->requestId == requestId) {
            auto response = std::move(*it);
            messageQueue.messages.erase(it);
            return response;
        }
         }

    // Return an ERROR response when the connection or room session ends.
    bingo::protocol::Message disconnectedResponse;

    disconnectedResponse.type =
        bingo::protocol::MessageType::ERROR_MESSAGE;

    disconnectedResponse.requestId = requestId;

    if (messageQueue.opponentDisconnected) {
        disconnectedResponse.payload = {
                {"message", "Your opponent disconnected"}
        };
    }
    else {
        disconnectedResponse.payload = {
                {"message", "Connection to BINGO Server was lost"}
        };
    }

    return disconnectedResponse;
}

std::optional<std::string> readMenuInput(
    ClientMessageQueue& messageQueue,
    const std::string& prompt
) {
    bingo::platform::TerminalInput terminalInput;

    return terminalInput.readLine(
        prompt,
        [&]() {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            if (messageQueue.stopped ||
                messageQueue.opponentDisconnected) {
                return bingo::platform::InputState::STOP;
            }

            return bingo::platform::InputState::ENABLED;
        }
    );
}

void receiveKeyboardInput(
    ClientMessageQueue& messageQueue,
    std::uint64_t playerId
) {
    try {
        bingo::platform::TerminalInput terminalInput;

        while (true) {
            const auto input = terminalInput.readLine(
                "\nEnter a number between 1 and 25: ",
                [&]() {
                    std::lock_guard<std::mutex> lock(messageQueue.mutex);

                    if (messageQueue.stopped ||
                        messageQueue.gameOver) {
                        return bingo::platform::InputState::STOP;
                    }

                    if (!messageQueue.gameStarted ||
                        messageQueue.currentPlayerId != playerId ||
                        messageQueue.movePending ||
                        messageQueue.inputAvailable) {
                        return bingo::platform::InputState::DISABLED;
                    }

                    return bingo::platform::InputState::ENABLED;
                }
            );

            if (!input.has_value()) {
                break;
            }

            {
                std::lock_guard<std::mutex> lock(messageQueue.mutex);

                if (messageQueue.stopped ||
                    messageQueue.gameOver) {
                    break;
                }

                if (messageQueue.currentPlayerId != playerId ||
                    messageQueue.movePending ||
                    messageQueue.inputAvailable) {
                    continue;
                }

                messageQueue.inputValue = *input;
                messageQueue.inputAvailable = true;
            }

            messageQueue.condition.notify_all();
        }
    }
    catch (const std::exception& exception) {
        {
            std::lock_guard<std::mutex> lock(messageQueue.mutex);

            messageQueue.inputError = exception.what();
            messageQueue.stopped = true;
        }

        messageQueue.condition.notify_all();
    }
}

