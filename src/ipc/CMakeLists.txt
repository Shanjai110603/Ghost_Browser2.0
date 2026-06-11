# IPC Module
add_library(ghost_ipc STATIC
    IPCChannel.cpp
    IPCChannel.h
    ProcessSpawner.cpp
    ProcessSpawner.h
    MessageTypes.h
    SecurityUtils.cpp
    SecurityUtils.h
)

target_include_directories(ghost_ipc PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}  # For security_constants.h
)

target_link_libraries(ghost_ipc PUBLIC
    spdlog::spdlog
#    OpenSSL::SSL
#    OpenSSL::Crypto
)

# Windows-specific link libraries for Named Pipes and process management
if(GHOST_PLATFORM STREQUAL "WINDOWS")
    target_link_libraries(ghost_ipc PUBLIC
        kernel32
        advapi32
        bcrypt
    )
endif()
