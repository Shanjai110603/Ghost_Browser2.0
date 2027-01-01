#pragma once
#include <windows.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ghost::app {

std::string ToUtf8(std::wstring_view text);
std::wstring ToWide(std::string_view text);
std::string Base64(const std::vector<unsigned char>& data);
std::wstring RandomName();  // 128 random bits as hex

// %LOCALAPPDATA%\GhostBrowser, or a temporary folder during the self test.
const std::filesystem::path& DataFolder();
void SetDataFolder(std::filesystem::path folder);

std::string ReadWholeFile(const std::filesystem::path& file);
// Writes to a temporary file first, so a crash never leaves half a file.
bool WriteFileAtomically(const std::filesystem::path& file, std::string_view content);

// Small error log. Never pass it URLs, titles or anything the user typed.
void Log(std::string_view message);
void LogError(std::string_view what, HRESULT hr);

bool SystemUsesDarkMode();
std::string WindowsVersion();
DWORD WindowsBuild();

// Deletes folders left by Isolated tabs. A folder can only be removed once its
// browser process is gone, so it is retried.
class FolderJanitor {
public:
    explicit FolderJanitor(std::filesystem::path root);
    std::filesystem::path NewFolder() const;
    void DeleteLater(const std::filesystem::path& folder);
    void SweepAll();            // at start, when no tab can be using one
    bool Work();                // true when nothing is left to delete
    void WorkUntil(DWORD milliseconds);

private:
    std::filesystem::path root_;
    std::vector<std::filesystem::path> pending_;
};

}  // namespace ghost::app
