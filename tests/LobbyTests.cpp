#include "bingo/server/Lobby.h"
#include "bingo/server/LobbyProtocolAdapter.h"

#include <iostream>
#include <string>

using bingo::server::Lobby;
using bingo::server::LobbyProtocolAdapter;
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

    bingo::protocol::Message invalidMove;
    invalidMove.type = bingo::protocol::MessageType::MAKE_MOVE;
    invalidMove.requestId = 70;
    invalidMove.payload = {{"number", 1}};
    const auto noRoomMove = LobbyProtocolAdapter::handle(lobby, 99, "Nobody", invalidMove, 60);
    expect(noRoomMove.outgoingMessages.size() == 1 &&
               noRoomMove.outgoingMessages.front().message.type ==
                   bingo::protocol::MessageType::ERROR_MESSAGE,
           "Lobby::handle rejects moves from players without a room");

    bingo::protocol::Message moveRequest;
    moveRequest.type = bingo::protocol::MessageType::MAKE_MOVE;
    moveRequest.requestId = 71;
    moveRequest.payload = {{"number", 1}};
    const auto moveResult = LobbyProtocolAdapter::handle(lobby, 
        lobby.find(1001)->game->getCurrentPlayerId(),
        "Alice",
        moveRequest,
        60
    );
    expect(moveResult.outgoingMessages.size() == 3 &&
               moveResult.outgoingMessages.front().message.type ==
                   bingo::protocol::MessageType::MOVE_RESULT &&
               moveResult.updateTurnClock &&
               moveResult.turnClockRunning,
           "Lobby::handle returns ordered move and game-state messages");


    finishCurrentGame(lobby, 1001);

    expect(lobby.find(1001)->game->isGameOver(),
           "Game reaches its terminal state");
    bingo::protocol::Message rematchRequest;
    rematchRequest.type = bingo::protocol::MessageType::REMATCH;
    rematchRequest.requestId = 80;

    const auto firstVote = LobbyProtocolAdapter::handle(lobby, 1, "Alice", rematchRequest, 60);
    expect(firstVote.outgoingMessages.size() == 2 &&
               firstVote.outgoingMessages.front().recipientId == 1 &&
               firstVote.outgoingMessages.back().recipientId == 2 &&
               firstVote.outgoingMessages.back().message.type ==
                   bingo::protocol::MessageType::REMATCH,
           "Lobby::handle notifies only the opponent about a new rematch vote");

    rematchRequest.requestId = 81;
    const auto duplicateVote = LobbyProtocolAdapter::handle(lobby, 1, "Alice", rematchRequest, 60);
    expect(duplicateVote.outgoingMessages.size() == 1,
           "Repeated Lobby::handle rematch vote does not notify the opponent");

    rematchRequest.requestId = 82;
    const auto secondVote = LobbyProtocolAdapter::handle(lobby, 2, "Bob", rematchRequest, 60);
    expect(secondVote.gameRestarted &&
               secondVote.updateTurnClock &&
               secondVote.turnClockRunning &&
               secondVote.outgoingMessages.size() == 3,
           "Second Lobby::handle rematch vote returns both game-start messages");

    const auto secondStarter = lobby.find(1001)->game->getCurrentPlayerId();
    expect(secondStarter != firstStarter,
           "Other player starts the first rematch");

    finishCurrentGame(lobby, 1001);
    rematchRequest.requestId = 83;
    const auto nextFirstVote = LobbyProtocolAdapter::handle(lobby, 1, "Alice", rematchRequest, 60);
    expect(nextFirstVote.outgoingMessages.size() == 2,
           "Next game accepts a fresh first vote");
    rematchRequest.requestId = 84;
    const auto nextSecondVote = LobbyProtocolAdapter::handle(lobby, 2, "Bob", rematchRequest, 60);
    expect(nextSecondVote.gameRestarted &&
               nextSecondVote.outgoingMessages.size() == 3,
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

    Lobby requestLobby;
    bingo::protocol::Message createRequest;
    createRequest.type = bingo::protocol::MessageType::CREATE_ROOM;
    createRequest.requestId = 100;
    const auto created = LobbyProtocolAdapter::handle(requestLobby, 10, "Dave", createRequest, 60);
    expect(created.outgoingMessages.size() == 1 &&
               created.outgoingMessages.front().message.type ==
                   bingo::protocol::MessageType::ROOM_CREATED,
           "Lobby::handle creates a room and returns its response");

    bingo::protocol::Message joinRequest;
    joinRequest.type = bingo::protocol::MessageType::JOIN_ROOM;
    joinRequest.requestId = 101;
    joinRequest.payload = {{"room_id", 1001}};
    const auto joined = LobbyProtocolAdapter::handle(requestLobby, 11, "Eve", joinRequest, 60);
    expect(joined.outgoingMessages.size() == 3 &&
               joined.outgoingMessages[0].message.type ==
                   bingo::protocol::MessageType::ROOM_JOINED &&
               joined.outgoingMessages[1].recipientId == 10 &&
               !joined.outgoingMessages[1].message.payload.at("is_self")
                    .get<bool>() &&
               joined.outgoingMessages[2].recipientId == 11 &&
               joined.outgoingMessages[2].message.payload.at("is_self")
                    .get<bool>(),
           "Lobby::handle returns join response and both membership notices");

    bingo::protocol::Message readyRequest;
    readyRequest.type = bingo::protocol::MessageType::PLAYER_READY;
    readyRequest.requestId = 102;
    const auto firstReady =
        LobbyProtocolAdapter::handle(requestLobby, 10, "Dave", readyRequest, 60);
    expect(firstReady.outgoingMessages.size() == 2 &&
               !firstReady.updateTurnClock,
           "Lobby::handle broadcasts first ready event without starting game");

    readyRequest.requestId = 103;
    const auto secondReady =
        LobbyProtocolAdapter::handle(requestLobby, 11, "Eve", readyRequest, 60);
    expect(secondReady.outgoingMessages.size() == 4 &&
               secondReady.updateTurnClock &&
               secondReady.turnClockRunning &&
               secondReady.outgoingMessages[2].message.type ==
                   bingo::protocol::MessageType::GAME_START &&
               secondReady.outgoingMessages[3].message.type ==
                   bingo::protocol::MessageType::GAME_START,
           "Lobby::handle starts the game and returns both game-start messages");

    bingo::protocol::Message leaveRequest;
    leaveRequest.type = bingo::protocol::MessageType::LEAVE_ROOM;
    leaveRequest.requestId = 104;
    const auto left = LobbyProtocolAdapter::handle(requestLobby, 10, "Dave", leaveRequest, 60);
    expect(left.outgoingMessages.size() == 2 &&
               left.outgoingMessages[0].recipientId == 11 &&
               left.outgoingMessages[0].message.type ==
                   bingo::protocol::MessageType::PLAYER_DISCONNECTED &&
               left.outgoingMessages[1].recipientId == 10 &&
               left.outgoingMessages[1].message.type ==
                   bingo::protocol::MessageType::ROOM_LEFT &&
               left.resetIdlePlayerId == 11 &&
               requestLobby.roomIdOf(10) == 0 &&
               requestLobby.roomIdOf(11) == 0,
           "Lobby::handle closes a room and returns opponent and requester messages");

    std::cout << failures << " tests failed\n";
    return failures == 0 ? 0 : 1;
}
