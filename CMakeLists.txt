cmake_minimum_required(VERSION 3.21)

project(
    DobotInterfaceTest
    VERSION 0.1.0
    DESCRIPTION "Standalone DOBOT TCP interface test aligned with PanTheraSys"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not supported. Use a separate build directory.")
endif()

set(PANTHERA_SOURCE_ROOT "D:/Me/ruxinaai/PanTheraSys" CACHE PATH "Read-only PanTheraSys source root")

if(NOT EXISTS "${PANTHERA_SOURCE_ROOT}/src/adapters/dobot/dobot_tcp_client.cpp")
    message(FATAL_ERROR "PanTheraSys DOBOT adapter was not found under: ${PANTHERA_SOURCE_ROOT}")
endif()

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Network Widgets)

if(MSVC)
    add_compile_options(/W4 /permissive- /EHsc /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_executable(
    dobot_interface_test
    ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp
    ${PANTHERA_SOURCE_ROOT}/src/adapters/dobot/dobot_tcp_client.cpp
    ${PANTHERA_SOURCE_ROOT}/src/adapters/dobot/dobot_tcp_client.h
)

target_include_directories(dobot_interface_test PRIVATE ${PANTHERA_SOURCE_ROOT}/src)
target_link_libraries(dobot_interface_test PRIVATE Qt6::Core Qt6::Network)

add_executable(
    dobot_interface_panel
    ${CMAKE_CURRENT_SOURCE_DIR}/src/panel_main.cpp
    ${PANTHERA_SOURCE_ROOT}/src/adapters/dobot/dobot_tcp_client.cpp
    ${PANTHERA_SOURCE_ROOT}/src/adapters/dobot/dobot_tcp_client.h
)

target_include_directories(dobot_interface_panel PRIVATE ${PANTHERA_SOURCE_ROOT}/src)
target_link_libraries(dobot_interface_panel PRIVATE Qt6::Core Qt6::Network Qt6::Widgets)
