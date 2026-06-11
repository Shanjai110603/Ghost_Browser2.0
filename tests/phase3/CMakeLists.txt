add_executable(ghost_renderer_integration_test
    test_renderer_integration.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/PixelPipe.cpp
)

target_include_directories(ghost_renderer_integration_test PRIVATE ${CMAKE_SOURCE_DIR})

target_link_libraries(ghost_renderer_integration_test PRIVATE
    ghost_ipc
    ghost_isolation
    spdlog::spdlog
)

if(GHOST_PLATFORM STREQUAL "WINDOWS")
    target_link_libraries(ghost_renderer_integration_test PRIVATE bcrypt userenv user32)
endif()

add_test(NAME RendererIntegrationTest COMMAND ghost_renderer_integration_test)
