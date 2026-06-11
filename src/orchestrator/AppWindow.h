// ============================================
// Ghost Browser — App Window Header
// Win32 + Direct2D main window
// ============================================
#pragma once

#include <string>
#include <memory>
#include <cstdint>
#include "../../security_constants.h"
#include "src/ipc/MessageTypes.h"
#include "src/ipc/IPCChannel.h"
#include "src/renderer/PixelPipe.h"

#ifdef GHOST_PLATFORM_WINDOWS
#include <Windows.h>
#include <d2d1.h>
#include <dwrite.h>
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#endif

// Custom windows messages
#define WM_RENDERER_MESSAGE (WM_USER + 1)

namespace ghost {
namespace orchestrator {

class TabManager;
class IPCBroker;
class ShieldController;

class AppWindow {
public:
#ifdef GHOST_PLATFORM_WINDOWS
    AppWindow(HINSTANCE hInstance, int nCmdShow);
#else
    AppWindow();
#endif
    ~AppWindow();

    bool Create();
    void Show();
    void Close();

    // Window dimensions at 96 DPI (scaled dynamically)
    static constexpr int TITLE_BAR_HEIGHT = 32;
    static constexpr int TAB_BAR_HEIGHT   = 40;
    static constexpr int NAV_BAR_HEIGHT   = 48;
    static constexpr int STATUS_BAR_HEIGHT = 20;
    static constexpr int AI_SIDEBAR_WIDTH = 320;

#ifdef GHOST_PLATFORM_WINDOWS
    HWND GetHWND() const { return hwnd_; }
    HWND GetContentHWND() const { return content_hwnd_; }
    
    bool InitializeDirect2D();
    void HandleShmInit(const ipc::MsgTabShmInit& msg, uint32_t renderer_pid);
    void HandlePixelFrame(const ipc::MsgTabPixelFrame& msg);
    void QueuePixelFrame(const ipc::MsgTabPixelFrame& frame);
    void PaintContentArea();
    void HandleRendererMessage(uint32_t tab_id, const ipc::IPCMessage& msg);
#endif

private:
#ifdef GHOST_PLATFORM_WINDOWS
    // Win32 Window Handles
    HINSTANCE hinstance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND content_hwnd_ = nullptr;
    int cmd_show_ = 0;

    // Direct2D resources
    ID2D1Factory* d2d_factory_ = nullptr;
    ID2D1HwndRenderTarget* ui_render_target_ = nullptr;      // For browser UI elements
    ID2D1HwndRenderTarget* render_target_ = nullptr;         // For web content pane (content_hwnd_)
    IDWriteFactory* dwrite_factory_ = nullptr;

    // Web content bitmap streaming
    ID2D1Bitmap* web_content_bitmap_ = nullptr;
    D2D1_SIZE_U web_content_bitmap_size_{0, 0};
    uint32_t active_tab_id_ = 0;

    // DPI scaling
    float dpi_scale_ = 1.0f;

    // Window procedures
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ContentWndProcStatic(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT ContentWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    // Drawing
    void OnPaint();
    void DrawTitleBar();
    void DrawTabBar();
    void DrawNavBar();
    void DrawStatusBar();
    void DrawAISidebar();

    // Direct2D helpers
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    int DpiScale(int value) const { return static_cast<int>(value * dpi_scale_); }

    // Keyboard shortcut handling
    void HandleKeyboardShortcut(WPARAM wParam, bool ctrl, bool shift);
    
    // Layout child window
    void ResizeContentWindow();
    void SendShmInitAck(uint32_t tab_id, bool success);
#endif

    // Cross-platform components
    std::unique_ptr<TabManager> tab_manager_;
    std::unique_ptr<IPCBroker> ipc_broker_;
    std::unique_ptr<ShieldController> shield_controller_;

    // UI state
    bool ai_sidebar_visible_ = false;
};

} // namespace orchestrator
} // namespace ghost
