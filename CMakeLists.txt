cmake_minimum_required(VERSION 3.25)
project(GhostBrowser VERSION 1.0.0 LANGUAGES CXX)

# ═══════════════════════════════════════════════════════════════
# Ghost Browser — Top-Level Build Orchestrator
# ═══════════════════════════════════════════════════════════════

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ─── Platform Detection ──────────────────────────────────────
if(WIN32)
    set(GHOST_PLATFORM "WINDOWS")
elseif(UNIX AND NOT APPLE)
    set(GHOST_PLATFORM "LINUX")
elseif(APPLE)
    set(GHOST_PLATFORM "MACOS")
else()
    message(FATAL_ERROR "Unsupported platform")
endif()

add_compile_definitions(GHOST_PLATFORM_${GHOST_PLATFORM}=1)
message(STATUS "Ghost Browser target platform: ${GHOST_PLATFORM}")

# ─── Compiler Hardening ──────────────────────────────────────
if(MSVC)
    # /W4   = High warning level
    # /WX   = Warnings as errors
    # /GS   = Buffer security checks (stack canaries)
    # /sdl  = Additional security development lifecycle checks
    # /guard:cf = Control Flow Guard
    add_compile_options(/W4 /WX /GS /sdl /guard:cf)
    add_link_options(/DYNAMICBASE /NXCOMPAT /CETCOMPAT)

    # Release: LTO + optimizations
    if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_CONFIGURATION_TYPES)
        add_link_options($<$<CONFIG:Release>:/LTCG>)
        add_compile_options($<$<CONFIG:Release>:/GL>)
    endif()

    # Disable specific warnings that fire in third-party headers
    add_compile_options(/wd4100)  # unreferenced formal parameter (in stubs)
else()
    add_compile_options(
        -Wall -Wextra -Werror
        -fstack-protector-strong
        -D_FORTIFY_SOURCE=2
        -fPIE
        -Wformat=2
        -Wformat-security
        -Wconversion
        -Wsign-conversion
    )
    add_link_options(
        -Wl,-z,relro
        -Wl,-z,now
        -pie
    )
endif()

# ─── Debug: AddressSanitizer + UBSan ─────────────────────────
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    if(NOT MSVC)
        add_compile_options(-fsanitize=address -fsanitize=undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address -fsanitize=undefined)
    endif()
endif()

# ─── Release: LTO + Symbol Stripping ─────────────────────────
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    if(NOT MSVC)
        add_compile_options(-O2 -flto)
        add_link_options(-flto -s)
    endif()
endif()

# ─── Global include for security constants ────────────────────
include_directories(${CMAKE_SOURCE_DIR})

# ─── vcpkg Package Discovery ─────────────────────────────────
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)
find_package(unofficial-sqlite3 CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

# Botan may have different package names depending on vcpkg version
find_package(Botan CONFIG QUIET)
if(NOT Botan_FOUND)
    find_package(unofficial-botan CONFIG QUIET)
endif()

# Platform-specific dependencies
if(GHOST_PLATFORM STREQUAL "WINDOWS")
    find_package(unofficial-webview2 CONFIG REQUIRED)
    find_package(wil CONFIG REQUIRED)
endif()

if(GHOST_PLATFORM STREQUAL "LINUX")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK4 REQUIRED gtk4)
    pkg_check_modules(WEBKIT2GTK REQUIRED webkit2gtk-4.1)
endif()

# ─── Subdirectories ──────────────────────────────────────────
# Order matters: dependencies first
add_subdirectory(src/ipc)
add_subdirectory(src/memory)
add_subdirectory(src/networking)
add_subdirectory(src/fingerprint)
add_subdirectory(src/storage)
add_subdirectory(src/isolation)
add_subdirectory(src/renderer)
add_subdirectory(src/orchestrator)

# Tests (optional, can be disabled)
option(GHOST_BUILD_TESTS "Build Ghost Browser test suite" ON)
if(GHOST_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
