cmake_minimum_required(VERSION 3.25)
project(GhostBrowser VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
# Static runtime: the browser runs without a separate Visual C++ install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(GHOST_SANITIZE "Address and undefined behaviour sanitizers (GCC/Clang)" OFF)

if(MSVC)
    add_compile_options(/W4 /utf-8 /permissive- /GS /sdl /guard:cf /EHsc)
    add_link_options(/DYNAMICBASE /NXCOMPAT /CETCOMPAT /guard:cf)
else()
    add_compile_options(-Wall -Wextra -Werror)
    if(GHOST_SANITIZE)
        add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -g)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

include(cmake/ThirdParty.cmake)

# Browser logic without any Windows dependency. Builds and is tested anywhere.
add_library(ghost_core STATIC
    src/core/commands.cpp
    src/core/session.cpp
    src/core/tab_model.cpp
    src/core/url.cpp)
target_include_directories(ghost_core PUBLIC src)
target_include_directories(ghost_core SYSTEM PUBLIC "${GHOST_DEPS}/include")

if(WIN32)
    add_subdirectory(src/app)
endif()

enable_testing()
add_subdirectory(tests)
