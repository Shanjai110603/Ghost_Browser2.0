#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wrl.h>
#include <WebView2.h>
#include "src/ipc/MessageTypes.h"
#include <string>
#include <array>

namespace ghost::renderer {

class JSInjector {
public:
    JSInjector() = default;

    // Called once after WebView2 is initialized for a tab.
    // Registers the hook script via AddScriptToExecuteOnDocumentCreated.
    // This fires BEFORE any page JavaScript for every navigation in this WebView.
    // Returns true on success.
    bool InjectHooks(ICoreWebView2* webview, ipc::SecurityMode mode);

    // Returns the complete JS hook script for the given mode,
    // with GHOST_MODE and GHOST_SEED injected as constants.
    // Exposed for testing.
    std::string BuildHookScript(ipc::SecurityMode mode, uint32_t seed);

private:
    // Generate a cryptographically random 32-bit seed for canvas noise.
    // Each tab gets a unique seed so noise patterns differ between tabs.
    // The same seed is used for all frames within one tab session.
    static uint32_t GenerateSeed();

    // The raw JSHooks.js content embedded as a C++ string literal.
    // This is the complete script from the master specification.
    static const char* kJsHooksSource;

    // Track injection IDs so we can remove hooks if mode changes.
    std::wstring injection_id_;
    bool injected_ = false;
};

} // namespace ghost::renderer