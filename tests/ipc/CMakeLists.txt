add_executable(ghost_ipc_test test_ipc_auth.cpp)

target_include_directories(ghost_ipc_test PRIVATE ${CMAKE_SOURCE_DIR})

target_link_libraries(ghost_ipc_test PRIVATE
    ghost_ipc
#    spdlog::spdlog
)

# If it requires Windows libraries
if(GHOST_PLATFORM STREQUAL "WINDOWS")
    target_link_libraries(ghost_ipc_test PRIVATE bcrypt)
endif()

add_test(NAME IPCAuthTest COMMAND ghost_ipc_test)
