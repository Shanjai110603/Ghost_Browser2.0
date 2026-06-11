add_library(ghost_ai STATIC
    AIRouter.cpp AIRouter.h
    LlamaRunner.cpp LlamaRunner.h
    CloudAPIClient.cpp CloudAPIClient.h
    PIIScrubber.cpp PIIScrubber.h
    PromptSanitizer.cpp PromptSanitizer.h
)
target_include_directories(ghost_ai PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_ai PUBLIC ghost_ipc spdlog::spdlog CURL::libcurl nlohmann_json::nlohmann_json)