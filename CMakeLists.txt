cmake_minimum_required(VERSION 3.22)

project(robots6502 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ROBOTS_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
set(ROBOTS_DEFAULT_CPU_HZ 5000 CACHE STRING "Default robot CPU frequency in Hz")

find_package(raylib REQUIRED)

set(ROBOTS_CORE_SOURCES
    src/cpu/6502.cpp
    src/cpu/bus.cpp
    src/cpu/tiny_bus.cpp
    src/game/day_night.cpp
    src/game/dumb_bot.cpp
    src/game/fork_bot.cpp
    src/game/simple_bot.cpp
    src/game/tiny_robot.cpp
    src/game/mmio.cpp
    src/game/program_loader.cpp
    src/game/robot.cpp
    src/game/world.cpp
)

add_executable(robots6502
    src/main.cpp
    ${ROBOTS_CORE_SOURCES}
)

target_include_directories(robots6502
    PRIVATE
        include
)

target_compile_definitions(robots6502
    PRIVATE
        ROBOTS_DEFAULT_CPU_HZ=${ROBOTS_DEFAULT_CPU_HZ}
)

if(MSVC)
    target_compile_options(robots6502 PRIVATE /W4 /permissive-)
    if(ROBOTS_WARNINGS_AS_ERRORS)
        target_compile_options(robots6502 PRIVATE /WX)
    endif()
else()
    target_compile_options(robots6502 PRIVATE -Wall -Wextra -Wpedantic)
    if(ROBOTS_WARNINGS_AS_ERRORS)
        target_compile_options(robots6502 PRIVATE -Werror)
    endif()
endif()

target_link_libraries(robots6502 PRIVATE raylib)

add_executable(robots_sim_server
    src/sim_server_main.cpp
    src/server/ipc_server.cpp
    src/server/simulation_server.cpp
    ${ROBOTS_CORE_SOURCES}
)

target_include_directories(robots_sim_server
    PRIVATE
        include
)

target_compile_definitions(robots_sim_server
    PRIVATE
        ROBOTS_DEFAULT_CPU_HZ=${ROBOTS_DEFAULT_CPU_HZ}
)

if(MSVC)
    target_compile_options(robots_sim_server PRIVATE /W4 /permissive-)
    if(ROBOTS_WARNINGS_AS_ERRORS)
        target_compile_options(robots_sim_server PRIVATE /WX)
    endif()
else()
    target_compile_options(robots_sim_server PRIVATE -Wall -Wextra -Wpedantic)
    if(ROBOTS_WARNINGS_AS_ERRORS)
        target_compile_options(robots_sim_server PRIVATE -Werror)
    endif()
endif()

if(WIN32)
    target_link_libraries(robots_sim_server PRIVATE ws2_32)
endif()

add_executable(robots_admin_viewer
    src/admin_viewer_main.cpp
    src/server/ipc_client.cpp
)

target_include_directories(robots_admin_viewer
    PRIVATE
        include
)

target_compile_definitions(robots_admin_viewer
    PRIVATE
        ROBOTS_DEFAULT_CPU_HZ=${ROBOTS_DEFAULT_CPU_HZ}
)

if(MSVC)
    target_compile_options(robots_admin_viewer PRIVATE /W4 /permissive-)
    if(ROBOTS_WARNINGS_AS_ERRORS)
        target_compile_options(robots_admin_viewer PRIVATE /WX)
    endif()
else()
    target_compile_options(robots_admin_viewer PRIVATE -Wall -Wextra -Wpedantic)
    if(ROBOTS_WARNINGS_AS_ERRORS)
        target_compile_options(robots_admin_viewer PRIVATE -Werror)
    endif()
endif()

target_link_libraries(robots_admin_viewer PRIVATE raylib)
if(WIN32)
    target_link_libraries(robots_admin_viewer PRIVATE ws2_32)
endif()
