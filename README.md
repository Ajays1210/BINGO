# BINGO – Cross-Platform Multiplayer Game

## Overview

BINGO is a two-player multiplayer Bingo game developed in **C++20**. It uses TCP networking and a client-server architecture to allow two players to play together over a local network.

The project supports both Linux and Windows through a shared codebase, with platform-specific terminal input handling.

## Features

- Two-player multiplayer gameplay.
- Cross-platform support for Linux and Windows.
- TCP networking using Boost.Asio.
- JSON-based communication protocol.
- Message framing over TCP.
- Room creation and joining.
- Player ready system.
- Server-authoritative game logic.
- Randomly generated 5×5 Bingo boards.
- Turn-based number calling.
- Horizontal, vertical and diagonal line detection.
- Rematch support.
- Player disconnect detection and room cleanup.
- Automated unit, integration and multiplayer tests.
- Cross-platform continuous integration using GitHub Actions.

## Technologies Used

- **C++20** – Core programming language.
- **CMake** – Cross-platform build system.
- **Boost.Asio** – TCP networking.
- **nlohmann/json** – JSON serialization.
- **Threads** – Concurrent client handling.
- **Git and GitHub** – Version control.
- **GitHub Actions** – Automated cross-platform builds and tests.

## Project Structure

```text
BINGO/
├── .github/
│   └── workflows/
│       └── ci.yml                       # Linux and Windows CI workflow
├── apps/
│   ├── client/
│   │   ├── main.cpp                     # Client entry point
│   │   ├── ClientApplication.*          # Application coordination
│   │   ├── ClientConnection.*           # Connection and handshake
│   │   ├── ClientRoomWorkflow.*         # Room operations
│   │   ├── ClientGameWorkflow.*         # Gameplay and move handling
│   │   ├── ClientRematchWorkflow.*      # Rematch flow
│   │   ├── ClientShutdown.*             # Client shutdown
│   │   ├── ClientInput.*                # Keyboard and menu input
│   │   ├── ClientRequests.*             # Request/response handling
│   │   ├── ClientReceiver.*             # Asynchronous message receiving
│   │   ├── ClientSession.h              # Shared session state
│   │   ├── ClientState.h                # Message queue state
│   │   └── TerminalRendering.*          # Terminal and board rendering
│   └── server/
│       └── main.cpp                     # Server entry point
├── common/
│   ├── include/bingo/
│   │   ├── network/
│   │   └── protocol/
│   └── src/
│       ├── network/
│       └── protocol/
├── server/
│   ├── include/bingo/server/
│   └── src/
│       ├── TcpServer.cpp
│       ├── TcpServerClient.cpp
│       ├── TcpServerRequests.cpp
│       ├── TcpServerRoomRequests.cpp
│       ├── TcpServerGameRequests.cpp
│       ├── TcpServerRematch.cpp
│       ├── TcpServerDisconnect.cpp
│       ├── TcpServerMessaging.cpp
│       ├── Game.cpp
│       ├── Room.cpp
│       └── RoomManager.cpp
├── platform/
│   ├── include/
│   └── src/
│       ├── linux/
│       └── windows/
├── tests/
│   ├── multiplayer/
│   └── ...                              # Automated test suites
├── CMakeLists.txt
└── README.md
```

## Requirements

- C++20-compatible compiler.
- CMake 3.20 or newer.
- Boost development libraries with Boost.Asio.
- nlohmann/json 3.2.0 or newer.
- Threads support.

### Linux

On Ubuntu or Debian-based distributions:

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

Configure CLion to use the MSYS2 UCRT64 toolchain.

## Clone the Repository

```bash
git clone -b v.2 https://github.com/Ajays1210/BINGO.git
cd BINGO
```

## Build Instructions

### 1. Configure

```bash
cmake -S . -B build
```

### 2. Build

```bash
cmake --build build --parallel
```

The executables are generated inside the configured CMake build directory.

Main executables:

- `bingo_server`
- `bingo_client`

## Running the Game

BINGO uses a client-server architecture. One machine hosts the server, and both players connect through their clients.

### 1. Start the server

Linux:

```bash
./build/bin/bingo_server
```

Windows:

```powershell
.\build\bin\bingo_server.exe
```

The server listens on TCP port **4000**.

### 2. Start the clients

Linux:

```bash
./build/bin/bingo_client
```

Windows:

```powershell
.\build\bin\bingo_client.exe
```

The client asks for the server IP address.

- For a game on the same machine, press Enter to use `127.0.0.1`.
- For LAN multiplayer, enter the local IP address of the server machine.

For example:

```text
192.168.1.100
```

Both players must connect to the same server.

**Network note:** The server machine's firewall must allow incoming TCP connections on port 4000. Both machines must be on a network that allows communication between them.

## How the Game Works

1. The first player connects and creates a room.
2. The second player connects and joins that room.
3. Both players mark themselves as ready.
4. The server starts the game and provides each player with their board.
5. Players take turns calling numbers from 1 to 25.
6. The server validates moves and broadcasts updated game states.
7. The first player to complete five Bingo lines wins.

Winning lines include:

- Horizontal rows.
- Vertical columns.
- Both diagonals.

Players can request a rematch after a game ends.

## Architecture

The client entry point starts the application coordinator, which delegates connection setup, room, game, rematch and shutdown workflows to focused modules. Input, request handling, asynchronous receiving, shared queue state and terminal rendering have separate components.

The server entry point starts `TcpServer`. Dedicated implementation files handle client handshakes, request dispatch, room requests, game moves, rematches, disconnect cleanup and session messaging.

`RoomManager`, `Room` and `Game` handle room management and game behavior. The common networking component provides TCP operations, while protocol components define JSON messages and TCP framing.

Platform-specific terminal input is selected by CMake.

The server is authoritative: clients send requests, while the server validates moves and maintains the official game state.

## Testing

The project includes **20 automated CTest suites** covering protocol validation, TCP networking, server lifecycle, game logic, multiplayer workflows, concurrency, disconnect handling and client notifications.

Run all tests after building:

```bash
ctest --test-dir build --output-on-failure
```

### Test Coverage

| Test Suite | Coverage |
|---|---|
| ProtocolTests | Message serialization and validation |
| FrameTests | TCP message framing |
| RoomTests | Room management |
| GameTests | Bingo game logic |
| TcpConnectionTests | TCP connection behavior |
| ServerIntegrationTests | Real client-server integration |
| ServerShutdownEdgeCaseTests | Server shutdown and lifecycle edge cases |
| HandshakeValidationTests | Initial handshake validation |
| RequestValidationTests | Client request validation |
| RandomizedGameTests | Randomized game scenarios |
| AutomatedGameplayTests | Automated multiplayer gameplay |
| AutomatedRematchTests | Rematch workflows |
| AutomatedDisconnectTests | Multiplayer disconnect handling |
| AutomatedRoomLifecycleTests | Room lifecycle scenarios |
| AutomatedReadyOrderingTests | Player readiness notification ordering |
| AutomatedReadyDisconnectTests | Disconnect handling during readiness |
| AutomatedMoveConcurrencyTests | Concurrent move handling |
| AutomatedMoveDisconnectTests | Move and disconnect synchronization |
| AutomatedPartialFrameDisconnectTests | Recovery from partial-frame disconnects |
| ClientNotificationTests | Client notification and workflow reliability |

All **20 test suites** are registered with CTest.

The test suite includes unit tests, real TCP client-server interactions and automated multiplayer scenarios designed to exercise networking, protocol validation, concurrency and lifecycle behavior.

## Continuous Integration

The project uses **GitHub Actions** to automatically build and test the code on both Linux and Windows.

The workflow is located at:

```text
.github/workflows/ci.yml
```

It runs on:

- Pushes to the `v.2` branch.
- Pull requests targeting the `v.2` branch.
- Manual workflow dispatch.

The workflow performs:

1. Repository checkout.
2. Dependency installation.
3. CMake configuration.
4. Project compilation.
5. Execution of all CTest suites.

View the workflow results:

[GitHub Actions – BINGO CI](https://github.com/Ajays1210/BINGO/actions)

## Development Status

Implemented:

- Core two-player multiplayer gameplay.
- Linux and Windows support.
- TCP client-server communication.
- JSON-based message protocol and TCP framing.
- Room creation and joining.
- Player readiness and turn handling.
- Server-authoritative game logic.
- Rematch support.
- Player disconnection detection and cleanup.
- Automated unit, integration and multiplayer tests.
- Concurrency-focused automated tests.
- Client notification handling.
- Cross-platform GitHub Actions CI.

### Future Improvements

- Graphical user interface.
- Internet multiplayer hosting.
- Further user experience improvements.

## Project Purpose

This project is a practical learning exercise focused on:

- Modern C++ programming.
- TCP socket programming.
- Client-server architecture.
- Asynchronous networking.
- Multithreading and synchronization.
- Cross-platform development.
- CMake and dependency management.
- Unit and integration testing.
- Debugging and software design.