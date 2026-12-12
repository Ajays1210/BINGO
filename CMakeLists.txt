cmake_minimum_required(VERSION 3.16)

project(BINGO LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Standalone BINGO game
add_executable(bingo
        main.cpp
        common/Game.cpp
)

# BINGO server
add_executable(bingo_server
        server/main.cpp
        common/Game.cpp
)

# BINGO client with terminal UI
add_executable(bingo_client
        client/main.cpp
        client/TerminalUI.cpp
)