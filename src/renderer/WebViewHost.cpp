#include "WebViewHost.h"
#include "JSInjector.h"
#include <spdlog/spdlog.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <WebView2EnvironmentOptions.h>
#include <chrono>
#include <thread>
#include <atomic>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")

namespace ghost {
namespace renderer {

// Thread-local pointer to active WebViewHost for Timer callbacks
thread_local WebViewHost* g_webview_host = nullptr;

namespace {

void CALLBACK OSRTimerCallback(HWND, UINT, UINT_PTR, DWORD) {
    if (g_webview_host) {
        g_webview_host->CaptureFrame();
    }
}

std::string WideToUtf8(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int size = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 0) return "";
    std::string str(size - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &str[0], size, nullptr, nullptr);
    return str;
}

std::wstring Utf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int size = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (size <= 0) return L"";
    std::wstring wstr(size - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, &wstr[0], size);
    return wstr;
}

} // namespace

WebViewHost::WebViewHost(uint32_t tab_id, ipc::SecurityMode mode, IPCChannel* ipc_channel)
    : tab_id_(tab_id), current_mode_(mode), ipc_channel_(ipc_channel) {
    g_webview_host = this;
    last_frame_time_ = std::chrono::steady_clock::now();
}

WebViewHost::~WebViewHost() {
    if (dummy_hwnd_ && !is_parent_owned_) {
        DestroyWindow(dummy_hwnd_);
    }
    dummy_hwnd_ = nullptr;
    if (g_webview_host == this) {
        g_webview_host = nullptr;
    }
}

void WebViewHost::WaitWithMessagePump(HANDLE event_handle, DWORD timeout_ms) {
    auto start = std::chrono::steady_clock::now();
    while (true) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= timeout_ms) {
            break;
        }
        DWORD remaining = static_cast<DWORD>(timeout_ms - elapsed);
        DWORD wait_res = MsgWaitForMultipleObjects(1, &event_handle, FALSE, remaining, QS_ALLINPUT);
        if (wait_res == WAIT_OBJECT_0) {
            break; // Event signaled
        } else if (wait_res == WAIT_OBJECT_0 + 1) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        } else {
            break; // Timeout or error
        }
    }
}

bool WebViewHost::Initialize(uint32_t tab_id, ipc::SecurityMode mode,
                              const std::wstring& user_data_folder, HWND parent_hwnd) {
    // Step 1: Create WebView2 environment with options
    auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();

    options->put_AdditionalBrowserArguments(
        L"--enable-features=EncryptedClientHello,EncryptedClientHelloSNI"
        L" --disable-webrtc"
        L" --disable-background-networking"
        L" --disable-client-side-phishing-detection"
        L" --disable-default-apps"
        L" --disable-extensions"
        L" --disable-hang-monitor"
        L" --disable-popup-blocking"
        L" --disable-prompt-on-repost"
        L" --disable-sync"
        L" --disable-translate"
        L" --metrics-recording-only"
        L" --no-first-run"
        L" --safebrowsing-disable-auto-update"
        L" --password-store=basic"
        L" --use-mock-keychain"
        L" --disable-gpu"
        L" --disable-gpu-compositing"
        L" --no-sandbox"
        L" --enable-logging"
        L" --v=1"
        L" --edge-webview-run-without-package-id"
    );

    // Step 2: CreateCoreWebView2EnvironmentWithOptions (async)
    wil::unique_event env_created(wil::EventOptions::ManualReset);
    wil::com_ptr<ICoreWebView2Environment> environment;

    HRESULT env_hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr,
        user_data_folder.c_str(),
        options.Get(),
        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [&](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
                if (SUCCEEDED(hr)) {
                    environment = env;
                } else {
                    spdlog::error("CreateCoreWebView2EnvironmentWithOptions callback failed: {:#010x}", hr);
                }
                env_created.SetEvent();
                return S_OK;
            }
        ).Get()
    );

    if (FAILED(env_hr)) {
        spdlog::error("CreateCoreWebView2EnvironmentWithOptions call failed: {:#010x}", env_hr);
        return false;
    }

    WaitWithMessagePump(env_created.get(), 10000);

    if (!environment) {
        spdlog::error("WebView2 environment creation failed for tab {}", tab_id);
        return false;
    }

    // Step 3: Get ICoreWebView2Environment3 for composition controller
    wil::com_ptr<ICoreWebView2Environment3> env3;
    HRESULT qi_hr = environment->QueryInterface(IID_PPV_ARGS(&env3));
    if (FAILED(qi_hr)) {
        spdlog::error("QueryInterface for ICoreWebView2Environment3 failed: {:#010x}", qi_hr);
        return false;
    }

    if (parent_hwnd) {
        dummy_hwnd_ = parent_hwnd;
        is_parent_owned_ = true;
    } else {
        is_parent_owned_ = false;
        // Step 3.5: Create dummy parent HWND
        WNDCLASSW wc = {};
        if (!GetClassInfoW(GetModuleHandleW(nullptr), L"GhostDummyWindowClass", &wc)) {
            wc = {};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"GhostDummyWindowClass";
            RegisterClassW(&wc);
        }

        dummy_hwnd_ = CreateWindowExW(
            WS_EX_TOOLWINDOW,
            L"GhostDummyWindowClass",
            L"GhostDummyWindow",
            WS_POPUP,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            nullptr,
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr
        );

        if (!dummy_hwnd_) {
            spdlog::error("Failed to create dummy parent HWND for tab {}", tab_id);
            return false;
        }
    }

    // Step 4: Create composition controller (TRUE windowless OSR)
    wil::com_ptr<ICoreWebView2CompositionController> comp_controller;
    wil::unique_event ctrl_ready(wil::EventOptions::ManualReset);

    HRESULT ctrl_hr = env3->CreateCoreWebView2CompositionController(
        dummy_hwnd_,
        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
            [&](HRESULT hr, ICoreWebView2CompositionController* ctrl) -> HRESULT {
                if (SUCCEEDED(hr)) {
                    comp_controller = ctrl;
                } else {
                    spdlog::error("CreateCoreWebView2CompositionController callback failed: {:#010x}", hr);
                }
                ctrl_ready.SetEvent();
                return S_OK;
            }
        ).Get()
    );

    if (FAILED(ctrl_hr)) {
        spdlog::error("CreateCoreWebView2CompositionController call failed: {:#010x}", ctrl_hr);
        return false;
    }

    WaitWithMessagePump(ctrl_ready.get(), 10000);

    if (!comp_controller) {
        spdlog::error("WebView2 composition controller creation failed for tab {}", tab_id);
        return false;
    }

    // Step 5: Get ICoreWebView2Controller and ICoreWebView2
    wil::com_ptr<ICoreWebView2Controller> controller;
    qi_hr = comp_controller->QueryInterface(IID_PPV_ARGS(&controller));
    if (FAILED(qi_hr)) {
        spdlog::error("QueryInterface for ICoreWebView2Controller failed: {:#010x}", qi_hr);
        return false;
    }

    wil::com_ptr<ICoreWebView2> webview;
    HRESULT web_hr = controller->get_CoreWebView2(&webview);
    if (FAILED(web_hr)) {
        spdlog::error("get_CoreWebView2 failed: {:#010x}", web_hr);
        return false;
    }

    // Step 6: Apply all settings
    ApplyWebViewSettings(webview, mode);

    // Step 7: Register all event handlers
    RegisterNavigationHandlers(webview, tab_id);

    // Step 8: Inject JS fingerprint hooks
    js_injector_.InjectHooks(webview.get(), mode);

    // Step 9: Set initial size
    RECT bounds{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
    controller->put_Bounds(bounds);
    controller->put_IsVisible(TRUE);

    // Step 10: Initialize PixelPipe and send TAB_SHM_INIT
    pixel_pipe_ = PixelPipe::Create(tab_id, width_, height_);
    if (!pixel_pipe_) {
        spdlog::error("Failed to create PixelPipe for tab {}", tab_id);
        return false;
    }
    SendShmInitMessage(tab_id);

    comp_controller_ = comp_controller;
    controller_ = controller;
    webview_ = webview;
    initialized_ = true;

    // Register visual callbacks to trigger redraws
    comp_controller_->add_CursorChanged(
        Microsoft::WRL::Callback<ICoreWebView2CursorChangedEventHandler>(
            [this](ICoreWebView2CompositionController* sender, IUnknown* args) -> HRESULT {
                CaptureFrame();
                return S_OK;
            }
        ).Get(), nullptr
    );

    // Set 60fps timer — nIDEvent must be non-zero for thread-queue timers (nullptr HWND)
    SetTimer(nullptr, 1, 16, OSRTimerCallback);

    return true;
}

void WebViewHost::ApplyWebViewSettings(
        wil::com_ptr<ICoreWebView2> webview, ipc::SecurityMode mode) {

    wil::com_ptr<ICoreWebView2Settings> settings;
    webview->get_Settings(&settings);

    settings->put_IsScriptEnabled(TRUE);
    settings->put_IsWebMessageEnabled(TRUE);
    settings->put_AreDefaultScriptDialogsEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_IsBuiltInErrorPageEnabled(FALSE);

    wil::com_ptr<ICoreWebView2Settings4> settings4;
    if (SUCCEEDED(settings->QueryInterface(IID_PPV_ARGS(&settings4)))) {
        settings4->put_IsPasswordAutosaveEnabled(FALSE);
        settings4->put_IsGeneralAutofillEnabled(FALSE);
    }

    wil::com_ptr<ICoreWebView2Settings3> settings3;
    if (SUCCEEDED(settings->QueryInterface(IID_PPV_ARGS(&settings3)))) {
        settings3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    }

    wil::com_ptr<ICoreWebView2Settings6> settings6;
    if (SUCCEEDED(settings->QueryInterface(IID_PPV_ARGS(&settings6)))) {
        settings6->put_IsPinchZoomEnabled(FALSE);
        settings6->put_IsSwipeNavigationEnabled(FALSE);
    }
}

void WebViewHost::Navigate(const std::wstring& url) {
    if (webview_) {
        webview_->Navigate(url.c_str());
    }
}

void WebViewHost::ScheduleCaptureFrame() {
    // Directly capture — called from NavigationCompleted event handler on UI thread.
    CaptureFrame();
}

void WebViewHost::CaptureFrame() {
    if (!initialized_ || !pixel_pipe_) return;

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        now - last_frame_time_).count();
    if (elapsed < 16) return;  // Cap at 60fps
    last_frame_time_ = now;

    wil::com_ptr<IStream> stream;
    CreateStreamOnHGlobal(nullptr, TRUE, &stream);

    wil::unique_event capture_done(wil::EventOptions::ManualReset);
    HRESULT capture_hr = S_OK;

    webview_->CapturePreview(
        COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG,
        stream.get(),
        Microsoft::WRL::Callback<ICoreWebView2CapturePreviewCompletedHandler>(
            [&](HRESULT hr) -> HRESULT {
                capture_hr = hr;
                capture_done.SetEvent();
                return S_OK;
            }
        ).Get()
    );
    WaitWithMessagePump(capture_done.get(), 1000);

    if (FAILED(capture_hr)) {
        spdlog::warn("CapturePreview failed for tab {}: {:#010x}", tab_id_, capture_hr);
        return;
    }

    std::vector<uint8_t> bgra_pixels = DecodePngStreamToBGRA(stream.get(), width_, height_);
    if (bgra_pixels.empty()) return;

    uint8_t slot = pixel_pipe_->WriteFrame(bgra_pixels.data(), width_, height_, width_ * 4);

    ipc::MsgTabPixelFrame msg{};
    msg.tab_id    = tab_id_;
    msg.frame_seq = frame_sequence_++;
    msg.width     = width_;
    msg.height    = height_;
    msg.stride    = width_ * 4;
    msg.slot      = slot;

    ipc::IPCMessage ipc_msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_PIXEL_FRAME);
    ipc_msg.SetPayload(msg);
    ipc_channel_->Send(ipc_msg);
}

std::vector<uint8_t> WebViewHost::DecodePngStreamToBGRA(
        IStream* stream, uint32_t expected_width, uint32_t expected_height) {

    wil::com_ptr<IWICImagingFactory> wic_factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_factory));
    if (FAILED(hr)) return {};

    LARGE_INTEGER seek_pos{};
    stream->Seek(seek_pos, STREAM_SEEK_SET, nullptr);

    wil::com_ptr<IWICBitmapDecoder> decoder;
    hr = wic_factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
    if (FAILED(hr)) return {};

    wil::com_ptr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, &frame);
    if (FAILED(hr)) return {};

    wil::com_ptr<IWICFormatConverter> converter;
    hr = wic_factory->CreateFormatConverter(&converter);
    if (FAILED(hr)) return {};

    hr = converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA,
                          WICBitmapDitherTypeNone, nullptr, 0.0,
                          WICBitmapPaletteTypeMedianCut);
    if (FAILED(hr)) return {};

    UINT w, h;
    converter->GetSize(&w, &h);

    wil::com_ptr<IWICBitmapSource> final_source = converter;

    if (w != expected_width || h != expected_height) {
        wil::com_ptr<IWICBitmapScaler> scaler;
        hr = wic_factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(hr)) {
            hr = scaler->Initialize(converter.get(), expected_width, expected_height, WICBitmapInterpolationModeLinear);
            if (SUCCEEDED(hr)) {
                final_source = scaler;
            }
        }
    }

    uint32_t stride = expected_width * 4;
    std::vector<uint8_t> pixels(stride * expected_height);
    hr = final_source->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data());
    if (FAILED(hr)) return {};

    return pixels;
}

void WebViewHost::HandleMouseInput(const ipc::MsgTabInputMouse& msg) {
    if (!comp_controller_) return;

    COREWEBVIEW2_MOUSE_EVENT_KIND kind;
    switch (msg.event_type) {
        case WM_MOUSEMOVE:       kind = COREWEBVIEW2_MOUSE_EVENT_KIND_MOVE; break;
        case WM_LBUTTONDOWN:     kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOWN; break;
        case WM_LBUTTONUP:       kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_UP; break;
        case WM_RBUTTONDOWN:     kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_DOWN; break;
        case WM_RBUTTONUP:       kind = COREWEBVIEW2_MOUSE_EVENT_KIND_RIGHT_BUTTON_UP; break;
        case WM_LBUTTONDBLCLK:   kind = COREWEBVIEW2_MOUSE_EVENT_KIND_LEFT_BUTTON_DOUBLE_CLICK; break;
        default: return;
    }

    COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS vkeys = COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE;
    if (msg.flags & MK_LBUTTON) vkeys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_LEFT_BUTTON;
    if (msg.flags & MK_RBUTTON) vkeys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_RIGHT_BUTTON;
    if (msg.flags & MK_CONTROL) vkeys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_CONTROL;
    if (msg.flags & MK_SHIFT)   vkeys |= COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_SHIFT;

    POINT pt{msg.x, msg.y};
    comp_controller_->SendMouseInput(kind, vkeys, 0, pt);
}

void WebViewHost::HandleKeyboardInput(const ipc::MsgTabInputKeyboard& msg) {
    LPARAM lParam = 0;
    lParam |= (msg.flags & 0xFFFF); // Repeat count
    lParam |= (static_cast<LPARAM>(msg.scan_code) & 0xFF) << 16;
    if (msg.flags & KF_EXTENDED) {
        lParam |= (1LL << 24);
    }
    if (msg.flags & KF_UP) {
        lParam |= (1LL << 30);
        lParam |= (1LL << 31);
    }

    PostThreadMessageW(GetCurrentThreadId(), msg.event_type, msg.vk_code, lParam);
}

void WebViewHost::HandleScrollInput(const ipc::MsgTabInputScroll& msg) {
    if (!comp_controller_) return;
    POINT pt{msg.x, msg.y};
    comp_controller_->SendMouseInput(
        COREWEBVIEW2_MOUSE_EVENT_KIND_WHEEL,
        COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE,
        msg.delta_y,  // positive = up, negative = down
        pt
    );
}

void WebViewHost::HandleResize(const ipc::MsgTabResize& msg) {
    width_  = msg.new_width;
    height_ = msg.new_height;

    if (controller_) {
        RECT bounds{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
        controller_->put_Bounds(bounds);
    }
    if (pixel_pipe_) {
        pixel_pipe_->Resize(width_, height_);
        SendShmInitMessage(tab_id_);
    }
}

void WebViewHost::RegisterNavigationHandlers(
        wil::com_ptr<ICoreWebView2> webview, uint32_t tab_id) {

    webview->add_NavigationStarting(
        Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
            [this, tab_id](ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                wil::unique_cotaskmem_string uri;
                args->get_Uri(&uri);
                std::wstring url(uri.get());

                spdlog::debug("Tab {} navigating to: {}", tab_id, WideToUtf8(url));

                ipc::MsgTabNavigateRequest nav_req{};
                nav_req.tab_id = tab_id;
                nav_req.security_mode = static_cast<uint8_t>(current_mode_);
                ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_NAVIGATE_REQUEST);
                msg.SetPayloadWithString(nav_req, WideToUtf8(url));
                ipc_channel_->Send(msg);
                return S_OK;
            }
        ).Get(), nullptr
    );

    webview->add_NavigationCompleted(
        Microsoft::WRL::Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this, tab_id](ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                BOOL success;
                args->get_IsSuccess(&success);

                wil::unique_cotaskmem_string source;
                sender->get_Source(&source);

                ipc::MsgTabNavigateComplete nav_complete{};
                nav_complete.tab_id = tab_id;
                
                wil::com_ptr<ICoreWebView2NavigationCompletedEventArgs2> args2;
                if (SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&args2)))) {
                    int status_code = 0;
                    args2->get_HttpStatusCode(&status_code);
                    nav_complete.http_status = static_cast<uint32_t>(status_code);
                } else {
                    nav_complete.http_status = success ? 200 : 500;
                }

                std::wstring url(source.get());
                bool is_https = (url.substr(0, 8) == L"https://");
                nav_complete.tls_version = is_https ? 2 : 0;
                nav_complete.tls_grade   = is_https ? 3 : 0;
                nav_complete.ech_active  = 0;
                nav_complete.doh_active  = 0;

                ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_NAVIGATE_COMPLETE);
                msg.SetPayloadWithString(nav_complete, WideToUtf8(url));
                ipc_channel_->Send(msg);

                js_injector_.InjectHooks(webview_.get(), current_mode_);

                ScheduleCaptureFrame();
                return S_OK;
            }
        ).Get(), nullptr
    );

    webview->add_PermissionRequested(
        Microsoft::WRL::Callback<ICoreWebView2PermissionRequestedEventHandler>(
            [this, tab_id](ICoreWebView2* sender, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
                args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);

                COREWEBVIEW2_PERMISSION_KIND kind;
                args->get_PermissionKind(&kind);

                ipc::MsgSecurityEvent ev{};
                ev.tab_id   = tab_id;
                ev.severity = static_cast<uint8_t>(ipc::Severity::LOW);
                ev.event_type = 10; // PERMISSION_DENIED
                ev.timestamp = GetCurrentTimestampMs();
                std::string desc = "Permission denied: kind=" + std::to_string(kind);
                
                ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::SECURITY_EVENT);
                msg.SetPayloadWithString(ev, desc);
                ipc_channel_->Send(msg);
                return S_OK;
            }
        ).Get(), nullptr
    );

    wil::com_ptr<ICoreWebView2_4> webview4;
    if (SUCCEEDED(webview->QueryInterface(IID_PPV_ARGS(&webview4)))) {
        webview4->add_DownloadStarting(
            Microsoft::WRL::Callback<ICoreWebView2DownloadStartingEventHandler>(
                [this, tab_id](ICoreWebView2* sender, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
                    args->put_Cancel(TRUE); // Always cancel native download

                    wil::com_ptr<ICoreWebView2DownloadOperation> download;
                    args->get_DownloadOperation(&download);

                    wil::unique_cotaskmem_string uri;
                    download->get_Uri(&uri);
                    wil::unique_cotaskmem_string content_type;
                    download->get_MimeType(&content_type);
                    INT64 total_bytes;
                    download->get_TotalBytesToReceive(&total_bytes);

                    ipc::MsgDownloadIntercept dl{};
                    dl.tab_id        = tab_id;
                    dl.download_id   = GenerateDownloadId();
                    dl.security_mode = static_cast<uint8_t>(current_mode_);
                    dl.expected_size = static_cast<uint32_t>(total_bytes);
                    dl.detected_mime = 0;
                    std::memset(dl.sha256, 0, sizeof(dl.sha256));

                    ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::DOWNLOAD_INTERCEPT);
                    msg.SetPayloadWithString(dl, WideToUtf8(uri.get()));
                    ipc_channel_->Send(msg);
                    return S_OK;
                }
            ).Get(), nullptr
        );
    } else {
        spdlog::warn("Download interception is not supported: ICoreWebView2_4 not found");
    }
}

void WebViewHost::SendShmInitMessage(uint32_t tab_id) {
    ipc::MsgTabShmInit shm_init{};
    shm_init.tab_id         = tab_id;
    shm_init.shm_width      = width_;
    shm_init.shm_height     = height_;
    shm_init.shm_stride     = width_ * 4;
    shm_init.shm_total_bytes = pixel_pipe_->GetTotalBytes();
    shm_init.shm_handle_value = reinterpret_cast<uint64_t>(pixel_pipe_->GetShmHandle());

    ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_SHM_INIT);
    msg.SetPayload(shm_init);

    auto ack = ipc_channel_->SendAndWait(msg, 5000);
    if (!ack) {
        spdlog::error("Tab {} SHM handshake timeout", tab_id);
        return;
    }
    auto payload = ack->GetPayload<ipc::MsgTabShmInitAck>();
    if (!payload || payload->success != 1) {
        spdlog::error("Tab {} SHM handshake rejected or failed", tab_id);
    }
}

uint64_t WebViewHost::GenerateDownloadId() {
    static std::atomic<uint64_t> s_download_id{1};
    return s_download_id.fetch_add(1);
}

uint64_t WebViewHost::GetCurrentTimestampMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

void WebViewHost::ExecuteScript(uint64_t request_id, const std::wstring& script) {
    if (!webview_) return;

    webview_->ExecuteScript(
        script.c_str(),
        Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [this, request_id](HRESULT hr, LPCWSTR resultJson) -> HRESULT {
                ipc::MsgTabExecuteScriptResponse resp{};
                resp.tab_id = tab_id_;
                resp.request_id = request_id;
                resp.success = SUCCEEDED(hr) ? 1 : 0;

                std::string res_str = "";
                if (SUCCEEDED(hr) && resultJson) {
                    res_str = WideToUtf8(resultJson);
                } else {
                    res_str = "Error: " + std::to_string(hr);
                }

                resp.result_length = static_cast<uint32_t>(res_str.size());
                ipc::IPCMessage reply = ipc::IPCMessage::Create(ipc::MessageType::TAB_EXECUTE_SCRIPT_RESPONSE);
                reply.SetPayloadWithString(resp, res_str);
                reply.header.sequence_id = request_id; // CRITICAL: Match sequence ID for SendAndWait
                ipc_channel_->Send(reply);
                return S_OK;
            }
        ).Get()
    );
}

} // namespace renderer
} // namespace ghost