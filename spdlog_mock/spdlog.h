#pragma once
#include <cstdio>
namespace spdlog {
    enum class level { off, info, warn, err, critical, debug, trace };
    inline void set_level(level) {}
    template<typename... Args> inline void info(const char* fmt, const Args&...) { /* printf ignores args for now */ }
    template<typename... Args> inline void debug(const char* fmt, const Args&...) {}
    template<typename... Args> inline void warn(const char* fmt, const Args&...) {}
    template<typename... Args> inline void error(const char* fmt, const Args&...) {}
    template<typename... Args> inline void critical(const char* fmt, const Args&...) {}
    template<typename... Args> inline void trace(const char* fmt, const Args&...) {}
}
