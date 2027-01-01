#include "app/web_environment.h"

#include <cstring>
#include <cwchar>
#include <utility>

#include "app/win_util.h"

namespace ghost::app {
namespace {

// Passes the browser arguments and states which runtime is new enough. The
// SDK's own default would refuse every runtime older than the SDK.
class EnvironmentOptions final : public ICoreWebView2EnvironmentOptions {
public:
    EnvironmentOptions(std::wstring arguments, std::wstring language) : arguments_(std::move(arguments)), language_(std::move(language)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (!IsEqualIID(iid, IID_IUnknown) && !IsEqualIID(iid, IID_ICoreWebView2EnvironmentOptions)) return E_NOINTERFACE;
        *out = static_cast<ICoreWebView2EnvironmentOptions*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs_;
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* v) override { return Copy(arguments_.c_str(), v); }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* v) override { return Copy(language_.c_str(), v); }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* v) override { return Copy(kMinimumRuntime, v); }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* v) override {
        if (!v) return E_POINTER;
        *v = FALSE;  // never sign websites in with the Windows account
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return E_NOTIMPL; }

private:
    ~EnvironmentOptions() = default;
    static HRESULT Copy(const wchar_t* text, LPWSTR* out) {
        if (!out) return E_POINTER;
        const size_t bytes = (std::wcslen(text) + 1) * sizeof(wchar_t);
        *out = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
        if (!*out) return E_OUTOFMEMORY;
        std::memcpy(*out, text, bytes);
        return S_OK;
    }
    const std::wstring arguments_, language_;
    std::atomic<ULONG> refs_{1};
};

}  // namespace

WebEnvironment::~WebEnvironment() {
    environment_.reset();
    if (gone_) gone_(folder_);
}

void WebEnvironment::Use(Ready ready) {
    if (environment_) {
        ready(S_OK, environment_.get());
        return;
    }
    waiting_.push_back(std::move(ready));
    if (waiting_.size() > 1) return;  // already being created

    std::error_code ec;
    std::filesystem::create_directories(folder_, ec);
    ComPtr<ICoreWebView2EnvironmentOptions> options;
    *options.put() = new EnvironmentOptions(arguments_, language_);
    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, folder_.c_str(), options.get(),
        GHOST_CALLBACK(ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
                       [self = shared_from_this()](HRESULT result, ICoreWebView2Environment* environment) {
                           self->Finish(result, environment);
                       }));
    if (FAILED(hr)) Finish(hr, nullptr);
}

void WebEnvironment::Finish(HRESULT hr, ICoreWebView2Environment* environment) {
    if (SUCCEEDED(hr) && !environment) hr = E_FAIL;
    if (FAILED(hr)) LogError("WebView2 environment", hr);
    else environment_ = environment;
    auto waiting = std::move(waiting_);
    waiting_.clear();
    for (auto& ready : waiting) ready(hr, environment_.get());
}

void WebEnvironment::CreateController(HWND parent, bool in_private, ControllerReady ready) {
    Use([self = shared_from_this(), parent, in_private, ready = std::move(ready)](HRESULT hr, ICoreWebView2Environment* environment) {
        if (FAILED(hr)) return ready(hr, nullptr);
        const auto env10 = GHOST_QUERY(ICoreWebView2Environment10, environment);
        // Without this interface a private tab would silently use the saved
        // profile, so refuse instead.
        if (!env10) return ready(E_NOINTERFACE, nullptr);
        ComPtr<ICoreWebView2ControllerOptions> options;
        hr = env10->CreateCoreWebView2ControllerOptions(options.put());
        if (SUCCEEDED(hr)) hr = options->put_IsInPrivateModeEnabled(in_private ? TRUE : FALSE);
        if (SUCCEEDED(hr))
            hr = env10->CreateCoreWebView2ControllerWithOptions(
                parent, options.get(),
                GHOST_CALLBACK(ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                               [self, ready](HRESULT result, ICoreWebView2Controller* controller) {
                                   ready(SUCCEEDED(result) && !controller ? E_FAIL : result, controller);
                               }));
        if (FAILED(hr)) ready(hr, nullptr);
    });
}

}  // namespace ghost::app
