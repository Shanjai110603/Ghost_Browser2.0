#pragma once
#include <WebView2.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app/com.h"

namespace ghost::app {

// Oldest WebView2 runtime the browser starts on.
inline constexpr wchar_t kMinimumRuntime[] = L"120.0.2210.55";

// One WebView2 environment: a profile folder plus its own browser process.
// Chromium's sandbox stays on; `arguments` must never weaken it.
class WebEnvironment : public std::enable_shared_from_this<WebEnvironment> {
public:
    using Ready = std::function<void(HRESULT, ICoreWebView2Environment*)>;
    using Gone = std::function<void(const std::filesystem::path&)>;

    // `language` is what websites are told; empty for the one Windows uses.
    // `gone` runs when the last user of the environment lets go of it.
    WebEnvironment(std::filesystem::path folder, std::wstring arguments, Gone gone = nullptr, std::wstring language = L"")
        : folder_(std::move(folder)), arguments_(std::move(arguments)), language_(std::move(language)), gone_(std::move(gone)) {}
    ~WebEnvironment();
    WebEnvironment(const WebEnvironment&) = delete;
    WebEnvironment& operator=(const WebEnvironment&) = delete;

    void Use(Ready ready);
    ICoreWebView2Environment* get() const { return environment_.get(); }
    const std::filesystem::path& folder() const { return folder_; }

    using ControllerReady = std::function<void(HRESULT, ICoreWebView2Controller*)>;
    // The caller owns the controller and must Close() it.
    void CreateController(HWND parent, bool in_private, ControllerReady ready);

private:
    void Finish(HRESULT hr, ICoreWebView2Environment* environment);

    std::filesystem::path folder_;
    std::wstring arguments_, language_;
    Gone gone_;
    ComPtr<ICoreWebView2Environment> environment_;
    std::vector<Ready> waiting_;
};

}  // namespace ghost::app
