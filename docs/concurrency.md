# Concurrency and Locking Notes

This document records the synchronization contract used by the BINGO server and
terminal client. Keep these rules in mind when adding handlers or changing room
lifecycle behavior.

## Server room state

`Lobby` is deliberately not internally thread-safe. The server owns its
synchronization.

Each `RoomState` has two synchronization layers:

- `RoomState::mutex` serializes operations and the order in which room
  lifecycle notifications are published.
- `TcpServer::roomMembershipMutex` protects the `Lobby` maps and
  mutable room members, including player membership, readiness, game state,
  rematch votes, and the turn deadline.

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

Hold the room mutex while applying a room event and preparing/publishing its
associated notifications. Do not retain references into `Lobby` after
releasing the appropriate lock.

## Player sessions and connections

`players` and `clientSessions` are protected together by
`playersMutex`. Copy the required `shared_ptr<ClientSession>` while
holding that mutex, then release it before acquiring a session's `sendMutex`.

`ClientSession::sendMutex` serializes writes and registered-session close
operations. Do not acquire `playersMutex` while holding a session send
mutex.

`activeConnectionsMutex` protects only the accepted-connection registry.
Take a snapshot under the mutex and call socket shutdown/close operations after
releasing it. This avoids holding the registry lock while connection cleanup
runs.

## Output and shutdown

`outputMutex` protects server console output. Do not nest it with registry
mutexes such as `roomMembershipMutex`, `playersMutex`, or
`activeConnectionsMutex`. A per-room mutex may remain held while logging a
room event to preserve event ordering, but never acquire a registry mutex while
holding `outputMutex`.

The shutdown path first marks the server as stopping, closes the acceptor,
snapshots registered and accepted connections, interrupts sockets, and then
joins worker threads after releasing the thread-container mutex.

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
