// ============================================
// Ghost Browser — Orchestrator Entry Point (Windows)
// ============================================
#include "AppWindow.h"
#include "ProfileManager.h"
#include <spdlog/spdlog.h>
#include <spdlog/sinks/rotating_file_sink.h>

#ifdef GHOST_PLATFORM_WINDOWS
#include <Windows.h>
#include <VersionHelpers.h>

static bool CheckWindowsVersion() {
    // Require Windows 10 21H2 (Build 19044) minimum
    OSVERSIONINFOEXW osvi{};
    osvi.dwOSVersionInfoSize = sizeof(osvi);
    osvi.dwMajorVersion = 10;
    osvi.dwBuildNumber = ghost::security::MIN_WINDOWS_BUILD;

    DWORDLONG mask = 0;
    VER_SET_CONDITION(mask, VER_MAJORVERSION, VER_GREATER_EQUAL);
    VER_SET_CONDITION(mask, VER_BUILDNUMBER, VER_GREATER_EQUAL);

    if (!VerifyVersionInfoW(&osvi, VER_MAJORVERSION | VER_BUILDNUMBER, mask)) {
        MessageBoxW(nullptr,
            L"Ghost Browser requires Windows 10 21H2 (Build 19044) or later.\n\n"
            L"Please update your operating system to use Ghost Browser.",
            L"Ghost Browser — Unsupported Windows Version",
            MB_OK | MB_ICONERROR);
        return false;
    }
    return true;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/,
                   LPSTR /*lpCmdLine*/, int nCmdShow)
{
    // 1. Windows version check
    if (!CheckWindowsVersion()) {
        return 1;
    }

    // 2. Single-instance enforcement
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"GhostBrowser-SingleInstance-Mutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // Find existing window and bring to front
        HWND existing = FindWindowW(L"GhostBrowserMainWindow", nullptr);
        if (existing) {
            SetForegroundWindow(existing);
            if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
        }
        CloseHandle(hMutex);
        return 0;
    }

    // 3. Initialize logging
    try {
        // TODO: Use %APPDATA%\GhostBrowser\logs\ path
        auto logger = spdlog::rotating_logger_mt("ghost", "ghost_browser.log",
                                                  1024 * 1024 * 5, 3);
#ifdef _DEBUG
        spdlog::set_level(spdlog::level::debug);
#else
        spdlog::set_level(spdlog::level::warn);
#endif
        spdlog::set_default_logger(logger);
    } catch (const spdlog::spdlog_ex& ex) {
        // Continue without file logging if it fails
        (void)ex;
    }

    spdlog::info("Ghost Browser starting — version {}.{}.{}",
                 1, 0, 0); // TODO: use project version

    // 4. Initialize Profile Manager
    // TODO: ghost::orchestrator::ProfileManager::Initialize();

    // 5. Create and show main window
    ghost::orchestrator::AppWindow window(hInstance, nCmdShow);
    if (!window.Create()) {
        spdlog::critical("Failed to create main app window");
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }
    window.Show();

    // 6. Message loop
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // 7. Cleanup
    spdlog::info("Ghost Browser shutting down");
    // TODO: Signal all child processes to shut down
    // TODO: Wait 3 seconds, then force kill remaining children

    if (hMutex) CloseHandle(hMutex);
    return static_cast<int>(msg.wParam);
}

#else
// Linux/macOS entry point
int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    // TODO: GTK4 / Cocoa entry point
    spdlog::info("Ghost Browser starting (non-Windows platform)");
    return 0;
}
#endif
