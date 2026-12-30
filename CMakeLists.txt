cmake_minimum_required(VERSION 3.20)

project(BINGO
        VERSION 2.0.0
        DESCRIPTION "Cross-platform LAN multiplayer BINGO"
        LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY
        "${CMAKE_BINARY_DIR}/bin"
)

find_package(nlohmann_json 3.2.0 REQUIRED)
find_package(Boost REQUIRED)
find_package(Threads REQUIRED)

function(set_project_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE
                /W4
                /permissive-
        )
    else()
        target_compile_options(${target} PRIVATE
                -Wall
                -Wextra
                -Wpedantic
                -Wconversion
                -Wshadow
        )
    endif()
endfunction()

# Shared protocol library
add_library(bingo_protocol STATIC
        common/src/protocol/Message.cpp
        common/src/protocol/Frame.cpp
)

target_include_directories(bingo_protocol PUBLIC
        common/include
)

target_link_libraries(bingo_protocol PUBLIC
        nlohmann_json::nlohmann_json
)

# Shared networking library used by both applications.
add_library(bingo_network STATIC
        common/src/network/TcpConnection.cpp
        common/src/network/Discovery.cpp
)

target_include_directories(bingo_network PUBLIC
        common/include
)

target_link_libraries(bingo_network PUBLIC
        bingo_protocol
        Boost::headers
        Threads::Threads
)

# Boost.Asio's TCP implementation requires Winsock on Windows.
if(WIN32)
    target_link_libraries(bingo_network PUBLIC
            ws2_32
            mswsock
    )
endif()

# Server implementation is maintained as a separate library.
add_subdirectory(server)

# Server application
add_executable(bingo_server
        apps/server/main.cpp
)

target_link_libraries(bingo_server PRIVATE
        bingo_server_core
)

# Client application
add_executable(bingo_client
        apps/client/main.cpp
        apps/client/ClientApplication.cpp
        apps/client/ClientConnection.cpp
        apps/client/ClientGameWorkflow.cpp
        apps/client/ClientInput.cpp
        apps/client/ClientRequests.cpp
        apps/client/ClientRoomWorkflow.cpp
        apps/client/ClientRematchWorkflow.cpp
        apps/client/ClientShutdown.cpp
        apps/client/ClientReceiver.cpp
        apps/client/TerminalRendering.cpp
)

target_include_directories(bingo_client PRIVATE
        platform/include
)

if(WIN32)
    target_sources(bingo_client PRIVATE
            platform/src/windows/TerminalInput.cpp
    )
else()
    target_sources(bingo_client PRIVATE
            platform/src/linux/TerminalInput.cpp
    )
endif()

target_link_libraries(bingo_client PRIVATE
        bingo_network
)

# Tests
enable_testing()

# Protocol tests
add_executable(bingo_protocol_tests
        tests/ProtocolTests.cpp
)

target_link_libraries(bingo_protocol_tests PRIVATE
        bingo_protocol
)

# Frame tests
add_executable(bingo_frame_tests
        tests/FrameTests.cpp
)

target_link_libraries(bingo_frame_tests PRIVATE
        bingo_protocol
)

# Typed protocol payload tests
add_executable(bingo_payload_tests
        tests/PayloadTests.cpp
)

target_link_libraries(bingo_payload_tests PRIVATE
        bingo_protocol
)

add_test(NAME PayloadTests
        COMMAND bingo_payload_tests
)

# Lobby tests
add_executable(bingo_lobby_tests
        tests/LobbyTests.cpp
)

target_link_libraries(bingo_lobby_tests PRIVATE
        bingo_server_core
)

# Game tests
add_executable(bingo_game_tests
        tests/GameTests.cpp
)

target_link_libraries(bingo_game_tests PRIVATE
        bingo_server_core
)

# Randomized gameplay stress tests
add_executable(bingo_randomized_game_tests
        tests/RandomizedGameTests.cpp
)

target_link_libraries(bingo_randomized_game_tests PRIVATE
        bingo_server_core
)

# TCP connection tests
add_executable(bingo_tcp_connection_tests
        tests/TcpConnectionTests.cpp
)

target_link_libraries(bingo_tcp_connection_tests PRIVATE
        bingo_network
)

# Server integration tests
add_executable(bingo_server_integration_tests
        tests/ServerIntegrationTests.cpp
)

target_link_libraries(bingo_server_integration_tests PRIVATE
        bingo_server_core
)

# Server shutdown edge-case tests
add_executable(bingo_server_shutdown_edge_case_tests
        tests/ServerShutdownEdgeCaseTests.cpp
)

target_link_libraries(bingo_server_shutdown_edge_case_tests PRIVATE
        bingo_server_core
)

# Server reliability tests
add_executable(bingo_server_reliability_tests
        tests/ServerReliabilityTests.cpp
)

target_link_libraries(bingo_server_reliability_tests PRIVATE
        bingo_server_core
)

# Server configuration tests
add_executable(bingo_server_config_tests
        tests/ServerConfigTests.cpp
)

target_link_libraries(bingo_server_config_tests PRIVATE
        bingo_server_core
)

# Logging tests
add_executable(bingo_logger_tests
        tests/LoggerTests.cpp
)

target_include_directories(bingo_logger_tests PRIVATE
        common/include
)

target_link_libraries(bingo_logger_tests PRIVATE
        Threads::Threads
)

# Automated TCP multiplayer integration suites
foreach(suite IN ITEMS
        Gameplay
        Rematch
        Disconnect
        RoomLifecycle
        ReadyOrdering
        ReadyDisconnect
        MoveConcurrency
        MoveDisconnect
)
    string(TOLOWER "${suite}" suite_lower)

    add_executable(bingo_automated_${suite_lower}_tests
            tests/multiplayer/Automated${suite}Tests.cpp
    )

    target_link_libraries(bingo_automated_${suite_lower}_tests PRIVATE
            bingo_server_core
    )
endforeach()

# Initial handshake validation tests
add_executable(bingo_handshake_validation_tests
        tests/HandshakeValidationTests.cpp
)

target_link_libraries(bingo_handshake_validation_tests PRIVATE
        bingo_server_core
)

# Client request validation tests
add_executable(bingo_request_validation_tests
        tests/RequestValidationTests.cpp
)

target_link_libraries(bingo_request_validation_tests PRIVATE
        bingo_server_core
)

# Partial frame disconnect tests
add_executable(bingo_automated_partial_frame_disconnect_tests
        tests/multiplayer/AutomatedPartialFrameDisconnectTests.cpp
)

target_link_libraries(bingo_automated_partial_frame_disconnect_tests PRIVATE
        bingo_server_core
)

# Client notification tests
add_executable(bingo_client_notification_tests
        tests/ClientNotificationTests.cpp
        apps/client/ClientInput.cpp
)

if(WIN32)
    target_sources(bingo_client_notification_tests PRIVATE
            platform/src/windows/TerminalInput.cpp
    )
else()
    target_sources(bingo_client_notification_tests PRIVATE
            platform/src/linux/TerminalInput.cpp
    )
endif()

target_include_directories(bingo_client_notification_tests PRIVATE
        apps/client
        platform/include
)

target_link_libraries(bingo_client_notification_tests PRIVATE
        bingo_protocol
        Threads::Threads
)

# Linux terminal input tests
if(UNIX)
    add_executable(bingo_terminal_input_tests
            tests/TerminalInputTests.cpp
            platform/src/linux/TerminalInput.cpp
    )
    target_include_directories(bingo_terminal_input_tests PRIVATE
            platform/include
    )
    target_link_libraries(bingo_terminal_input_tests PRIVATE
            Threads::Threads
    )
    set_project_options(bingo_terminal_input_tests)
    add_test(NAME TerminalInputTests
            COMMAND bingo_terminal_input_tests
    )
    set_tests_properties(TerminalInputTests PROPERTIES TIMEOUT 30)

    add_executable(bingo_client_startup_tests
            tests/ClientStartupTests.cpp
    )
    target_link_libraries(bingo_client_startup_tests PRIVATE
            bingo_server_core
    )
    set_project_options(bingo_client_startup_tests)
    add_dependencies(bingo_client_startup_tests bingo_client)
    add_test(NAME ClientStartupTests
            COMMAND bingo_client_startup_tests $<TARGET_FILE:bingo_client>
    )
    set_tests_properties(ClientStartupTests PROPERTIES TIMEOUT 60)
endif()

# Rematch menu test (uses a pseudo-terminal)
if(UNIX)
    add_executable(bingo_rematch_workflow_tests
            tests/RematchWorkflowTests.cpp
            apps/client/ClientRematchWorkflow.cpp
            apps/client/ClientInput.cpp
            apps/client/ClientRequests.cpp
            platform/src/linux/TerminalInput.cpp
    )
    target_include_directories(bingo_rematch_workflow_tests PRIVATE
            apps/client
            platform/include
    )
    target_link_libraries(bingo_rematch_workflow_tests PRIVATE
            bingo_network
            Threads::Threads
    )
    set_project_options(bingo_rematch_workflow_tests)
    add_test(NAME RematchWorkflowTests
            COMMAND bingo_rematch_workflow_tests
    )
    set_tests_properties(RematchWorkflowTests PROPERTIES TIMEOUT 30)
endif()

# Leave-room and send timeout tests
add_executable(bingo_room_exit_tests
        tests/RoomExitTests.cpp
)

target_link_libraries(bingo_room_exit_tests PRIVATE
        bingo_server_core
)

add_test(NAME RoomExitTests
        COMMAND bingo_room_exit_tests
)

set_tests_properties(RoomExitTests PROPERTIES
        TIMEOUT 30
)

# Register tests
add_test(NAME ProtocolTests
        COMMAND bingo_protocol_tests
)

add_test(NAME FrameTests
        COMMAND bingo_frame_tests
)

add_test(NAME LobbyTests
        COMMAND bingo_lobby_tests
)

add_test(NAME GameTests
        COMMAND bingo_game_tests
)

add_test(NAME TcpConnectionTests
        COMMAND bingo_tcp_connection_tests
)

add_test(NAME ServerIntegrationTests
        COMMAND bingo_server_integration_tests
)

add_test(NAME ServerShutdownEdgeCaseTests
        COMMAND bingo_server_shutdown_edge_case_tests
)

add_test(NAME ServerReliabilityTests
        COMMAND bingo_server_reliability_tests
)

add_test(NAME ServerConfigTests
        COMMAND bingo_server_config_tests
)

add_test(NAME LoggerTests
        COMMAND bingo_logger_tests
)

add_test(NAME HandshakeValidationTests
        COMMAND bingo_handshake_validation_tests
)

add_test(NAME RequestValidationTests
        COMMAND bingo_request_validation_tests
)

add_test(NAME RandomizedGameTests
        COMMAND bingo_randomized_game_tests
)

add_test(NAME AutomatedGameplayTests
        COMMAND bingo_automated_gameplay_tests
)

add_test(NAME AutomatedRematchTests
        COMMAND bingo_automated_rematch_tests
)

add_test(NAME AutomatedDisconnectTests
        COMMAND bingo_automated_disconnect_tests
)

add_test(NAME AutomatedRoomLifecycleTests
        COMMAND bingo_automated_roomlifecycle_tests
)

add_test(NAME AutomatedReadyOrderingTests
        COMMAND bingo_automated_readyordering_tests
)

add_test(NAME AutomatedReadyDisconnectTests
        COMMAND bingo_automated_readydisconnect_tests
)

add_test(NAME AutomatedMoveConcurrencyTests
        COMMAND bingo_automated_moveconcurrency_tests
)

add_test(NAME AutomatedMoveDisconnectTests
        COMMAND bingo_automated_movedisconnect_tests
)

add_test(NAME AutomatedPartialFrameDisconnectTests
        COMMAND bingo_automated_partial_frame_disconnect_tests
)

add_test(NAME ClientNotificationTests
        COMMAND bingo_client_notification_tests
)

# Test timeouts
set_tests_properties(TcpConnectionTests PROPERTIES
        TIMEOUT 15
)

set_tests_properties(ServerIntegrationTests PROPERTIES
        TIMEOUT 30
)

set_tests_properties(ServerShutdownEdgeCaseTests PROPERTIES
        TIMEOUT 15
)

set_tests_properties(ServerReliabilityTests PROPERTIES
        TIMEOUT 30
)

set_tests_properties(ServerConfigTests LoggerTests PROPERTIES
        TIMEOUT 10
)

set_tests_properties(HandshakeValidationTests PROPERTIES
        TIMEOUT 15
)

set_tests_properties(RequestValidationTests PROPERTIES
        TIMEOUT 15
)

set_tests_properties(
        AutomatedGameplayTests
        AutomatedRematchTests
        AutomatedDisconnectTests
        AutomatedRoomLifecycleTests
        AutomatedReadyOrderingTests
        AutomatedReadyDisconnectTests
        AutomatedMoveConcurrencyTests
        AutomatedMoveDisconnectTests
        AutomatedPartialFrameDisconnectTests
        PROPERTIES TIMEOUT 60
)

set_tests_properties(ClientNotificationTests PROPERTIES
        TIMEOUT 10
)

# Compiler options
set_project_options(bingo_protocol)
set_project_options(bingo_network)

set_project_options(bingo_server)
set_project_options(bingo_client)

set_project_options(bingo_protocol_tests)
set_project_options(bingo_frame_tests)
set_project_options(bingo_payload_tests)
set_project_options(bingo_lobby_tests)
set_project_options(bingo_game_tests)
set_project_options(bingo_randomized_game_tests)
set_project_options(bingo_tcp_connection_tests)
set_project_options(bingo_server_integration_tests)
set_project_options(bingo_server_shutdown_edge_case_tests)
set_project_options(bingo_server_reliability_tests)
set_project_options(bingo_server_config_tests)
set_project_options(bingo_logger_tests)
set_project_options(bingo_handshake_validation_tests)
set_project_options(bingo_request_validation_tests)

set_project_options(bingo_automated_gameplay_tests)
set_project_options(bingo_automated_rematch_tests)
set_project_options(bingo_automated_disconnect_tests)
set_project_options(bingo_automated_roomlifecycle_tests)
set_project_options(bingo_automated_readyordering_tests)
set_project_options(bingo_automated_readydisconnect_tests)
set_project_options(bingo_automated_moveconcurrency_tests)
set_project_options(bingo_automated_movedisconnect_tests)
set_project_options(bingo_automated_partial_frame_disconnect_tests)

set_project_options(bingo_client_notification_tests)
set_project_options(bingo_room_exit_tests)

# Join/rematch notices and waiting-room timeout
add_executable(bingo_room_notification_tests
        tests/RoomNotificationTests.cpp
)

target_link_libraries(bingo_room_notification_tests PRIVATE
        bingo_server_core
)

add_test(NAME RoomNotificationTests
        COMMAND bingo_room_notification_tests
)

set_tests_properties(RoomNotificationTests PROPERTIES TIMEOUT 60)

# Regression tests for resumed game state and duplicate saved tokens
add_executable(bingo_reconnect_fix_tests
        tests/ReconnectFixTests.cpp
)

target_link_libraries(bingo_reconnect_fix_tests PRIVATE
        bingo_server_core
)

set_project_options(bingo_reconnect_fix_tests)

add_test(NAME ReconnectFixTests
        COMMAND bingo_reconnect_fix_tests
)

set_tests_properties(ReconnectFixTests PROPERTIES TIMEOUT 30)
