#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <userenv.h>
#include "../ipc/MessageTypes.h"
#include "../ipc/IPCChannel.h"
#include <string>
#include <filesystem>

namespace ghost::isolation {

struct AppContainerSpawnResult {
    bool     success      = false;
    uint32_t pid          = 0;
    HANDLE   process_handle = INVALID_HANDLE_VALUE;
    std::wstring profile_name;    // needed for DeleteAppContainerProfile on cleanup
    std::wstring udf_path;        // user data folder path to pass to renderer
};

class AppContainerWin {
public:
    // Spawn ghost_renderer.exe inside a zero-capability AppContainer.
    // tab_id: the CSPRNG tab identifier
    // mode: must be ISOLATED or TOR (this function is only called for those modes)
    // channel_name: the IPC named pipe channel to connect to
    // token: the session token the renderer must use
    static AppContainerSpawnResult SpawnIsolatedRenderer(
        uint32_t tab_id,
        ipc::SecurityMode mode,
        const std::string& channel_name,
        const ipc::SessionToken& token,
        HWND parent_hwnd = nullptr
    );

    // Clean up the AppContainer profile after the tab is closed.
    // Must be called after the process has exited (not before).
    static void Cleanup(const std::wstring& profile_name, const std::wstring& udf_path);

private:
    // Pre-create the UDF and grant the AppContainer SID GENERIC_ALL access.
    static bool PrepareUserDataFolder(
        const std::wstring& udf_path,
        PSID app_container_sid
    );

    // Build the command line string for the renderer child.
    static std::wstring BuildCommandLine(
        uint32_t tab_id,
        ipc::SecurityMode mode,
        const std::string& channel_name,
        const ipc::SessionToken& token,
        const std::wstring& udf_path,
        HWND parent_hwnd
    );
};

} // namespace ghost::isolation