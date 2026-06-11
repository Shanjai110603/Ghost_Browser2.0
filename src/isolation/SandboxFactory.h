#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <string>
#include "src/ipc/MessageTypes.h"

namespace ghost::isolation {

class SandboxFactory {
public:
    static uint32_t SpawnIsolatedRenderer(
        uint32_t tab_id,
        ipc::SecurityMode mode,
        const std::string& channel_name,
        const ipc::SessionToken& token,
        HWND parent_hwnd = nullptr
    );

    static void CleanupSandbox(
        const std::wstring& profile_name,
        const std::wstring& udf_path
    );
};

} // namespace ghost::isolation