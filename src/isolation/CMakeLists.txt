add_library(ghost_isolation STATIC
    SandboxFactory.cpp SandboxFactory.h
    AppContainerWin.cpp AppContainerWin.h
    NamespaceSandboxLinux.cpp NamespaceSandboxLinux.h
    SeatbeltMac.cpp SeatbeltMac.h
)
target_include_directories(ghost_isolation PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_isolation PUBLIC ghost_ipc spdlog::spdlog)