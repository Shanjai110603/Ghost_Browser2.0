#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <string>
#include <memory>
#include <chrono>
#include <wrl.h>
#include <wil/com.h>
#include <wil/resource.h>
#include <WebView2.h>
#include "src/ipc/MessageTypes.h"
#include "src/ipc/IPCChannel.h"
#include "PixelPipe.h"
#include "JSInjector.h"

namespace ghost {
namespace renderer {

class WebViewHost {
public:
    WebViewHost(uint32_t tab_id, ipc::SecurityMode mode, IPCChannel* ipc_channel);
    ~WebViewHost();

    bool Initialize(uint32_t tab_id, ipc::SecurityMode mode, const std::wstring& user_data_folder, HWND parent_hwnd = nullptr);
    void Navigate(const std::wstring& url);
    void CaptureFrame();

    void HandleMouseInput(const ipc::MsgTabInputMouse& msg);
    void HandleKeyboardInput(const ipc::MsgTabInputKeyboard& msg);
    void HandleScrollInput(const ipc::MsgTabInputScroll& msg);
    void HandleResize(const ipc::MsgTabResize& msg);
    void ExecuteScript(uint64_t request_id, const std::wstring& script);

    uint32_t GetTabId() const { return tab_id_; }

    WebViewHost(const WebViewHost&) = delete;
    WebViewHost& operator=(const WebViewHost&) = delete;

private:
    void ApplyWebViewSettings(wil::com_ptr<ICoreWebView2> webview, ipc::SecurityMode mode);
    void RegisterNavigationHandlers(wil::com_ptr<ICoreWebView2> webview, uint32_t tab_id);
    void SendShmInitMessage(uint32_t tab_id);
    void ScheduleCaptureFrame();
    
    // Internal Win32 message pump wait helper
    static void WaitWithMessagePump(HANDLE event_handle, DWORD timeout_ms);
    std::vector<uint8_t> DecodePngStreamToBGRA(IStream* stream, uint32_t expected_width, uint32_t expected_height);
    uint64_t GenerateDownloadId();
    uint64_t GetCurrentTimestampMs();

    uint32_t tab_id_ = 0;
    ipc::SecurityMode current_mode_ = ipc::SecurityMode::NORMAL;
    IPCChannel* ipc_channel_ = nullptr;

    bool initialized_ = false;
    uint32_t width_ = 1280;  // Default width
    uint32_t height_ = 800;  // Default height
    uint32_t frame_sequence_ = 0;

    std::chrono::steady_clock::time_point last_frame_time_;

    std::unique_ptr<PixelPipe> pixel_pipe_;
    JSInjector js_injector_;
    wil::com_ptr<ICoreWebView2CompositionController> comp_controller_;
    wil::com_ptr<ICoreWebView2Controller> controller_;
    wil::com_ptr<ICoreWebView2> webview_;
    HWND dummy_hwnd_ = nullptr;
    bool is_parent_owned_ = false;
};

} // namespace renderer
} // namespace ghost