add_library(ghost_memory STATIC
    RAMDiskManager.cpp RAMDiskManager.h
    ClipboardVault.cpp ClipboardVault.h
    MemoryCamouflage.cpp MemoryCamouflage.h
)
target_include_directories(ghost_memory PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_memory PUBLIC spdlog::spdlog OpenSSL::Crypto)