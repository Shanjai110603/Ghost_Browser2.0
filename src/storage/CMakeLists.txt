add_library(ghost_storage STATIC
    ProfileStore.cpp ProfileStore.h
    BookmarkManager.cpp BookmarkManager.h
    HistoryManager.cpp HistoryManager.h
    CredentialVault.cpp CredentialVault.h
    DownloadManager.cpp DownloadManager.h
)
target_include_directories(ghost_storage PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_storage PUBLIC
    spdlog::spdlog unofficial::sqlite3::sqlite3 OpenSSL::Crypto nlohmann_json::nlohmann_json
)