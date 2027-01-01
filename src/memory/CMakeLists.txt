add_library(ghost_memory STATIC
    RAMDiskManager.cpp RAMDiskManager.h
    ClipboardVault.cpp ClipboardVault.h
    MemoryCamouflage.cpp MemoryCamouflage.h
)
target_include_directories(ghost_memory PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_memory PUBLIC
    ghost_ipc
    spdlog::spdlog
    OpenSSL::Crypto
)
# Windows-specific: link Crypt32 (CryptProtectMemory), BCrypt
if(WIN32)
    target_link_libraries(ghost_memory PUBLIC Crypt32 Bcrypt)
endif()