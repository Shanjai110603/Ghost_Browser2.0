add_executable(ghost_renderer
    main_renderer.cpp
    RendererProcess.cpp RendererProcess.h
    WebViewHost.cpp WebViewHost.h
    JSInjector.cpp JSInjector.h
    PixelPipe.cpp PixelPipe.h
)
target_include_directories(ghost_renderer PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_renderer PRIVATE
    ghost_ipc ghost_fingerprint ghost_memory ghost_isolation
    spdlog::spdlog
    unofficial::webview2::webview2
    WIL::WIL
)
if(GHOST_PLATFORM STREQUAL "WINDOWS")
    target_link_libraries(ghost_renderer PRIVATE user32 kernel32 ole32 oleaut32 uuid windowscodecs shlwapi)
endif()