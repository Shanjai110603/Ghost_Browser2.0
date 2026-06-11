add_library(ghost_fingerprint STATIC
    HardwareNormalizer.cpp HardwareNormalizer.h
    TimeDilator.cpp TimeDilator.h
    Letterboxer.cpp Letterboxer.h
    WebRTCKiller.cpp WebRTCKiller.h
)
target_include_directories(ghost_fingerprint PUBLIC ${CMAKE_SOURCE_DIR})
target_link_libraries(ghost_fingerprint PUBLIC spdlog::spdlog)
# Note: JSHooks.js is not compiled, it is loaded at runtime by JSInjector