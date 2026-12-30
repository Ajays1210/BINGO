# Server Configuration and Logging

## Server configuration

Runtime defaults are defined in
`server/include/bingo/server/ServerConfig.h` and collected in
`bingo::server::ServerConfig`.

| Setting | Default | Purpose |
|---|---:|---|
| `tcpPort` | 4000 | TCP port used by the game server |
| `discoveryPort` | 4001 | UDP port used for LAN discovery |
| `maxConnections` | 64 | Maximum accepted client connections |
| `handshakeTimeout` | 5 seconds | Time allowed for the initial CONNECT request |
| `turnTimeout` | 60 seconds | Time allowed for a player's turn |
| `idleTimeout` | 10 minutes | Maximum idle period for an authenticated client |
| `waitingTimeout` | 30 minutes | Maximum idle period for a player waiting in a room |
| `reconnectGracePeriod` | 60 seconds | Grace period during which a disconnected player can resume their in-memory room/game session |
| `maintenanceInterval` | 100 milliseconds | Frequency of timeout and turn maintenance checks |

The command line supports an optional TCP port and retains the original
invocation syntax:

```bash
./build/bin/bingo_server
./build/bin/bingo_server 5000
```

The server constructor validates the configuration before the event loop is
started. Connection limits must be positive, and all timeout/maintenance
intervals must be greater than zero. Port zero remains valid for tests that
request an operating-system-assigned TCP port.

Tests that need shorter timeout values can continue to call
`TcpServer::setTimeouts`; production code should prefer constructing the
server with an explicit `ServerConfig`.

## Logging

Use `bingo::logging::Logger` from
`common/include/bingo/logging/Logger.h` instead of writing directly to
`std::cout` or `std::cerr` in concurrent application code.

Available levels:

- `Logger::info(...)` for normal lifecycle and gameplay events.
- `Logger::warning(...)` for recoverable or unexpected conditions.
- `Logger::error(...)` for failures that need attention.

Each entry is emitted as one synchronized line with a Unix-millisecond
timestamp and severity label, for example:

```text
[unix_ms=1798500000000] [INFO] BINGO server listening on TCP port 4000
```

The logger serializes output across threads. Keep log messages free of
passwords, authentication tokens, or other sensitive data. Do not hold
registry or room locks while performing potentially slow I/O; construct the
message from already available values and let the logger handle output
synchronization.

## Regression tests

- `ServerConfigTests` verifies defaults and rejects invalid connection and
  timeout values, including the reconnect grace period.
- `LoggerTests` verifies timestamps, severity labels, and atomic output from
  concurrent logging threads.

## Reconnecting to a previous session

The reconnect handshake and its new notification messages use protocol version 2. Both clients and the server must be updated together; version 1 peers are rejected rather than being allowed to misinterpret the new message types.

The server issues an opaque resume token during the CONNECTED handshake. The client stores the token in its per-user configuration directory and reuses it when launched again with the same player name, server address, and port. On a successful resume, the server rotates the token, restores the original player ID and room/game state, and restarts the turn clock. The game is paused while a room member is disconnected; moves and turn-timeout skips are withheld until the player returns. A disconnected player's rematch vote is discarded, so no new game starts while they are away; if the opponent asks for a rematch meanwhile, the returning player is told. If the room closed while the player was away, the server says why after reconnecting instead of reporting a restored session. If the token expires, the old room is cleaned up and the client can connect as a fresh player.

On Linux the token file is stored in `~/.config/bingo/`; on Windows it is stored in `%APPDATA%\BINGO\`. There is one file, named `session-<number>.txt`, for each combination of server address, port and player name. The client restricts file permissions to the current user where the platform supports it. Treat this file as a credential: anyone who obtains the token may attempt to resume that player session. Tokens are never written to server logs. The current TCP transport is not encrypted, so use this bearer-token feature only on trusted networks until transport encryption is added.
