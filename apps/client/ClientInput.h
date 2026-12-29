#ifndef BINGO_CLIENT_INPUT_H
#define BINGO_CLIENT_INPUT_H
#include "ClientState.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
bingo::protocol::Message waitForResponse(ClientMessageQueue&, std::uint64_t);
std::optional<std::string> readMenuInput(ClientMessageQueue&, const std::string&,
                                         bool stopOnRestore = false);
void receiveKeyboardInput(ClientMessageQueue&, std::uint64_t);
std::vector<std::string> takeTerminalNotifications(ClientMessageQueue&);
void displayTerminalNotifications(const std::vector<std::string>&);
void waitForClientState(ClientMessageQueue&,
                        const std::function<bool(const ClientMessageQueue&)>&);
#endif
