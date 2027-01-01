cmake_minimum_required(VERSION 3.22)

project(DrishtiRemote VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

if(NOT DEFINED DRISHTI_VERSION)
    set(DRISHTI_VERSION "${PROJECT_VERSION}")
endif()
add_compile_definitions(DRISHTI_VERSION="${DRISHTI_VERSION}")

option(DRISHTI_BUILD_TESTS "Build the QtTest suite" ON)
option(DRISHTI_BUILD_APP "Build the DrishtiRemote desktop app" ON)
option(DRISHTI_BUILD_SERVER "Build the DrishtiRelay server" ON)

find_package(Qt6 REQUIRED COMPONENTS Core Network Gui WebSockets)
if(DRISHTI_BUILD_APP)
    find_package(Qt6 REQUIRED COMPONENTS Widgets DBus Svg)
endif()
if(DRISHTI_BUILD_APP OR DRISHTI_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Concurrent)
endif()
if(DRISHTI_BUILD_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
endif()
if(DRISHTI_BUILD_APP OR DRISHTI_BUILD_TESTS)
    find_package(ZLIB REQUIRED)
endif()
find_package(OpenSSL REQUIRED)

# PipeWire headers are optional: the app resolves libpipewire at runtime via QLibrary so it
# still launches on systems without PipeWire, and Wayland portal capture degrades cleanly.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(DRISHTI_PIPEWIRE QUIET libpipewire-0.3)
endif()

add_subdirectory(src/core)

if(DRISHTI_BUILD_SERVER)
    add_subdirectory(src/server)
endif()

if(DRISHTI_BUILD_APP)
    add_subdirectory(src/platform)
    add_subdirectory(src/app)
endif()

if(DRISHTI_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
