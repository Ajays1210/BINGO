
#include "bingo/server/Room.h"
#include "bingo/server/RoomManager.h"

#include <cstdint>
#include <iostream>
#include <string>

int passedTests = 0;
int failedTests = 0;

void expect(bool condition, const std::string& testName) {
    if (condition) {
        std::cout << "[PASS] " << testName << '\n';
        ++passedTests;
    }
    else {
        std::cout << "[FAIL] " << testName << '\n';
        ++failedTests;
    }
}

int main() {
    std::cout << "\nBINGO Room Management Tests\n";
    std::cout << "---------------------------\n";

    bingo::server::RoomManager manager;

    const bingo::server::RoomPlayer player1{1, "Player 1"};
    const bingo::server::RoomPlayer player2{2, "Player 2"};
    const bingo::server::RoomPlayer player3{3, "Player 3"};

    // Test 1: Create a room.
    std::uint64_t roomId = 0;

    const bool created = manager.createRoom(player1, roomId);

    expect(created, "Create room");
    expect(roomId == 1001, "First room receives ID 1001");
    expect(manager.getRoomCount() == 1, "Room count after creation");

    // Test 2: Check initial room state.
    auto room = manager.getRoom(1001);

    expect(room.has_value() && room->getPlayerCount() == 1,
           "New room contains one player");
    expect(room.has_value() && !room->isFull(),
           "New room is not full");
    expect(room.has_value() && !room->isEmpty(),
           "New room is not empty");

    // Test 3: Join an existing room.
    expect(manager.joinRoom(1001, player2),
           "Second player joins room");

    room = manager.getRoom(1001);

    expect(room.has_value() && room->getPlayerCount() == 2,
           "Room contains two players");
    expect(room.has_value() && room->isFull(),
           "Room becomes full");

    // Test 4: Check initial readiness.
    expect(!manager.isPlayerReady(1001, 1),
           "First player initially not ready");
    expect(!manager.isPlayerReady(1001, 2),
           "Second player initially not ready");
    expect(!manager.areAllPlayersReady(1001),
           "Room is not ready to start initially");

    // Test 5: First player becomes ready.
    expect(manager.setPlayerReady(1001, 1),
           "First player marks ready");
    expect(manager.isPlayerReady(1001, 1),
           "First player's ready status is stored");
    expect(!manager.areAllPlayersReady(1001),
           "Room waits for second player");

    // Test 6: Reject duplicate ready request.
    expect(!manager.setPlayerReady(1001, 1),
           "Reject duplicate ready request");

    // Test 7: Second player becomes ready.
    expect(manager.setPlayerReady(1001, 2),
           "Second player marks ready");
    expect(manager.isPlayerReady(1001, 2),
           "Second player's ready status is stored");
    expect(manager.areAllPlayersReady(1001),
           "Room becomes ready when both players are ready");

    // Test 8: Reject a third player.
    expect(!manager.joinRoom(1001, player3),
           "Reject third player in full room");

    // Test 9: Reject duplicate player.
    expect(!manager.joinRoom(1001, player2),
           "Reject duplicate player");

    // Test 10: Reject an unknown room.
    expect(!manager.joinRoom(9999, player3),
           "Reject join request for unknown room");

    // Test 11: Reject an invalid player ID.
    const bingo::server::RoomPlayer invalidPlayer{0, "Invalid"};

    std::uint64_t invalidRoomId = 0;

    expect(!manager.createRoom(invalidPlayer, invalidRoomId),
           "Reject player with ID zero");
    expect(manager.getRoomCount() == 1,
           "Invalid player does not create a room");

    // Test 12: Reject a player with an empty name when creating a room.
    const bingo::server::RoomPlayer emptyNamePlayer{4, ""};

    expect(!manager.createRoom(emptyNamePlayer, invalidRoomId),
           "Reject player with empty name when creating room");
    expect(manager.getRoomCount() == 1,
           "Empty-name player does not create a room");

    // Test 13: Reject a player with an empty name when joining a room.
    expect(!manager.joinRoom(1001, emptyNamePlayer),
           "Reject player with empty name when joining room");

    room = manager.getRoom(1001);

    expect(room.has_value() && room->getPlayerCount() == 2,
           "Invalid join does not change room membership");

    // Test 14: Reject readiness request from an unknown player.
    expect(!manager.setPlayerReady(1001, 999),
           "Reject ready request from unknown player");
    expect(manager.areAllPlayersReady(1001),
           "Unknown ready request does not change readiness");

    // Test 15: Reject removal of an unknown player.
    expect(!manager.removePlayerFromRoom(1001, 999),
           "Reject removal of unknown player");

    room = manager.getRoom(1001);

    expect(room.has_value() && room->getPlayerCount() == 2,
           "Failed removal does not change room membership");
    expect(room.has_value() && room->areAllPlayersReady(),
           "Failed removal does not reset readiness");

    // Test 16: Remove a player.
    expect(manager.removePlayerFromRoom(1001, 1),
           "Remove first player");

    room = manager.getRoom(1001);

    expect(room.has_value() && room->getPlayerCount() == 1,
           "One player remains in room");
    expect(room.has_value() && !room->isFull(),
           "Room is no longer full");
    expect(room.has_value() && !room->areAllPlayersReady(),
           "Room cannot start after a player leaves");
    expect(room.has_value() && !room->isPlayerReady(2),
           "Remaining player's ready status is reset");

    // Test 17: A new opponent must not inherit the previous pairing's readiness.
    expect(manager.joinRoom(1001, player3),
           "New player joins after previous opponent leaves");
    expect(!manager.isPlayerReady(1001, 2),
           "Remaining player is not ready for the new pairing");
    expect(!manager.isPlayerReady(1001, 3),
           "New player initially not ready");
    expect(manager.setPlayerReady(1001, 3),
           "New player marks ready");
    expect(!manager.areAllPlayersReady(1001),
           "Game does not start until remaining player readies again");
    expect(manager.setPlayerReady(1001, 2),
           "Remaining player confirms readiness for new pairing");
    expect(manager.areAllPlayersReady(1001),
           "New pairing starts only after both players are ready");

    // Test 18: Remove both players and verify automatic room deletion.
    expect(manager.removePlayerFromRoom(1001, 2),
           "Remove remaining original player");
    expect(manager.removePlayerFromRoom(1001, 3),
           "Remove last player");
    expect(!manager.getRoom(1001).has_value(),
           "Empty room is automatically deleted");
    expect(manager.getRoomCount() == 0,
           "Room count becomes zero");

    // Test 19: Delete a room manually.
    std::uint64_t secondRoomId = 0;

    const bool secondRoomCreated =
        manager.createRoom(player1, secondRoomId);

    expect(secondRoomCreated && secondRoomId == 1002,
           "Next room receives ID 1002");
    expect(manager.deleteRoom(1002),
           "Delete existing room");
    expect(!manager.deleteRoom(1002),
           "Reject deletion of nonexistent room");

    std::cout << "---------------------------\n";
    std::cout << passedTests << " tests passed\n";
    std::cout << failedTests << " tests failed\n";

    return failedTests == 0 ? 0 : 1;
}
