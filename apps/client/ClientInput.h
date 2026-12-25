#ifndef BINGO_CLIENT_INPUT_H
#define BINGO_CLIENT_INPUT_H
#include "ClientState.h"
#include <cstdint>
#include <optional>
#include <string>
bingo::protocol::Message waitForResponse(ClientMessageQueue&, std::uint64_t);
std::optional<std::string> readMenuInput(ClientMessageQueue&, const std::string&);
void receiveKeyboardInput(ClientMessageQueue&, std::uint64_t);
#endif
