#pragma once
#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "app/browser_window.h"

namespace ghost::app {

// Drives the real browser through a fixed list of checks and writes a report.
// Started with --self-test, on a temporary data folder.
class SelfTest {
public:
    SelfTest(BrowserWindow& window, std::filesystem::path report);
    void Start();
    // Keeps test files out of the user's own Downloads folder.
    void UseDownloadFolder(const std::filesystem::path& folder) {
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        window_.download_folder_ = folder;
    }
    int exit_code() const { return finished_ && failures_ == 0 ? 0 : 1; }

private:
    struct Step {
        const char* name;
        std::function<void()> begin;
        std::function<bool()> passed;
        DWORD timeout_ms = 20000;
        // For "nothing happens" checks: passed() must hold for the whole time.
        bool must_hold = false;
    };
    static void CALLBACK OnTimer(HWND, UINT, UINT_PTR, DWORD);
    void Tick();
    void Record(const Step& step, bool ok, ULONGLONG took);
    void Write(const char* ending);
    void AddSteps();

    TabState* state(TabId id);
    TabId Newest() const;
    void Script(TabId id, const wchar_t* code);
    void ScriptAsUser(TabId id, const wchar_t* code);
    void Type(TabId id, const wchar_t* method, const wchar_t* parameters);
    std::filesystem::path FolderOf(TabId id);
    std::string Describe() const;

    static SelfTest* current_;
    BrowserWindow& window_;
    std::filesystem::path report_;
    std::vector<Step> steps_;
    size_t at_ = 0;
    bool begun_ = false;
    bool finished_ = false;
    int failures_ = 0;
    ULONGLONG started_ = 0;
    std::string lines_;

    TabId first_ = 0, second_ = 0;
    std::filesystem::path isolated_folder_;
    size_t count_ = 0;
    int page_messages_ = 0;
};

}  // namespace ghost::app
