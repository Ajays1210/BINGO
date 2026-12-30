# BINGO v2 — Cross-Platform Multiplayer Game

A two-player multiplayer BINGO game built with **C++20**, **Boost.Asio**, and **TCP networking**.

BINGO uses a client-server architecture to let two players play together over a local network. The project is designed as a cross-platform C++ application, supporting both Linux and Windows from a shared codebase.

**Current version:** 2.0.0
**Git branch:** `v2`
**Game interface:** Terminal-based
**Network support:** LAN multiplayer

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
- Player names displayed during gameplay.
- Separate win and lose messages.
- Leave-room functionality without disconnecting.
- Colored marking of selected numbers.
- Rematch support.
- Player disconnect detection and room cleanup.
- Reconnection to a room or game within 60 seconds of a dropped connection ([details](docs/configuration-and-logging.md#reconnecting-to-a-previous-session)).
- Configurable server port.
- Connection and message validation.
- Protocol, integration, multiplayer, and concurrency-focused tests.
- GitHub Actions CI for Linux and Windows.
- AddressSanitizer, UndefinedBehaviorSanitizer, ThreadSanitizer, and clang-tidy CI jobs.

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
| clang-tidy | Static analysis |

## Project Structure

```text
BINGO/
├── .github/
│   └── workflows/
│       ├── ci.yml
│       └── release.yml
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

Clone the `v2` branch:

```bash
git clone -b v2 https://github.com/Ajays1210/BINGO.git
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

The default server port is **4000**.

A custom port can be supplied:

```bash
./build/bin/bingo_server 5000
```

### 2. Start the clients

**Linux:**

```bash
./build/bin/bingo_client
```

**Windows PowerShell:**

```powershell
.\build\bin\bingo_client.exe
```

Each client asks for a player name. If the server IP address is not supplied as a command-line argument, the client prompts for it.

- For a game on the same machine, enter `127.0.0.1` to connect directly.
- Alternatively, press Enter to search the local network; if no server is found, the client falls back to localhost.
- For LAN multiplayer, enter the local IP address of the machine running the server.

A custom server port can also be supplied:

```bash
./build/bin/bingo_client 192.168.1.100 5000
```

Example server address:

```text
192.168.1.100
```

Both players must connect to the same server.

**Network requirements:**

- Both machines must be on a network that permits communication between them.
- The server machine's firewall must allow incoming TCP connections on the configured server port.
- The server must remain running while players are connected.

### LAN Server Discovery

At the client's server IP address prompt, pressing Enter searches for a server on the local network using UDP discovery.

The discovery service uses UDP port **4001**. The server machine's firewall must allow the required UDP traffic for discovery to work.

## Game Rules

- A room supports a maximum of two players.
- Each player receives a randomized 5×5 board.
- Each board contains the numbers 1–25.
- Players take turns selecting numbers.
- The server validates moves and maintains the official game state.
- Completed horizontal rows, vertical columns, and both diagonals count as Bingo lines.
- A player wins after completing five lines, spelling B-I-N-G-O.
- One called number can complete lines on both boards. If both players reach five lines on the same call, the game is a tie, whoever called it.
- Players can request a rematch after a game ends.
- Players can leave a room and return to the room menu without disconnecting.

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

The `Lobby` is a protocol-independent domain component: it owns room
membership and lobby/game rules without depending on protocol message types.
`LobbyProtocolAdapter` translates incoming protocol requests into Lobby
operations and converts the results into outgoing protocol messages. The
networking layer is responsible for delivering those messages.

### Common Networking and Protocol

The common components provide TCP connection handling, JSON message serialization and validation, and TCP message framing. The production `TcpConnection` reads each four-byte frame header and its declared body asynchronously; there is no second streaming decoder implementation. Frame parsing edge cases are tested through the production TCP connection, while `FrameTests` covers frame encoding.

### Server-Authoritative Gameplay

Clients send requests to the server. The server validates requests and maintains the official game state, preventing clients from independently deciding game outcomes.

### Server Configuration and Logging

Server defaults are centralized in `server/include/bingo/server/ServerConfig.h`.
The default TCP port is 4000, LAN discovery uses UDP port 4001, and the
connection limit is 64. Handshake, turn, idle-client, waiting-room, and
maintenance intervals are configured in one `ServerConfig` value and
validated before the server starts. The command line continues to accept an
optional TCP port:

```bash
./build/bin/bingo_server 5000
```

Server messages use the shared thread-safe logger in
`common/include/bingo/logging/Logger.h`. Entries include a Unix-millisecond
timestamp and an INFO, WARN, or ERROR severity label.

The defaults and invalid-configuration behavior are covered by
`ServerConfigTests`; concurrent log output is covered by `LoggerTests`.

## Concurrency and Locking

The server lock order, room lifecycle synchronization, session locking, shutdown rules, and client notification ownership are documented in [docs/concurrency.md](docs/concurrency.md).

## Testing

The project contains **30 automated CTest suites** on Linux and 27 on Windows, where the three terminal-driven suites are not built.

Run all tests after building:

```bash
ctest --test-dir build --output-on-failure
```

### Test Coverage

| Test Suite | Coverage |
|---|---|
| ProtocolTests | Message serialization and validation |
| PayloadTests | Typed protocol payload parsing and validation |
| FrameTests | TCP frame encoding validation |
| TcpConnectionTests | TCP connection behaviour and frame parsing, including partial and multiple frames and invalid lengths |
| LobbyTests | Room create, join, ready and leave rules |
| RoomExitTests | Leaving rooms and room lifecycle |
| GameTests | Bingo game logic |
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
| RoomNotificationTests | Room join and readiness notifications |
| ServerReliabilityTests | Connection capacity, idle cleanup, and timeout configuration |
| ServerConfigTests | Server configuration defaults and validation |
| LoggerTests | Timestamped, leveled, thread-safe logging |
| ReconnectFixTests | Resumed sessions, closed rooms and rematches around reconnection |
| TerminalInputTests | Linux terminal line editing (Linux only) |
| ClientStartupTests | Client start-up prompts and bad input (Linux only) |
| RematchWorkflowTests | Refused rematch in the client menu (Linux only) |

The suites include unit tests, TCP integration tests, automated multiplayer scenarios, protocol edge cases, concurrency scenarios, and disconnect handling.

## Continuous Integration

GitHub Actions automatically builds and tests the project.

Workflow file:

```text
.github/workflows/ci.yml
```

The workflow runs on:

- Pushes to `v2`, `review/fix-all-priorities`, and the active Phase 3 branch.
- Pull requests targeting `v2` or `review/fix-all-priorities`.
- Manual workflow dispatch.

It contains five jobs:

| Job | Purpose |
|---|---|
| Linux Build and Tests | Standard Linux build and all tests |
| Static Analysis (clang-tidy) | C++ static analysis |
| Linux Address and Undefined Behavior Sanitizers | ASan and UBSan testing |
| Linux ThreadSanitizer | Thread and concurrency error detection |
| Windows Build and Tests | Standard Windows build and all tests |

View workflow results: [GitHub Actions — BINGO CI](https://github.com/Ajays1210/BINGO/actions).

Pushing a version tag matching `v*` triggers the release workflow.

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
- Leave-room functionality.
- Disconnect detection and cleanup.
- Protocol and invalid-request validation.
- Automated unit and integration tests.
- Concurrency-focused test coverage.
- Cross-platform GitHub Actions CI.
- Address, undefined-behavior, and thread sanitizer CI jobs.
- Static analysis using clang-tidy.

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
