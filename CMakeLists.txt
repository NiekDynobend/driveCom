cmake_minimum_required(VERSION 3.20)

project(McDriveControl)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

# Everything except the programs' main() functions.
# serial_port.cpp is the Windows version, serial_port_posix.cpp the Linux one;
# each compiles to nothing on the other platform.
add_library(drivecom_core STATIC
    src/serial/frame.cpp
    src/serial/frame_link.cpp
    src/serial/serial_port.cpp
    src/serial/serial_port_posix.cpp
    src/thread/thread_timer.cpp
    src/drive/serial_drive.cpp
    src/drive/sim_drive.cpp
    src/drive/drive_controller.cpp
    src/drive/profile.cpp
    src/net/json_lite.cpp
    src/net/tcp_server.cpp)
target_include_directories(drivecom_core PUBLIC include)
target_link_libraries(drivecom_core PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(drivecom_core PUBLIC ws2_32)
endif()

# Command-line tool, talks to the STM32 directly (unchanged behaviour).
add_executable(mc_control
    src/main.cpp
    src/ui/user_interface.cpp)
target_link_libraries(mc_control PRIVATE drivecom_core)

# Daemon for the Pi: serves the desktop UI over TCP (see docs/network_protocol.md).
add_executable(drive_daemon src/daemon_main.cpp)
target_link_libraries(drive_daemon PRIVATE drivecom_core)

# Tests: json parser, controller safety rules, TCP protocol.
add_executable(drivecom_tests tests/test_main.cpp)
target_link_libraries(drivecom_tests PRIVATE drivecom_core)
enable_testing()
add_test(NAME drivecom_tests COMMAND drivecom_tests)
