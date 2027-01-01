add_executable(ghost_doh_test         test_doh_client.cpp)
add_executable(ghost_blocklist_test   test_blocklist_engine.cpp)
add_executable(ghost_memory_test      test_memory_camouflage.cpp)

foreach(tgt ghost_doh_test ghost_blocklist_test ghost_memory_test)
    target_include_directories(${tgt} PRIVATE ${CMAKE_SOURCE_DIR})
    target_link_libraries(${tgt} PRIVATE
        ghost_networking
        ghost_memory
        ghost_ipc
        spdlog::spdlog
        CURL::libcurl
        OpenSSL::SSL OpenSSL::Crypto
    )
    if(WIN32)
        target_link_libraries(${tgt} PRIVATE ws2_32 Bcrypt Crypt32)
    endif()
endforeach()

add_test(NAME phase5_doh       COMMAND ghost_doh_test)
add_test(NAME phase5_blocklist COMMAND ghost_blocklist_test)
add_test(NAME phase5_memory    COMMAND ghost_memory_test)
