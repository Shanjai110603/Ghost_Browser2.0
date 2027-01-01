set(ui_dir "${PROJECT_SOURCE_DIR}/ui")
set(ui_cpp "${CMAKE_CURRENT_BINARY_DIR}/ui_files.cpp")
add_custom_command(
    OUTPUT "${ui_cpp}"
    COMMAND "${CMAKE_COMMAND}" -DOUT=${ui_cpp} -DDIR=${ui_dir} -DFILES=index.html,ui.css,ui.js,pages.js,inject/fingerprint.js,inject/hide.js
            -P "${PROJECT_SOURCE_DIR}/cmake/EmbedUi.cmake"
    DEPENDS "${ui_dir}/index.html" "${ui_dir}/ui.css" "${ui_dir}/ui.js" "${ui_dir}/pages.js" "${ui_dir}/inject/fingerprint.js" "${ui_dir}/inject/hide.js" "${PROJECT_SOURCE_DIR}/cmake/EmbedUi.cmake"
    COMMENT "Embedding the toolbar page"
    VERBATIM)

enable_language(RC)
add_executable(ghost_browser WIN32
    browser_pages.cpp
    browser_window.cpp
    downloads.cpp
    http.cpp
    main.cpp
    privacy.cpp
    self_test.cpp
    tab.cpp
    web_environment.cpp
    win_util.cpp
    ghost_browser.rc
    "${ui_cpp}")
set_source_files_properties(ghost_browser.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/ghost.ico;${CMAKE_CURRENT_SOURCE_DIR}/ghost_browser.manifest;${GHOST_LISTS}/easylist.txt;${GHOST_LISTS}/easyprivacy.txt;${GHOST_LISTS}/suffixes.txt")
target_compile_definitions(ghost_browser PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
target_include_directories(ghost_browser PRIVATE "${PROJECT_SOURCE_DIR}/src" "${GHOST_LISTS}")  # the lists are resources
target_link_libraries(ghost_browser PRIVATE ghost_core ghost_net webview2 advapi32 bcrypt comdlg32 dwmapi ole32 shell32 shlwapi user32 version winhttp)
if(MSVC)
    # The manifest comes from the resource file.
    target_link_options(ghost_browser PRIVATE /MANIFEST:NO)
else()
    target_link_options(ghost_browser PRIVATE -static -municode)
endif()
