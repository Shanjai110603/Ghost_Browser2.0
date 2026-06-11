#include "SandboxFactory.h"
#include "AppContainerWin.h"
#include <spdlog/spdlog.h>

namespace ghost::isolation {

uint32_t SandboxFactory::SpawnIsolatedRenderer(
    uint32_t tab_id,
    ipc::SecurityMode mode,
    const std::string& channel_name,
    const ipc::SessionToken& token,
    HWND parent_hwnd)
{
#ifdef GHOST_PLATFORM_WINDOWS
    auto result = AppContainerWin::SpawnIsolatedRenderer(
        tab_id, mode, channel_name, token, parent_hwnd);
    return result.success ? result.pid : 0;
#elif defined(GHOST_PLATFORM_LINUX)
    // Phase 7: NamespaceSandboxLinux::SpawnIsolatedRenderer(...)
    (void)tab_id; (void)mode; (void)channel_name; (void)token; (void)parent_hwnd;
    spdlog::warn("SandboxFactory: Linux namespace sandbox not yet implemented");
    return 0;
#elif defined(GHOST_PLATFORM_MACOS)
    // Future: SeatbeltMac::SpawnIsolatedRenderer(...)
    (void)tab_id; (void)mode; (void)channel_name; (void)token; (void)parent_hwnd;
    spdlog::warn("SandboxFactory: macOS Seatbelt sandbox not yet implemented");
    return 0;
#endif
}

void SandboxFactory::CleanupSandbox(
    const std::wstring& profile_name,
    const std::wstring& udf_path)
{
#ifdef GHOST_PLATFORM_WINDOWS
    AppContainerWin::Cleanup(profile_name, udf_path);
#else
    (void)profile_name; (void)udf_path;
#endif
}

} // namespace ghost::isolation