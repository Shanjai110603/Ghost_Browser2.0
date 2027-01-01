#include <windows.h>
#include <shellapi.h>

#include <filesystem>
#include <optional>
#include <string>

#include "app/browser_window.h"
#include "app/self_test.h"
#include "app/win_util.h"
#include "core/url.h"

using namespace ghost::app;
namespace fs = std::filesystem;

namespace {

constexpr DWORD kMinimumBuild = 19044;  // Windows 10 21H2
constexpr wchar_t kMutex[] = L"Local\\GhostBrowser-7f0c2c5e";

int Fail(const wchar_t* text) {
    MessageBoxW(nullptr, text, L"Ghost Browser", MB_OK | MB_ICONERROR);
    return 2;
}

// Hands the address to the browser that is already running.
bool SendToRunningInstance(const std::string& url) {
    const HWND window = FindWindowW(kWindowClass, nullptr);
    if (!window) return false;
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    AllowSetForegroundWindow(process);
    COPYDATASTRUCT data{};
    data.dwData = kOpenUrlMessage;
    data.cbData = static_cast<DWORD>(url.size());
    data.lpData = const_cast<char*>(url.data());
    DWORD_PTR accepted = 0;
    SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_NORMAL, 8000, &accepted);
    return accepted != 0;
}

int MessageLoop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

int RunSelfTest(HINSTANCE instance, int show) {
    std::error_code ec;
    const auto report = fs::current_path(ec) / L"selftest-report.txt";
    const auto folder = fs::temp_directory_path(ec) / (L"GhostBrowserSelfTest-" + RandomName());
    fs::create_directories(folder, ec);
    if (ec) return Fail(L"The self test could not create its temporary folder.");
    SetDataFolder(folder);
    int code = 1;
    {
        BrowserWindow window(instance);
        SelfTest test(window, report);
        if (!window.Create(show)) return Fail(L"The browser window could not be created.");
        test.UseDownloadFolder(folder / L"downloads");
        window.Start("", false);
        test.Start();
        MessageLoop();
        code = test.exit_code();
    }
    // The browser processes need a moment to let go of their files.
    for (int i = 0; i < 50; ++i) {
        fs::remove_all(folder, ec);
        if (!ec) break;
        Sleep(100);
    }
    return code;
}

int Run(HINSTANCE instance, int show) {
    std::string url;
    bool self_test = false;
    int count = 0;
    if (LPWSTR* args = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) {
            const auto arg = ToUtf8(args[i]);
            if (arg == "--self-test") self_test = true;
            else if (ghost::url::IsWebUrl(arg)) url = arg;  // anything else is ignored
        }
        LocalFree(args);
    }

    if (WindowsBuild() < kMinimumBuild) return Fail(L"Ghost Browser needs Windows 10 version 21H2 or newer.");
    CoString runtime;
    int order = -1;
    if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, runtime.put())) || runtime.str().empty())
        return Fail(L"The Microsoft Edge WebView2 Runtime is not installed.\n\nInstall it from https://developer.microsoft.com/microsoft-edge/webview2/ and start Ghost Browser again.");
    if (SUCCEEDED(CompareBrowserVersions(runtime.str().c_str(), kMinimumRuntime, &order)) && order < 0)
        return Fail(L"The Microsoft Edge WebView2 Runtime is too old. Run Windows Update and start Ghost Browser again.");

    if (self_test) return RunSelfTest(instance, show);

    if (DataFolder().empty()) return Fail(L"Your local app data folder could not be found.");
    std::error_code ec;
    fs::create_directories(DataFolder(), ec);
    if (ec) return Fail(L"Ghost Browser could not create its data folder.");

    const HANDLE mutex = CreateMutexW(nullptr, FALSE, kMutex);
    if (!mutex) return Fail(L"Ghost Browser could not start.");
    DWORD wait = WaitForSingleObject(mutex, 0);
    if (wait == WAIT_TIMEOUT) {
        if (SendToRunningInstance(url)) return 0;
        // The other instance is starting or closing.
        wait = WaitForSingleObject(mutex, 10000);
        if (wait == WAIT_TIMEOUT) return SendToRunningInstance(url) ? 0 : Fail(L"Ghost Browser is already running but does not respond.");
    }

    int code = 0;
    {
        BrowserWindow window(instance);
        if (!window.Create(show)) return Fail(L"The browser window could not be created.");
        window.Start(url, true);
        code = MessageLoop();
    }
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return code;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    // Load DLLs only from Windows itself, never from the download folder.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetDllDirectoryW(L"");
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 2;
    const int code = Run(instance, show);
    CoUninitialize();
    return code;
}
