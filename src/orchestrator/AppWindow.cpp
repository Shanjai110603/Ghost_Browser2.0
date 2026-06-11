// ============================================
// Ghost Browser — App Window Implementation
// Win32 + Direct2D main window
// ============================================
#include "AppWindow.h"
#include "TabManager.h"
#include "IPCBroker.h"
#include "ShieldController.h"
#include <spdlog/spdlog.h>
#include <windowsx.h>
#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")

namespace ghost {
namespace orchestrator {

#ifdef GHOST_PLATFORM_WINDOWS

AppWindow::AppWindow(HINSTANCE hInstance, int nCmdShow)
    : hinstance_(hInstance), cmd_show_(nCmdShow) {
    tab_manager_ = std::make_unique<TabManager>();
    tab_manager_->SetAppWindow(this);
    ipc_broker_ = std::make_unique<IPCBroker>();
    shield_controller_ = std::make_unique<ShieldController>();
}

AppWindow::~AppWindow() {
    DiscardDeviceResources();
    if (d2d_factory_) d2d_factory_->Release();
    if (dwrite_factory_) dwrite_factory_->Release();
}

bool AppWindow::Create() {
    // Initialize Direct2D
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_);
    if (FAILED(hr)) {
        spdlog::critical("Failed to create Direct2D factory: 0x{:08X}", hr);
        return false;
    }

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dwrite_factory_));
    if (FAILED(hr)) {
        spdlog::critical("Failed to create DirectWrite factory: 0x{:08X}", hr);
        return false;
    }

    // Register MainWindow class
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hinstance_;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"GhostBrowserMainWindow";
    wc.cbWndExtra = sizeof(AppWindow*);

    if (!RegisterClassExW(&wc)) {
        spdlog::critical("Failed to register main window class");
        return false;
    }

    // Register ContentPane class
    WNDCLASSEXW wcContent{};
    wcContent.cbSize = sizeof(wcContent);
    wcContent.style = CS_HREDRAW | CS_VREDRAW;
    wcContent.lpfnWndProc = ContentWndProcStatic;
    wcContent.hInstance = hinstance_;
    wcContent.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wcContent.lpszClassName = L"GhostBrowserContentPane";
    wcContent.cbWndExtra = sizeof(AppWindow*);

    if (!RegisterClassExW(&wcContent)) {
        spdlog::critical("Failed to register content window class");
        return false;
    }

    // DPI awareness
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Create main window
    hwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        L"GhostBrowserMainWindow",
        L"Ghost Secure Browser",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        1280, 800,
        nullptr, nullptr, hinstance_, this
    );

    if (!hwnd_) {
        spdlog::critical("Failed to create main window");
        return false;
    }

    // Get DPI scale
    dpi_scale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;

    // Create content window as child
    content_hwnd_ = CreateWindowExW(
        0,
        L"GhostBrowserContentPane",
        nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        0, 0, 800, 600,
        hwnd_, nullptr, hinstance_, this
    );

    if (!content_hwnd_) {
        spdlog::critical("Failed to create content window");
        return false;
    }

    // Initialize D2D for content window
    if (!InitializeDirect2D()) {
        spdlog::critical("Failed to initialize Direct2D for content window");
        return false;
    }

    // Position content window
    ResizeContentWindow();

    spdlog::info("AppWindow created (DPI scale: {:.2f})", dpi_scale_);

    // Create initial tab
    tab_manager_->CreateTab(ipc::SecurityMode::NORMAL, "about:blank");

    return true;
}

void AppWindow::Show() {
    if (hwnd_) {
        ShowWindow(hwnd_, cmd_show_);
        UpdateWindow(hwnd_);
    }
}

void AppWindow::Close() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
    }
}

LRESULT CALLBACK AppWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* self = nullptr;

    if (msg == WM_CREATE) {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, 0, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, 0));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK AppWindow::ContentWndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppWindow* self = nullptr;

    if (msg == WM_CREATE) {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->content_hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->ContentWndProc(hwnd, msg, wParam, lParam);
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT AppWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_PAINT:
        OnPaint();
        return 0;

    case WM_SIZE:
        ResizeContentWindow();
        DiscardDeviceResources();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;

    case WM_DPICHANGED: {
        dpi_scale_ = HIWORD(wParam) / 96.0f;
        auto* rc = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(hwnd_, nullptr,
            rc->left, rc->top,
            rc->right - rc->left, rc->bottom - rc->top,
            SWP_NOZORDER | SWP_NOACTIVATE);
        ResizeContentWindow();
        DiscardDeviceResources();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }

    case WM_KEYDOWN:
        HandleKeyboardShortcut(wParam,
            (GetKeyState(VK_CONTROL) & 0x8000) != 0,
            (GetKeyState(VK_SHIFT) & 0x8000) != 0);
        return 0;

    case WM_RENDERER_MESSAGE: {
        uint32_t tab_id = static_cast<uint32_t>(wParam);
        auto* msg_ptr = reinterpret_cast<ipc::IPCMessage*>(lParam);
        if (msg_ptr) {
            HandleRendererMessage(tab_id, *msg_ptr);
            delete msg_ptr;
        }
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void AppWindow::ResizeContentWindow() {
    if (!hwnd_ || !content_hwnd_) return;
    RECT rc;
    GetClientRect(hwnd_, &rc);

    int top = DpiScale(TITLE_BAR_HEIGHT + TAB_BAR_HEIGHT + NAV_BAR_HEIGHT);
    int bottom = DpiScale(STATUS_BAR_HEIGHT);
    int width = rc.right - rc.left;
    int height = rc.bottom - rc.top - top - bottom;

    if (ai_sidebar_visible_) {
        width -= DpiScale(AI_SIDEBAR_WIDTH);
    }

    if (width > 0 && height > 0) {
        SetWindowPos(content_hwnd_, nullptr, 0, top, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

bool AppWindow::InitializeDirect2D() {
    if (render_target_) return true;

    RECT client_rect;
    GetClientRect(content_hwnd_, &client_rect);
    D2D1_SIZE_U size = D2D1::SizeU(
        client_rect.right - client_rect.left,
        client_rect.bottom - client_rect.top
    );

    HRESULT hr = d2d_factory_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(),
        D2D1::HwndRenderTargetProperties(content_hwnd_, size),
        &render_target_
    );
    if (FAILED(hr)) {
        spdlog::error("Failed to create content HWND render target: {:#010x}", hr);
        return false;
    }
    return true;
}

bool AppWindow::CreateDeviceResources() {
    if (ui_render_target_) return true;

    RECT rc;
    GetClientRect(hwnd_, &rc);

    D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);
    HRESULT hr = d2d_factory_->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(),
        D2D1::HwndRenderTargetProperties(hwnd_, size),
        &ui_render_target_
    );

    return SUCCEEDED(hr);
}

void AppWindow::DiscardDeviceResources() {
    if (ui_render_target_) {
        ui_render_target_->Release();
        ui_render_target_ = nullptr;
    }
    if (render_target_) {
        render_target_->Release();
        render_target_ = nullptr;
    }
    if (web_content_bitmap_) {
        web_content_bitmap_->Release();
        web_content_bitmap_ = nullptr;
    }
}

void AppWindow::OnPaint() {
    if (!CreateDeviceResources()) return;

    ui_render_target_->BeginDraw();
    ui_render_target_->Clear(D2D1::ColorF(0x1a1a2e)); // Dark background

    DrawTitleBar();
    DrawTabBar();
    DrawNavBar();
    DrawStatusBar();
    if (ai_sidebar_visible_) DrawAISidebar();

    HRESULT hr = ui_render_target_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
    }

    ValidateRect(hwnd_, nullptr);
}

void AppWindow::DrawTitleBar() {
    // Basic title bar design
}

void AppWindow::DrawTabBar() {
    // Basic tab bar design
}

void AppWindow::DrawNavBar() {
    // Basic navigation bar design
}

void AppWindow::DrawStatusBar() {
    // Basic status bar design
}

void AppWindow::DrawAISidebar() {
    // Basic AI sidebar design
}

void AppWindow::HandleKeyboardShortcut(WPARAM key, bool ctrl, bool shift) {
    if (ctrl && !shift) {
        switch (key) {
        case 'T': /* New tab */
            tab_manager_->CreateTab(ipc::SecurityMode::NORMAL, "about:blank");
            break;
        case 'W': /* Close current tab */
            tab_manager_->CloseTab(tab_manager_->GetActiveTabId());
            break;
        }
    }
}

// Content area OSR painting & events
void AppWindow::PaintContentArea() {
    PAINTSTRUCT ps;
    BeginPaint(content_hwnd_, &ps);

    if (render_target_) {
        render_target_->BeginDraw();
        render_target_->Clear(D2D1::ColorF(D2D1::ColorF::Black));

        if (web_content_bitmap_) {
            D2D1_SIZE_F bitmap_size = web_content_bitmap_->GetSize();
            D2D1_RECT_F dest_rect = D2D1::RectF(
                0, 0, bitmap_size.width, bitmap_size.height);
            render_target_->DrawBitmap(
                web_content_bitmap_,
                dest_rect,
                1.0f,
                D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
            );
        }

        HRESULT hr = render_target_->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) {
            if (web_content_bitmap_) {
                web_content_bitmap_->Release();
                web_content_bitmap_ = nullptr;
            }
            render_target_->Release();
            render_target_ = nullptr;
            InitializeDirect2D();
        }
    }

    EndPaint(content_hwnd_, &ps);
}

void AppWindow::HandleShmInit(const ipc::MsgTabShmInit& msg, uint32_t renderer_pid) {
    HANDLE renderer_process = OpenProcess(PROCESS_DUP_HANDLE, FALSE, renderer_pid);
    if (!renderer_process) {
        spdlog::error("Cannot open renderer process {} for DuplicateHandle", renderer_pid);
        SendShmInitAck(msg.tab_id, false);
        return;
    }

    HANDLE local_handle = INVALID_HANDLE_VALUE;
    BOOL dup_ok = DuplicateHandle(
        renderer_process,
        reinterpret_cast<HANDLE>(msg.shm_handle_value),
        GetCurrentProcess(),
        &local_handle,
        FILE_MAP_READ,
        FALSE,
        0
    );
    CloseHandle(renderer_process);

    if (!dup_ok || local_handle == INVALID_HANDLE_VALUE) {
        spdlog::error("DuplicateHandle failed for tab {} SHM: {}",
                      msg.tab_id, GetLastError());
        SendShmInitAck(msg.tab_id, false);
        return;
    }

    auto reader = PixelPipeReader::Open(
        local_handle,
        msg.shm_width, msg.shm_height,
        msg.shm_stride, msg.shm_total_bytes
    );
    if (!reader) {
        spdlog::error("PixelPipeReader::Open failed for tab {}", msg.tab_id);
        SendShmInitAck(msg.tab_id, false);
        return;
    }

    tab_manager_->SetPixelReader(msg.tab_id, std::move(reader));

    SendShmInitAck(msg.tab_id, true);
    spdlog::info("Tab {} SHM mapped: {}x{} px ({} bytes)",
                  msg.tab_id, msg.shm_width, msg.shm_height, msg.shm_total_bytes);
}

void AppWindow::SendShmInitAck(uint32_t tab_id, bool success) {
    auto* tab = tab_manager_->GetTab(tab_id);
    if (tab && tab->ipc_channel) {
        ipc::MsgTabShmInitAck ack{};
        ack.tab_id = tab_id;
        ack.success = success ? 1 : 0;
        
        ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_SHM_INIT_ACK);
        msg.SetPayload(ack);
        tab->ipc_channel->Send(msg);
    }
}

void AppWindow::QueuePixelFrame(const ipc::MsgTabPixelFrame& frame) {
    // Dispatched via WM_RENDERER_MESSAGE to UI thread
}

void AppWindow::HandlePixelFrame(const ipc::MsgTabPixelFrame& msg) {
    if (msg.tab_id != tab_manager_->GetActiveTabId()) return;

    auto* tab = tab_manager_->GetTab(msg.tab_id);
    if (!tab || !tab->pixel_reader) return;

    const uint8_t* pixels = tab->pixel_reader->GetSlotPtr(msg.slot);
    if (!pixels) return;

    if (!render_target_) return;

    if (!web_content_bitmap_ ||
        web_content_bitmap_size_.width  != msg.width ||
        web_content_bitmap_size_.height != msg.height) {
        
        if (web_content_bitmap_) {
            web_content_bitmap_->Release();
            web_content_bitmap_ = nullptr;
        }

        D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                              D2D1_ALPHA_MODE_PREMULTIPLIED)
        );
        HRESULT hr = render_target_->CreateBitmap(
            D2D1::SizeU(msg.width, msg.height),
            pixels,
            msg.stride,
            props,
            &web_content_bitmap_
        );
        if (FAILED(hr)) {
            spdlog::error("CreateBitmap failed: {:#010x}", hr);
            return;
        }
        web_content_bitmap_size_ = {msg.width, msg.height};
    } else {
        D2D1_RECT_U update_rect = D2D1::RectU(0, 0, msg.width, msg.height);
        HRESULT hr = web_content_bitmap_->CopyFromMemory(&update_rect, pixels, msg.stride);
        if (FAILED(hr)) {
            spdlog::error("CopyFromMemory failed: {:#010x}", hr);
        }
    }

    InvalidateRect(content_hwnd_, nullptr, FALSE);
}

void AppWindow::HandleRendererMessage(uint32_t tab_id, const ipc::IPCMessage& msg) {
    auto type = static_cast<ipc::MessageType>(msg.header.message_type);
    switch (type) {
        case ipc::MessageType::TAB_SHM_INIT: {
            auto shm_opt = msg.GetPayload<ipc::MsgTabShmInit>();
            if (shm_opt) {
                auto* tab = tab_manager_->GetTab(tab_id);
                if (tab) {
                    HandleShmInit(*shm_opt, tab->renderer_pid);
                } else {
                    spdlog::error("TAB_SHM_INIT received for unknown tab {}", tab_id);
                }
            }
            break;
        }
        case ipc::MessageType::TAB_PIXEL_FRAME: {
            auto frame_opt = msg.GetPayload<ipc::MsgTabPixelFrame>();
            if (frame_opt) {
                HandlePixelFrame(*frame_opt);
            }
            break;
        }
        case ipc::MessageType::TAB_NAVIGATE_COMPLETE: {
            auto nav_complete_opt = msg.GetPayloadWithString<ipc::MsgTabNavigateComplete>();
            if (nav_complete_opt) {
                auto [nav, url] = *nav_complete_opt;
                TLSInfo tls{};
                tls.version = nav.tls_version;
                tls.grade = nav.tls_grade;
                tls.ech_active = (nav.ech_active == 1);
                tls.doh_active = (nav.doh_active == 1);
                tab_manager_->OnNavigateComplete(tab_id, url, tls);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        }
        case ipc::MessageType::TAB_LOAD_PROGRESS: {
            auto prog_opt = msg.GetPayload<ipc::MsgTabLoadProgress>();
            if (prog_opt) {
                tab_manager_->OnLoadProgress(tab_id, prog_opt->progress);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        }
        case ipc::MessageType::TAB_TITLE_UPDATE: {
            auto title_opt = msg.GetPayloadWithString<ipc::MsgTabTitleUpdate>();
            if (title_opt) {
                auto [title_info, title] = *title_opt;
                tab_manager_->OnTitleUpdate(tab_id, title);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        }
        default:
            spdlog::debug("UI received unhandled renderer message {:#x} for tab {}", static_cast<uint32_t>(type), tab_id);
            break;
    }
}

LRESULT AppWindow::ContentWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* tab = tab_manager_->GetActiveTab();
    if (!tab) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
        case WM_PAINT:
            PaintContentArea();
            return 0;

        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP:
        case WM_LBUTTONDBLCLK: {
            ipc::MsgTabInputMouse input{};
            input.tab_id     = tab->tab_id;
            input.event_type = msg;
            input.x = GET_X_LPARAM(lParam);
            input.y = GET_Y_LPARAM(lParam);
            input.flags = static_cast<uint32_t>(wParam);
            
            ipc::IPCMessage ipc_msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_INPUT_MOUSE);
            ipc_msg.SetPayload(input);
            if (tab->ipc_channel) {
                tab->ipc_channel->Send(ipc_msg);
            }
            if (msg == WM_LBUTTONDOWN) {
                SetFocus(hwnd);
                SetCapture(hwnd);
            } else if (msg == WM_LBUTTONUP) {
                ReleaseCapture();
            }
            return 0;
        }
        case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR: {
            ipc::MsgTabInputKeyboard input{};
            input.tab_id     = tab->tab_id;
            input.event_type = msg;
            input.vk_code    = static_cast<uint32_t>(wParam);
            input.scan_code  = (lParam >> 16) & 0xFF;
            input.flags      = static_cast<uint32_t>(lParam >> 16);
            
            ipc::IPCMessage ipc_msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_INPUT_KEYBOARD);
            ipc_msg.SetPayload(input);
            if (tab->ipc_channel) {
                tab->ipc_channel->Send(ipc_msg);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            ipc::MsgTabInputScroll input{};
            input.tab_id  = tab->tab_id;
            input.delta_y = GET_WHEEL_DELTA_WPARAM(wParam);
            input.delta_x = 0;
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            input.x = pt.x;
            input.y = pt.y;
            
            ipc::IPCMessage ipc_msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_INPUT_SCROLL);
            ipc_msg.SetPayload(input);
            if (tab->ipc_channel) {
                tab->ipc_channel->Send(ipc_msg);
            }
            return 0;
        }
        case WM_SIZE: {
            uint32_t w = LOWORD(lParam);
            uint32_t h = HIWORD(lParam);
            if (w > 0 && h > 0) {
                ipc::MsgTabResize resize{tab->tab_id, w, h};
                ipc::IPCMessage ipc_msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_RESIZE);
                ipc_msg.SetPayload(resize);
                if (tab->ipc_channel) {
                    tab->ipc_channel->Send(ipc_msg);
                }
                if (render_target_) {
                    D2D1_SIZE_U new_size{w, h};
                    render_target_->Resize(new_size);
                }
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

#else
// Linux/macOS stubs
AppWindow::AppWindow() = default;
AppWindow::~AppWindow() = default;
bool AppWindow::Create() { return false; }
void AppWindow::Show() {}
void AppWindow::Close() {}
#endif

} // namespace orchestrator
} // namespace ghost
