# BINGO – Cross-Platform Multiplayer Game

## Overview

BINGO is a two-player multiplayer Bingo game developed in C++20. It uses TCP networking to allow players to connect to a central server and play together.

The project is designed to run on both Linux and Windows, with a shared codebase and platform-specific terminal input handling.

## Features

- Two-player multiplayer gameplay.
- Cross-platform support for Linux and Windows.
- TCP communication using Boost.Asio.
- JSON-based message protocol.
- Room creation and joining.
- Player ready system.
- Server-authoritative game logic.
- Randomly generated 5×5 Bingo boards.
- Turn-based number calling.
- Row, column, and diagonal line detection.
- Rematch support.
- Player disconnect detection and room cleanup.
- Unit tests for protocol, framing, rooms, and game logic.

## Technologies Used

- **C++20** – Core programming language.
- **CMake** – Build system.
- **Boost.Asio** – TCP networking.
- **nlohmann/json** – JSON message serialization.
- **Threads** – Multithreading.
- **Git and GitHub** – Version control.

## Project Structure

```text
BINGO/
├── apps/
│   ├── client/
│   └── server/
├── common/
│   ├── include/
│   └── src/
│       ├── network/
│       └── protocol/
├── platform/
│   ├── include/
│   └── src/
│       ├── linux/
│       └── windows/
├── server/
│   ├── include/
│   └── src/
├── tests/
├── CMakeLists.txt
└── README.md
```

## Requirements

- C++20-compatible compiler.
- CMake 3.20 or newer.
- Boost development libraries (including Boost.Asio).
- nlohmann/json version 3.2.0 or newer.
- Threads support.

## Installation

### Linux (Ubuntu / Debian-based distributions)

Install the required dependencies:

```bash
sudo apt update
sudo apt install build-essential cmake libboost-dev nlohmann-json3-dev
```

### Windows

The project can be built using MinGW through MSYS2 UCRT64.

Install the required packages in the MSYS2 UCRT64 terminal:

```bash
pacman -S --needed \
    mingw-w64-ucrt-x86_64-gcc \
    mingw-w64-ucrt-x86_64-cmake \
    mingw-w64-ucrt-x86_64-ninja \
    mingw-w64-ucrt-x86_64-boost \
    mingw-w64-ucrt-x86_64-nlohmann-json
```

Make sure CLion is configured to use the MSYS2 UCRT64 compiler and tools.

## Clone the Repository

```bash
git clone -b v.2 https://github.com/Ajays1210/BINGO.git
cd BINGO
```

## Build Instructions

The following commands work on both Linux and Windows terminals where CMake and the compiler are configured correctly.

### 1. Configure the project

```bash
cmake -S . -B build
```

### 2. Build the project

```bash
cmake --build build --parallel
```

The executables are generated in:

```text
build/bin/
```

The main executables are:

- `bingo_server`
- `bingo_client`

## Running the Game

BINGO uses a client-server architecture. One machine runs the server, and players connect using the client.

### 1. Start the server

On the machine hosting the game, run:

**Linux:**

```bash
./build/bin/bingo_server
```

**Windows:**

```powershell
.\build\bin\bingo_server.exe
```

The server listens for TCP connections on port **4000**.

### 2. Start a client

On each player's machine, run:

**Linux:**

```bash
./build/bin/bingo_client
```

**Windows:**

```powershell
.\build\bin\bingo_client.exe
```

The client will ask:

```text
Enter BINGO Server IP address (press Enter for localhost):
```

- For a game on the same machine, press Enter to use `127.0.0.1`.
- For a game over a local network, enter the server machine's local IP address.

For example:

```text
10.192.99.148
```

Both players must connect to the same server.

**Note:** For LAN multiplayer, both machines must be on a network that allows communication between them. The server machine's firewall must allow incoming TCP connections on port 4000.

## Running Tests

After building the project, run:

```bash
ctest --test-dir build --output-on-failure
```

The test suite covers:

- Protocol serialization and validation.
- TCP frame handling.
- Room management.
- Bingo game logic.

## How the Game Works

1. The first player connects and creates a room.
2. The second player connects and joins that room.
3. Both players mark themselves as ready.
4. The server starts the game and generates the game state.
5. Players take turns calling numbers from 1 to 25.
6. The server validates moves and updates the game state.
7. The first player to complete five Bingo lines wins.

Winning lines include:

- Horizontal rows.
- Vertical columns.
- Both diagonals.

Players can request a rematch after a game ends.

## Architecture

The project separates responsibilities into several components:

- **Client:** Handles player interaction and communicates with the server.
- **Server:** Manages connections, rooms, player state, and game sessions.
- **Protocol:** Defines JSON messages and TCP frame serialization.
- **Network:** Handles TCP communication using Boost.Asio.
- **Platform:** Provides platform-specific terminal input implementations.
- **Tests:** Validate protocol, framing, room management, and game logic.

The server is authoritative: clients send requests, while the server validates moves and maintains the official game state.

## Development Status

Current functionality:

- Core multiplayer gameplay implemented.
- Linux and Windows builds supported.
- Linux-to-Windows LAN multiplayer tested.
- Room creation and joining tested.
- Ready system and turn handling tested.
- Rematches tested.
- Player disconnection and server-side cleanup tested.
- Automated tests passing.

Future improvements:

- Internet multiplayer hosting.
- Graphical user interface.
- Further user experience improvements.

## Project Purpose

This project is also a practical learning exercise focused on:

- Modern C++ programming.
- TCP socket programming.
- Client-server architecture.
- Multithreading and synchronization.
- Cross-platform development.
- CMake and dependency management.
- Unit testing and debugging.