set(ui_dir "${PROJECT_SOURCE_DIR}/ui")
set(ui_cpp "${CMAKE_CURRENT_BINARY_DIR}/ui_files.cpp")
add_custom_command(
    OUTPUT "${ui_cpp}"
    COMMAND "${CMAKE_COMMAND}" -DOUT=${ui_cpp} -DDIR=${ui_dir} -DFILES=index.html,ui.css,ui.js,pages.js,inject/fingerprint.js,inject/hide.js,inject/login.js
            -P "${PROJECT_SOURCE_DIR}/cmake/EmbedUi.cmake"
    DEPENDS "${ui_dir}/index.html" "${ui_dir}/ui.css" "${ui_dir}/ui.js" "${ui_dir}/pages.js" "${ui_dir}/inject/fingerprint.js" "${ui_dir}/inject/hide.js" "${ui_dir}/inject/login.js" "${PROJECT_SOURCE_DIR}/cmake/EmbedUi.cmake"
    COMMENT "Embedding the toolbar page"
    VERBATIM)

enable_language(RC)
add_executable(ghost_browser WIN32
    browser_pages.cpp
    browser_passwords.cpp
    browser_window.cpp
    downloads.cpp
    http.cpp
    main.cpp
    passwords.cpp
    privacy.cpp
    self_test.cpp
    tab.cpp
    tor.cpp
    web_environment.cpp
    win_util.cpp
    ghost_browser.rc
    "${ui_cpp}")
set_source_files_properties(ghost_browser.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/ghost.ico;${CMAKE_CURRENT_SOURCE_DIR}/ghost_browser.manifest;${GHOST_LISTS}/easylist.txt;${GHOST_LISTS}/easyprivacy.txt;${GHOST_LISTS}/suffixes.txt")
target_compile_definitions(ghost_browser PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00
    GHOST_TOR_HASH="${GHOST_TOR_HASH}" GHOST_LYREBIRD_HASH="${GHOST_LYREBIRD_HASH}")
target_include_directories(ghost_browser PRIVATE "${PROJECT_SOURCE_DIR}/src" "${GHOST_LISTS}")  # the lists are resources
target_link_libraries(ghost_browser PRIVATE ghost_core ghost_net ghost_vault webview2 advapi32 bcrypt comdlg32 crypt32 dwmapi ole32 shell32 shlwapi user32 version winhttp wtsapi32)
# Tor and its bridge program sit in a folder next to the browser.
set(tor_dir "$<TARGET_FILE_DIR:ghost_browser>/tor")
add_custom_command(TARGET ghost_browser POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${tor_dir}/licenses"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${GHOST_TOR}/tor/tor.exe" "${GHOST_TOR}/tor/pluggable_transports/lyrebird.exe" "${GHOST_TOR}/tor/pluggable_transports/pt_config.json" "${tor_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${GHOST_TOR}/docs" "${tor_dir}/licenses"
    VERBATIM)
if(MSVC)
    # The manifest comes from the resource file.
    target_link_options(ghost_browser PRIVATE /MANIFEST:NO)
else()
    target_link_options(ghost_browser PRIVATE -static -municode)
endif()
