# Concurrency and Locking Notes

This document records the synchronization contract used by the BINGO server
and terminal client.

## Server event loop

The server uses one Boost.Asio `io_context` event loop for asynchronous
accept, client reads and writes, handshake deadlines, turn deadlines, idle
timeouts, LAN discovery, and process signals.

There is no thread-per-client model and no separate timer thread. Each
connection has a `ClientContext` that owns its handshake timer and
authentication state. A client read is started again only after its previous
read callback has completed. `TcpConnection` serializes socket operations on
its own Asio strand and queues writes in submission order.

Keep callbacks short. Do not add blocking socket operations, sleeps, or waits
for futures to server event-loop handlers.

## Server room state

`Lobby` is deliberately not internally thread-safe. The server owns its
synchronization.

Each `RoomState` has two synchronization layers:

- `RoomState::mutex` serializes operations and the order in which room
  lifecycle notifications are prepared.
- `TcpServer::roomMembershipMutex` protects the `Lobby` maps and mutable
  room members, including player membership, readiness, game state, rematch
  votes, and the turn deadline.

**Lock order:** acquire the room mutex first, then acquire
`roomMembershipMutex`. Never wait for a room mutex while holding
`roomMembershipMutex`.

Use `lockRoomOf(playerId)` when an operation starts from a current room
member. Use `lockRoomById(roomId)` when an operation targets a room that
the requesting player has not joined yet. Both helpers:

1. Read a shared room-state pointer while holding the membership mutex.
2. Release the membership mutex before waiting for the room mutex.
3. Acquire the room mutex.
4. Reacquire the membership mutex and verify the room still refers to the same
   state object.
5. Return the locked room only after successful revalidation.

Hold the room mutex while applying a room event and preparing its associated
notifications. Do not retain references into `Lobby` after releasing the
appropriate lock.

## Lobby and protocol boundary

`Lobby` contains room membership and game/lobby rules only; it does not
include protocol message types or perform serialization. The
`LobbyProtocolAdapter` translates protocol requests into Lobby operations
and prepares outgoing protocol messages. Server request handlers invoke the
adapter while holding the documented room and membership locks, then schedule
network sends after the Lobby operation has returned. Keep socket operations
and asynchronous delivery out of Lobby and the adapter.

## Player sessions and connections

`players`, `clientSessions`, and `playerContexts` are protected together by
`playersMutex`. Copy the required shared pointer while holding that mutex,
then release it before scheduling a connection operation.

All server sends use `TcpConnection::asyncSendMessage`. The connection's
strand queues writes in order; server code must not add a second synchronous
write path or hold registry locks while waiting for network I/O.

`activeConnectionsMutex` protects only the accepted-connection registry.
Take a snapshot under the mutex and schedule asynchronous closes after
releasing it. This avoids holding the registry lock while connection cleanup
callbacks run.

## Logging and shutdown

The shared `bingo::logging::Logger` serializes complete log entries across
threads and adds timestamps and severity labels. Build log messages from
values already available to the caller; do not hold room, membership, player,
or connection-registry locks while writing logs.

The shutdown path marks the server as stopping, posts acceptor and maintenance
timer cancellation to the event loop, snapshots accepted connections, and
requests asynchronous close. Connection callbacks perform session and room
cleanup. No client threads are joined.

## Client message and terminal state

`ClientMessageQueue::mutex` protects queued messages, terminal
notifications, and client workflow flags. Change those fields while holding
the mutex and notify `condition` after publishing state changes.

`TerminalInput::outputMutex()` serializes terminal writes from the input
reader and asynchronous receiver. Notifications should remain queued until an
input/workflow reader can display them without interleaving characters with a
prompt. If terminal rendering is changed, preserve prompt redraw and input-state
revalidation when a notification arrives.

## Regression coverage

The CI suite should continue to cover:

- Concurrent attempts to claim the final room slot.
- Room join racing with room closure/disconnect.
- Concurrent moves and move/disconnect ordering.
- Rematch voting, duplicate requests, and starting-player rotation.
- Disconnect during a pending rematch.
- Server shutdown with registered and incomplete-handshake clients.
- Client notification delivery and waiter release.
- Asynchronous connection close while reads or writes are outstanding.
