#include "app/win_util.h"

#include <bcrypt.h>
#include <shlobj.h>

#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>

namespace ghost::app {
namespace fs = std::filesystem;

std::string ToUtf8(std::wstring_view text) {
    if (text.empty()) return {};
    const int in = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), in, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), in, out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring ToWide(std::string_view text) {
    if (text.empty()) return {};
    const int in = static_cast<int>(text.size());
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), in, nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), in, out.data(), size);
    return out;
}

std::string Base64(const std::vector<unsigned char>& data) {
    static constexpr char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        const size_t left = data.size() - i;
        const unsigned v = (static_cast<unsigned>(data[i]) << 16) | (left > 1 ? static_cast<unsigned>(data[i + 1]) << 8 : 0u) |
                           (left > 2 ? static_cast<unsigned>(data[i + 2]) : 0u);
        out.push_back(kChars[v >> 18]);
        out.push_back(kChars[(v >> 12) & 63]);
        out.push_back(left > 1 ? kChars[(v >> 6) & 63] : '=');
        out.push_back(left > 2 ? kChars[v & 63] : '=');
    }
    return out;
}

std::wstring RandomName() {
    unsigned char bytes[16];
    if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) std::terminate();
    std::wstring out;
    for (unsigned char b : bytes) {
        out.push_back(L"0123456789abcdef"[b >> 4]);
        out.push_back(L"0123456789abcdef"[b & 15]);
    }
    return out;
}

static fs::path& DataFolderSlot() {
    static fs::path folder = [] {
        PWSTR base = nullptr;
        fs::path out;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) out = fs::path(base) / L"GhostBrowser";
        CoTaskMemFree(base);
        return out;
    }();
    return folder;
}
const fs::path& DataFolder() { return DataFolderSlot(); }
void SetDataFolder(fs::path folder) { DataFolderSlot() = std::move(folder); }

std::string ReadWholeFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool WriteFileAtomically(const fs::path& file, std::string_view content) {
    auto temp = file;
    temp += L".tmp";
    const HANDLE out = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    // On the disk before it replaces the old file, or a power cut could leave
    // neither of them.
    const bool ok = content.size() <= MAXDWORD && WriteFile(out, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) && written == content.size() && FlushFileBuffers(out);
    CloseHandle(out);
    if (!ok) return false;
    return MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

void Log(std::string_view message) {
    if (DataFolder().empty()) return;
    const auto file = DataFolder() / L"errors.log";
    std::error_code ec;
    const bool restart = fs::file_size(file, ec) > 256 * 1024 && !ec;
    std::ofstream out(file, restart ? std::ios::trunc : std::ios::app);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    out << stamp << message << '\n';
}

void LogError(std::string_view what, HRESULT hr) {
    char code[16];
    std::snprintf(code, sizeof(code), "0x%08lx", static_cast<unsigned long>(hr));
    Log(std::string(what) + " failed: " + code);
}

bool SystemUsesDarkMode() {
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
                 RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0;
}

static OSVERSIONINFOW RealVersion() {
    // GetVersionEx and VerifyVersionInfo report old versions to apps without a
    // matching manifest. RtlGetVersion always tells the truth.
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        const FARPROC proc = GetProcAddress(ntdll, "RtlGetVersion");
        if (const auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(proc))) fn(&info);
    }
    return info;
}
DWORD WindowsBuild() { return RealVersion().dwBuildNumber; }
std::string WindowsVersion() {
    const auto v = RealVersion();
    return std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." + std::to_string(v.dwBuildNumber);
}

FolderJanitor::FolderJanitor(fs::path root) : root_(std::move(root)) {}

fs::path FolderJanitor::NewFolder() const { return root_ / RandomName(); }

void FolderJanitor::DeleteLater(const fs::path& folder) { pending_.push_back(folder); }

void FolderJanitor::SweepAll() {
    std::error_code ec;
    for (fs::directory_iterator it(root_, ec), end; !ec && it != end; it.increment(ec)) pending_.push_back(it->path());
}

bool FolderJanitor::Work() {
    std::erase_if(pending_, [](fs::path& folder) {
        std::error_code ec;
        if (!fs::exists(folder, ec)) return !ec;
        // Renaming fails while any process still has a file open inside, so a
        // running browser never loses files under its feet.
        if (folder.extension() != L".delete") {
            auto renamed = folder;
            renamed += L".delete";
            fs::rename(folder, renamed, ec);
            if (ec) return false;
            folder = renamed;
        }
        fs::remove_all(folder, ec);
        return !ec;
    });
    return pending_.empty();
}

void FolderJanitor::WorkUntil(DWORD milliseconds) {
    const ULONGLONG end = GetTickCount64() + milliseconds;
    while (!Work() && GetTickCount64() < end) Sleep(100);
}

}  // namespace ghost::app
