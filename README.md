# BINGO — Cross-Platform Multiplayer Game

A two-player multiplayer BINGO game built with **C++20**, **Boost.Asio**, and **TCP networking**. BINGO uses a client-server architecture to let two players play together over a local network.

The project is designed as a cross-platform C++ application, supporting both Linux and Windows from a shared codebase.

## Features

- Two-player multiplayer gameplay.
- Cross-platform Linux and Windows support.
- TCP client-server communication using Boost.Asio.
- JSON-based application protocol.
- Message framing over TCP.
- Room creation and joining.
- Player readiness system.
- Server-authoritative game state and move validation.
- Randomized 5×5 Bingo boards containing numbers 1–25.
- Turn-based gameplay.
- Horizontal, vertical, and diagonal line detection.
- Five completed lines required to win.
- Rematch support.
- Player disconnect detection and room cleanup.
- Protocol, integration, multiplayer, and concurrency-focused tests.
- GitHub Actions CI for Linux, Windows, and sanitizer testing.

## Changes Since v2.0.1

- Player names replace player IDs during a game, with separate win and lose messages.
- **Leave room** returns both players to the room menu without disconnecting.
- Marked numbers are shown in colour.
- Custom port: `bingo_server [PORT]` and `bingo_client [SERVER_IP] [PORT]`. The default is 4000.
- The server accepts up to 64 connections and messages up to 16 KB.
- On Linux, a send to a player who stops reading times out after 5 seconds.
- Each room has its own lock, so a slow player delays only their own room.
- A turn lasts 60 seconds, then passes to the other player.
- A client that sends nothing for 10 minutes is disconnected.
- Press Enter at the address prompt to find a server on your network (UDP port 4001, which the server's firewall must allow).
- CI runs clang-tidy. Pushing a `v*` tag builds and publishes a release.

## v2.0.1 Improvements

This maintenance update strengthens protocol parsing, Linux socket polling, player-name validation, and rematch input handling.

- **JSON parsing:** Rejects excessively nested JSON messages, with a maximum nesting depth of 32.
- **Linux networking:** Uses `poll()` instead of `select()` for socket polling, avoiding the `FD_SETSIZE` limitation.
- **Player name validation:** Rejects non-printable ASCII characters in player names to prevent terminal control-character injection.
- **Rematch input:** Invalid menu choices are handled by prompting the player again instead of disconnecting.
- **Additional validation tests:** Covers deeply nested JSON, brackets inside JSON strings, and invalid player names.

## Technologies

| Technology | Purpose |
|---|---|
| C++20 | Core application |
| CMake | Cross-platform build system |
| Boost.Asio | TCP networking |
| nlohmann/json | JSON serialization |
| Threads | Concurrent client handling |
| CTest | Automated test execution |
| Git and GitHub | Version control and collaboration |
| GitHub Actions | Automated CI |

## Project Structure

```text
BINGO/
├── .github/
│   └── workflows/
│       └── ci.yml
├── apps/
│   ├── client/             # Client application and workflows
│   └── server/             # Server entry point
├── common/
│   ├── include/bingo/
│   │   ├── network/        # TCP connection interfaces
│   │   └── protocol/       # Message and frame interfaces
│   └── src/
│       ├── network/        # TCP connection implementation
│       └── protocol/       # JSON messages and framing
├── server/
│   ├── include/bingo/server/
│   └── src/                # Server, room, and game logic
├── platform/
│   ├── include/            # Platform-specific interfaces
│   └── src/
│       ├── linux/          # Linux terminal input
│       └── windows/        # Windows terminal input
├── tests/
│   ├── multiplayer/        # Automated multiplayer tests
│   └── *.cpp               # Unit and integration tests
├── CMakeLists.txt
├── LICENSE
└── README.md
```

## Requirements

- C++20-compatible compiler.
- CMake 3.20 or newer.
- Boost development libraries with Boost.Asio.
- nlohmann/json 3.2.0 or newer.
- Platform thread support.

### Linux

On Ubuntu or Debian-based distributions:

```bash
sudo apt update
sudo apt install build-essential cmake libboost-dev nlohmann-json3-dev
```

### Windows

The project can be built with MinGW using the MSYS2 UCRT64 environment.

Install the required packages from the MSYS2 UCRT64 terminal:

```bash
pacman -S --needed \
    mingw-w64-ucrt-x86_64-gcc \
    mingw-w64-ucrt-x86_64-cmake \
    mingw-w64-ucrt-x86_64-ninja \
    mingw-w64-ucrt-x86_64-boost \
    mingw-w64-ucrt-x86_64-nlohmann-json
```

Configure your IDE, such as CLion, to use the MSYS2 UCRT64 toolchain.

## Clone the Repository

```bash
git clone -b v.2 https://github.com/Ajays1210/BINGO.git
cd BINGO
```

## Build Instructions

Configure the project:

```bash
cmake -S . -B build
```

Build all targets:

```bash
cmake --build build --parallel
```

CMake places the executables in the `bin` directory inside the selected build directory.

The main executables are:

- `bingo_server`
- `bingo_client`

## Running the Game

BINGO uses a client-server architecture. One machine runs the server, and both players connect to it using their clients.

### 1. Start the server

**Linux:**

```bash
./build/bin/bingo_server
```

**Windows PowerShell:**

```powershell
.\build\bin\bingo_server.exe
```

The server listens on TCP port **4000**.

### 2. Start the clients

**Linux:**

```bash
./build/bin/bingo_client
```

**Windows PowerShell:**

```powershell
.\build\bin\bingo_client.exe
```

Each client asks for a player name and the server IP address.

- For a game on the same machine, press Enter to use localhost.
- For LAN multiplayer, enter the local IP address of the machine running the server.

Example server address:

```text
192.168.1.100
```

Both players must connect to the same server.

**Network requirements:**

- Both machines must be on a network that permits communication between them.
- The server machine's firewall must allow incoming TCP connections on port 4000.
- The server must remain running while players are connected.

## Game Rules

- A room supports a maximum of two players.
- Each player receives a randomized 5×5 board.
- Each board contains the numbers 1–25.
- Players take turns selecting numbers.
- The server validates moves and maintains the official game state.
- Completed horizontal rows, vertical columns, and both diagonals count as Bingo lines.
- A player wins after completing five lines, spelling B-I-N-G-O.
- Players can request a rematch after a game ends.

## Architecture

BINGO separates the client, server, common networking and protocol code, platform-specific input handling, and automated tests.

### Client

The client is divided into focused workflows for:

- Server connection and handshake.
- Room creation and joining.
- Ready-state handling.
- Gameplay and move requests.
- Rematch handling.
- Asynchronous message receiving.
- Terminal input and rendering.
- Shutdown and cleanup.

### Server

The server manages:

- Client connections and sessions.
- Player registration.
- Room creation and membership.
- Player readiness.
- Game creation and state.
- Move validation.
- Rematches.
- Disconnect handling and room cleanup.

### Common Networking and Protocol

The common components provide TCP connection handling, JSON message serialization and validation, and TCP message framing.

### Server-Authoritative Gameplay

Clients send requests to the server. The server validates requests and maintains the official game state, preventing clients from independently deciding game outcomes.

## Testing

The project contains **20 automated CTest suites**.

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
| AutomatedPartialFrameDisconnectTests | Partial-frame disconnect handling |
| ClientNotificationTests | Client notification and workflow reliability |

The suites include unit tests, TCP integration tests, automated multiplayer scenarios, protocol edge cases, concurrency scenarios, and disconnect handling.

## Continuous Integration

GitHub Actions automatically builds and tests the project.

Workflow file:

```text
.github/workflows/ci.yml
```

The workflow runs on:

- Pushes to the `v.2` branch.
- Pull requests targeting the `v.2` branch.
- Manual workflow dispatch.

It contains four jobs:

| Job | Purpose |
|---|---|
| Linux Build and Tests | Standard Linux build and all 20 tests |
| Linux Address and Undefined Behavior Sanitizers | ASan and UBSan testing |
| Linux ThreadSanitizer | Thread and concurrency error detection |
| Windows Build and Tests | Standard Windows build and all 20 tests |

View the workflow results: [GitHub Actions — BINGO CI](https://github.com/Ajays1210/BINGO/actions).

## Development Status

Implemented:

- Two-player multiplayer gameplay.
- Linux and Windows support.
- TCP client-server communication.
- JSON protocol and TCP framing.
- Room creation and joining.
- Player readiness and turn handling.
- Server-authoritative game logic.
- Rematch support.
- Disconnect detection and cleanup.
- Protocol and invalid-request validation.
- Automated unit and integration tests.
- Concurrency-focused test coverage.
- Cross-platform GitHub Actions CI.
- Address, undefined-behavior, and thread sanitizer CI jobs.

### Future Development

The following are planned for future versions:

- Graphical user interface.
- Mouse-based interaction.
- Improved visual presentation.
- Internet multiplayer hosting.
- Easier distribution and deployment.

The current version is a terminal-based LAN multiplayer game. A graphical interface and internet multiplayer are not part of the current release.

## Project Purpose

BINGO is a practical C++ learning and engineering project focused on:

- Modern C++ programming.
- TCP socket programming.
- Client-server architecture.
- Asynchronous networking.
- Multithreading and synchronization.
- Cross-platform development.
- CMake and dependency management.
- Unit and integration testing.
- Debugging and software design.

## License

This project is licensed under the MIT License. See [LICENSE](LICENSE) for details.