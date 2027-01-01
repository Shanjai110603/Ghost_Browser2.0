add_library(ghost_networking STATIC
    NetworkEngine.cpp NetworkEngine.h
    DoHClient.cpp DoHClient.h
    ECHForcer.cpp ECHForcer.h
    TorController.cpp TorController.h
    WireGuardClient.cpp WireGuardClient.h
    SSHSocksProxy.cpp SSHSocksProxy.h
    BlocklistEngine.cpp BlocklistEngine.h
)
target_include_directories(ghost_networking PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_networking PUBLIC
    ghost_ipc
    ghost_memory
    spdlog::spdlog
    OpenSSL::SSL
    OpenSSL::Crypto
    CURL::libcurl
)
# Windows: Winsock2 for TorController/SSHSocksProxy, Bcrypt for random
if(WIN32)
    target_link_libraries(ghost_networking PUBLIC ws2_32 Bcrypt)
endif()