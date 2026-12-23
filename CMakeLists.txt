cmake_minimum_required(VERSION 3.20)

project(coldhex_viewer VERSION 0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)
include(GNUInstallDirs)

find_package(Qt6 6.4 REQUIRED COMPONENTS Concurrent Widgets)
include(cmake/Dependencies.cmake)

# Applied to our own targets only, not to third-party code.
add_library(coldhex_options INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(coldhex_options INTERFACE -Wall -Wextra -Wpedantic)
endif()

add_subdirectory(src)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
