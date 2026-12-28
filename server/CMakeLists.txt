# Server implementation library
add_library(bingo_server_core STATIC
        src/TcpServer.cpp
        src/TcpServerClient.cpp
        src/TcpServerDisconnect.cpp
        src/TcpServerMessaging.cpp
        src/TcpServerRequests.cpp
        src/TcpServerRoomRequests.cpp
        src/TcpServerGameRequests.cpp
        src/TcpServerRematch.cpp
        src/TcpServerGameStart.cpp
        src/TcpServerRooms.cpp
        src/Room.cpp
        src/Lobby.cpp
        src/Game.cpp
)

target_include_directories(bingo_server_core PUBLIC
        ${PROJECT_SOURCE_DIR}/common/include
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(bingo_server_core PUBLIC
        bingo_network
        Boost::headers
        Threads::Threads
)

if(WIN32)
    target_link_libraries(bingo_server_core PUBLIC
            ws2_32
            mswsock
    )
endif()

set_project_options(bingo_server_core)
