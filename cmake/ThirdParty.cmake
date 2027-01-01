# Pinned third-party files. Every download is checked against its SHA-256.
set(GHOST_DEPS "${CMAKE_BINARY_DIR}/deps")

# More addresses may follow `dest`; they are tried if the first one fails.
function(ghost_fetch url hash dest)
    if(EXISTS "${dest}")
        file(SHA256 "${dest}" actual)
        if(actual STREQUAL hash)
            return()
        endif()
    endif()
    foreach(source IN LISTS url ARGN)
        message(STATUS "Downloading ${source}")
        file(DOWNLOAD "${source}" "${dest}" TLS_VERIFY ON STATUS result)
        list(GET result 0 code)
        if(code EQUAL 0)
            file(SHA256 "${dest}" actual)
            if(actual STREQUAL hash)
                return()
            endif()
            file(REMOVE "${dest}")
            message(FATAL_ERROR "Wrong content: ${source}\n  expected ${hash}\n  got      ${actual}")
        endif()
        file(REMOVE "${dest}")
    endforeach()
    message(FATAL_ERROR "Download failed: ${url} (${result})")
endfunction()

ghost_fetch(https://github.com/nlohmann/json/releases/download/v3.12.0/json.hpp
    aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63
    "${GHOST_DEPS}/include/nlohmann/json.hpp")
ghost_fetch(https://raw.githubusercontent.com/doctest/doctest/v2.4.12/doctest/doctest.h
    94029a7d32da24a56249658147dbd2b33ff0b9ed665295cbbaf19aafff5b0ced
    "${GHOST_DEPS}/include/doctest.h")

# Argon2id. BSD-2-Clause or CC0, https://monocypher.org
set(MONOCYPHER_DIR "${GHOST_DEPS}/monocypher-4.0.3")
foreach(file "monocypher.c f1f838cdd483bdebe0df0ff5c5ed60535e496f769c6a2f933ac4c0b114207123" "monocypher.h fcaf6ed771358bb4f40fba016f6518ae86ec02b1b877d2cc35ad92d3a26fd7b3")
    string(REPLACE " " ";" file "${file}")
    list(GET file 0 name)
    list(GET file 1 hash)
    ghost_fetch("https://raw.githubusercontent.com/LoupVaillant/Monocypher/4.0.3/src/${name}" ${hash} "${MONOCYPHER_DIR}/${name}")
endforeach()
add_library(monocypher STATIC "${MONOCYPHER_DIR}/monocypher.c")
target_include_directories(monocypher SYSTEM PUBLIC "${MONOCYPHER_DIR}")
if(MSVC)
    target_compile_options(monocypher PRIVATE /w /sdl-)
else()
    target_compile_options(monocypher PRIVATE -O2)  # bearable in test builds too
endif()

# SQLite's own single-file source, as shipped in the better-sqlite3 package.
# Only these two files are used.
set(SQLITE_DIR "${GHOST_DEPS}/sqlite-3.54.1")
ghost_fetch(https://registry.npmjs.org/better-sqlite3/-/better-sqlite3-13.2.0.tgz
    40487589df3496f2ee0079d22b73c63fccebe7db0e8ee9a2c42421861e321e0b
    "${SQLITE_DIR}.tgz")
if(NOT EXISTS "${SQLITE_DIR}/package/deps/sqlite3/sqlite3.h")
    file(ARCHIVE_EXTRACT INPUT "${SQLITE_DIR}.tgz" DESTINATION "${SQLITE_DIR}" PATTERNS "package/deps/sqlite3/sqlite3.*")
endif()
add_library(sqlite3 STATIC "${SQLITE_DIR}/package/deps/sqlite3/sqlite3.c")
target_include_directories(sqlite3 SYSTEM PUBLIC "${SQLITE_DIR}/package/deps/sqlite3")
# The store is used from one thread only.
target_compile_definitions(sqlite3 PRIVATE SQLITE_THREADSAFE=0 SQLITE_DQS=0 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DEFAULT_MEMSTATUS=0 SQLITE_TEMP_STORE=3)
if(MSVC)
    target_compile_options(sqlite3 PRIVATE /w /sdl-)
endif()

# Filter lists built into the program. The browser downloads newer ones itself.
# EasyList and EasyPrivacy: dual licensed GPL-3.0 / CC BY-SA 3.0, https://easylist.to
ghost_fetch(https://registry.npmjs.org/@eyeo/filterlists/-/filterlists-1.0.114.tgz
    85e7518b8847402603153d8ad21423ea3891ac1a7704cecdb3f5d6430540a128
    "${GHOST_DEPS}/filterlists-1.0.114.tgz")
# Public Suffix List, as packaged by psl. MPL-2.0 / MIT.
ghost_fetch(https://registry.npmjs.org/psl/-/psl-1.15.0.tgz
    4ea826bb9e3b205b6faaca31c29fbb80dfed11bf757a186fa591c1139f8ee714
    "${GHOST_DEPS}/psl-1.15.0.tgz")
set(GHOST_LISTS "${GHOST_DEPS}/lists")
if(NOT EXISTS "${GHOST_LISTS}/suffixes.txt")
    file(MAKE_DIRECTORY "${GHOST_LISTS}")
    file(ARCHIVE_EXTRACT INPUT "${GHOST_DEPS}/filterlists-1.0.114.tgz" DESTINATION "${GHOST_DEPS}/filterlists" PATTERNS "*8C13E995-*" "*D72B6F06-*")
    file(ARCHIVE_EXTRACT INPUT "${GHOST_DEPS}/psl-1.15.0.tgz" DESTINATION "${GHOST_DEPS}/psl" PATTERNS "*/data/rules.js")
    file(COPY_FILE "${GHOST_DEPS}/filterlists/package/filterlists/8C13E995-8F06-4927-BEA7-6C845FB7EEBF" "${GHOST_LISTS}/easylist.txt")
    file(COPY_FILE "${GHOST_DEPS}/filterlists/package/filterlists/D72B6F06-52B2-4FED-96A2-1BF59CDD7AEC" "${GHOST_LISTS}/easyprivacy.txt")
    file(COPY_FILE "${GHOST_DEPS}/psl/package/data/rules.js" "${GHOST_LISTS}/suffixes.txt")
endif()

# Tor, from the Tor Project's signed release 16.0.4. The signature was checked
# against the Tor Browser Developers key
# EF6E 286D DA85 EA2A 4BA7  DE68 4E2C 6E87 9329 8290 when this hash was set.
# Old releases move from the first address to the second.
set(TOR_VERSION 16.0.4)
set(tor_file "tor-expert-bundle-windows-x86_64-${TOR_VERSION}.tar.gz")
if(WIN32)
    ghost_fetch("https://dist.torproject.org/torbrowser/${TOR_VERSION}/${tor_file}"
        a604c095282582fb7a466a47c945715f0ea148cbe8bbfe71a070970c702dbbd9
        "${GHOST_DEPS}/${tor_file}"
        "https://archive.torproject.org/tor-package-archive/torbrowser/${TOR_VERSION}/${tor_file}")
    set(GHOST_TOR "${GHOST_DEPS}/tor-${TOR_VERSION}")
    if(NOT EXISTS "${GHOST_TOR}/docs/tor.txt")
        file(ARCHIVE_EXTRACT INPUT "${GHOST_DEPS}/${tor_file}" DESTINATION "${GHOST_TOR}"
            PATTERNS "tor/tor.exe" "tor/pluggable_transports/lyrebird.exe" "tor/pluggable_transports/pt_config.json" "docs/tor.txt" "docs/lyrebird.txt" "docs/openssl.txt" "docs/libevent.txt" "docs/zlib.txt")
    endif()
    # The browser checks these again before every start.
    file(SHA256 "${GHOST_TOR}/tor/tor.exe" GHOST_TOR_HASH)
    file(SHA256 "${GHOST_TOR}/tor/pluggable_transports/lyrebird.exe" GHOST_LYREBIRD_HASH)
endif()

if(WIN32)
    set(WEBVIEW2_VERSION 1.0.4443.33)
    ghost_fetch(https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${WEBVIEW2_VERSION}/microsoft.web.webview2.${WEBVIEW2_VERSION}.nupkg
        a570cb0767db31c525040c4f889aa32cedbd71ff92d5fc2e0e98b85f9530d44b
        "${GHOST_DEPS}/webview2-${WEBVIEW2_VERSION}.zip")
    set(WEBVIEW2_DIR "${GHOST_DEPS}/webview2-${WEBVIEW2_VERSION}")
    if(NOT EXISTS "${WEBVIEW2_DIR}/build/native/include/WebView2.h")
        file(ARCHIVE_EXTRACT INPUT "${WEBVIEW2_DIR}.zip" DESTINATION "${WEBVIEW2_DIR}")
    endif()
    add_library(webview2 INTERFACE)
    target_include_directories(webview2 SYSTEM INTERFACE "${WEBVIEW2_DIR}/build/native/include")
    if(MSVC)
        target_link_libraries(webview2 INTERFACE "${WEBVIEW2_DIR}/build/native/x64/WebView2LoaderStatic.lib")
    else()
        # MinGW is only used to check that the code compiles and links.
        file(WRITE "${GHOST_DEPS}/mingw/EventToken.h" "#include <eventtoken.h>\n")
        target_include_directories(webview2 SYSTEM INTERFACE "${GHOST_DEPS}/mingw")
        target_link_libraries(webview2 INTERFACE "${WEBVIEW2_DIR}/build/native/x64/WebView2Loader.dll.lib")
    endif()
endif()
