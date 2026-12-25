#ifndef BINGO_CLIENT_TERMINAL_RENDERING_H
#define BINGO_CLIENT_TERMINAL_RENDERING_H
#include <nlohmann/json.hpp>
void displayBoard(const nlohmann::json& board, const nlohmann::json& history);
#endif
