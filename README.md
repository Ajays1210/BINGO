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
- Asynchronous TCP networking.
- Automated unit and integration tests.

## Technologies Used

- **C++20** – Core programming language.
- **CMake** – Cross-platform build system.
- **Boost.Asio** – TCP networking.
- **nlohmann/json** – JSON serialization.
- **Threads** – Concurrent client handling.
- **Git and GitHub** – Version control.

## Project Structure

```text
BINGO/
├── apps/
│   ├── client/
│   │   ├── main.cpp                    # Client entry point
│   │   ├── ClientApplication.*         # Application coordination
│   │   ├── ClientConnection.*          # Startup and CONNECT handshake
│   │   ├── ClientRoomWorkflow.*        # Room menu and room operations
│   │   ├── ClientGameWorkflow.*        # Gameplay and move handling
│   │   ├── ClientRematchWorkflow.*     # Rematch flow
│   │   ├── ClientShutdown.*            # Input, receiver and connection shutdown
│   │   ├── ClientInput.*               # Keyboard/menu input
│   │   ├── ClientRequests.*            # Request/response waits and sends
│   │   ├── ClientReceiver.*            # Async receive and message processing
│   │   ├── ClientSession.h             # Shared workflow/session state
│   │   ├── ClientState.h               # Shared message queue state
│   │   └── TerminalRendering.*         # Terminal and board rendering
│   └── server/
│       └── main.cpp                    # Server entry point
├── common/
│   ├── include/bingo/
│   │   ├── network/TcpConnection.h
│   │   └── protocol/                   # Message types, messages and frames
│   └── src/
│       ├── network/TcpConnection.cpp  # Sync/async TCP operations and shutdown
│       └── protocol/                   # JSON message and frame implementation
├── server/
│   ├── include/bingo/server/           # TcpServer, Room, RoomManager and Game APIs
│   └── src/
│       ├── TcpServer.cpp               # Listener and server lifecycle
│       ├── TcpServerClient.cpp         # CONNECT handshake and request loop
│       ├── TcpServerRequests.cpp       # Request dispatch
│       ├── TcpServerRoomRequests.cpp   # Room creation, joining and ready
│       ├── TcpServerGameRequests.cpp   # Moves and game broadcasts
│       ├── TcpServerRematch.cpp        # Rematch coordination
│       ├── TcpServerDisconnect.cpp     # Disconnect notification and cleanup
│       ├── TcpServerMessaging.cpp      # Session-serialized sends
│       ├── Game.cpp                    # Server-authoritative game rules
│       ├── Room.cpp                    # Room state and rules
│       └── RoomManager.cpp             # Room registry
├── platform/                           # Linux and Windows terminal input
├── tests/                              # Six CTest suites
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

The executables are generated in the `bin` directory inside the configured CMake build directory.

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

The client asks for the server IP address:

```text
Enter BINGO Server IP address (press Enter for localhost):
```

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

The client entry point starts the application coordinator, which delegates connection setup, room, game, rematch, and shutdown workflows to focused modules. Input, request handling, asynchronous receiving, shared queue state, and terminal rendering have separate components.

The server entry point starts `TcpServer`. The server keeps shared registries and lifecycle state, while dedicated implementation files handle client handshakes, request dispatch, room requests, game moves, rematches, disconnect cleanup, and session messaging. `RoomManager`, `Room`, and `Game` own room and game behavior. The common networking component provides synchronous and asynchronous TCP operations; protocol components define JSON messages and TCP framing. Platform-specific terminal input is selected by CMake.

The server is authoritative: clients send requests, while the server validates moves and maintains the official game state.

## Testing

The project includes ten automated test suites, including protocol and frame
validation, room and game rules, randomized gameplay, request and handshake
validation, and real TCP server/client integration.

Run all tests after building:

```bash
ctest --test-dir build --output-on-failure
```

Test coverage:

| Test suite | Coverage |
|---|---|
| ProtocolTests | Message serialization and validation |
| FrameTests | TCP message framing |
| RoomTests | Room management |
| GameTests | Bingo game logic |
| TcpConnectionTests | TCP connection behavior |
| ServerIntegrationTests | Real client-server integration |
| HandshakeValidationTests | Initial handshake validation |
| RequestValidationTests | Client request validation |
| RandomizedGameTests | 1,000 randomized games |
| AutomatedMultiplayerTests | Two real TCP clients through gameplay and rematch |

The server integration test verifies:

- Two client connections and handshakes.
- Room creation and joining.
- Player readiness and game start.
- Move acceptance and game-state broadcasting.
- Opponent disconnect notification.
- Server shutdown.

All ten suites are registered with CTest. Run the same configure, build, and CTest commands in the Windows toolchain to verify a local Windows build.

## Development Status

Implemented and verified:

- Core two-player multiplayer gameplay.
- Linux and Windows builds.
- TCP client-server communication.
- Room creation and joining.
- Ready system and turn handling.
- Rematch support.
- Player disconnection and server-side cleanup.
- Automated unit and integration tests.
- Linux-to-Windows LAN connection.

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
