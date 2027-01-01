#pragma once
#include <cstdint>
#include <string>
#include <string_view>

#include "core/types.h"

namespace ghost {

enum class DownloadState : uint8_t { Active, Paused, Done, Cancelled, Failed };
std::string_view DownloadStateName(DownloadState s);

struct Download {
    uint32_t id = 0;   // for the toolbar page, unique while the browser runs
    int64_t row = 0;   // in the store; 0 for private tabs, which are never stored
    SecurityMode mode = SecurityMode::Normal;
    DownloadState state = DownloadState::Active;
    std::string url;
    std::string path;
    int64_t received = 0;
    int64_t total = 0;  // 0 when unknown
    int64_t started = 0;
};

inline bool InProgress(const Download& d) { return d.state == DownloadState::Active || d.state == DownloadState::Paused; }

// Last part of a Windows or POSIX path.
std::string_view FileNameOf(std::string_view path);
// True for file types that can run programs or change the system when opened.
bool IsRiskyFile(std::string_view path);

}  // namespace ghost
