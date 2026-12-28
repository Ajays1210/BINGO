#include "bingo/server/Lobby.h"

#include <iostream>
#include <string>

using bingo::server::Lobby;
using bingo::server::RoomPlayer;

namespace {

int failures = 0;

void expect(bool condition, const std::string& name) {
    std::cout << (condition ? "[PASS] " : "[FAIL] ") << name << '\n';
    failures += condition ? 0 : 1;
}

void finishCurrentGame(Lobby& lobby, std::uint64_t roomId) {
    for (int number = 1; number <= 25; ++number) {
        const auto state = lobby.find(roomId);
        if (!state || !state->game || state->game->isGameOver()) {
            break;
        }

        lobby.makeMove(state->game->getCurrentPlayerId(), number);
    }
}

} // namespace

int main() {
    Lobby lobby;
    const RoomPlayer alice{1, "Alice"};
    const RoomPlayer bob{2, "Bob"};
    const RoomPlayer carol{3, "Carol"};

    expect(!lobby.createRoom({0, "Nobody"}), "Reject player ID zero");
    expect(!lobby.createRoom({4, ""}), "Reject empty name");

    const auto roomId = lobby.createRoom(alice);
    expect(roomId == 1001U, "First room is 1001");
    expect(!lobby.createRoom(alice), "Cannot create a second room");
    expect(!lobby.joinRoom(1001, alice), "Cannot join own room");
    expect(!lobby.joinRoom(9999, bob), "Reject unknown room");
    expect(!lobby.setReady(1), "Cannot ready before the room is full");
    expect(lobby.waitingPlayers().count(1) == 1, "Creator is waiting");

    expect(lobby.joinRoom(1001, bob), "Second player joins");
    expect(!lobby.joinRoom(1001, carol), "Reject third player");
    expect(lobby.roomIdOf(2) == 1001, "Joiner is in the room");

    expect(lobby.setReady(1), "First player ready");
    expect(!lobby.setReady(1), "Reject duplicate ready");
    expect(!lobby.find(1001)->game, "No game with one player ready");
    expect(lobby.setReady(2), "Second player ready");
    expect(lobby.find(1001)->game != nullptr, "Game starts when both ready");
    expect(lobby.waitingPlayers().empty(), "Nobody waiting during a game");

    expect(!lobby.makeMove(99, 1), "No move without a game");
    expect(lobby.requestRematch(1) == Lobby::RematchStatus::UNAVAILABLE,
           "No rematch during a game");

    const auto firstStarter = lobby.find(1001)->game->getCurrentPlayerId();
    finishCurrentGame(lobby, 1001);

    expect(lobby.find(1001)->game->isGameOver(),
           "Game reaches its terminal state");
    expect(lobby.requestRematch(1) == Lobby::RematchStatus::WAITING,
           "First rematch vote waits");
    expect(lobby.requestRematch(1) == Lobby::RematchStatus::ALREADY_WAITING,
           "Repeated rematch vote is idempotent");
    expect(lobby.requestRematch(2) == Lobby::RematchStatus::STARTED,
           "Second player's vote starts the rematch");

    const auto secondStarter = lobby.find(1001)->game->getCurrentPlayerId();
    expect(secondStarter != firstStarter,
           "Other player starts the first rematch");

    finishCurrentGame(lobby, 1001);
    expect(lobby.requestRematch(1) == Lobby::RematchStatus::WAITING,
           "Next game accepts a fresh first vote");
    expect(lobby.requestRematch(2) == Lobby::RematchStatus::STARTED,
           "Next rematch starts after both fresh votes");
    expect(lobby.find(1001)->game->getCurrentPlayerId() == firstStarter,
           "Starting player rotates on consecutive rematches");

    expect(lobby.closeRoomOf(1) == 2, "Closing returns the opponent");
    expect(lobby.roomIdOf(1) == 0 && lobby.roomIdOf(2) == 0,
           "Both players leave the room");
    expect(!lobby.find(1001) && lobby.rooms().empty(), "Room is deleted");
    expect(lobby.closeRoomOf(1) == 0, "Closing without a room does nothing");

    expect(lobby.createRoom(alice) == 1002U, "Room IDs are not reused");
    expect(lobby.closeRoomOf(1) == 0, "No opponent in a one-player room");

    std::cout << failures << " tests failed\n";
    return failures == 0 ? 0 : 1;
}
