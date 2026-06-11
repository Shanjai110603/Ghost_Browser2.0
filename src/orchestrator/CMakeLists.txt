add_executable(ghost_browser WIN32
    main.cpp
    AppWindow.cpp AppWindow.h
    TabManager.cpp TabManager.h
    IPCBroker.cpp IPCBroker.h
    ProfileManager.cpp ProfileManager.h
    ShieldController.cpp ShieldController.h
    ${CMAKE_SOURCE_DIR}/src/renderer/PixelPipe.cpp
)
target_include_directories(ghost_browser PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_browser PRIVATE
    ghost_ipc ghost_memory ghost_storage ghost_isolation
    spdlog::spdlog nlohmann_json::nlohmann_json
)
if(GHOST_PLATFORM STREQUAL "WINDOWS")
    target_link_libraries(ghost_browser PRIVATE
        user32 kernel32 ole32 comctl32 d2d1 dwrite dwmapi
    )
endif()