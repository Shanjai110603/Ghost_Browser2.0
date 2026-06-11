#include "JSInjector.h"
#include <bcrypt.h>
#include <spdlog/spdlog.h>
#include <wil/com.h>
#include <chrono>

#pragma comment(lib, "bcrypt.lib")

namespace ghost::renderer {

namespace {

void WaitWithMessagePump(HANDLE event_handle, DWORD timeout_ms) {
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

std::string WideToUtf8(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int size = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (size <= 0) return "";
    std::string str(size - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &str[0], size, nullptr, nullptr);
    return str;
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// EMBEDDED JS HOOKS SOURCE
// The full JSHooks.js from the master specification, embedded verbatim.
// Do NOT minify or modify. The GHOST_MODE and GHOST_SEED constants are
// prepended by BuildHookScript — they are NOT in this string.
// ─────────────────────────────────────────────────────────────────────────────
const char* JSInjector::kJsHooksSource = R"ghost_js(
(function() {
  'use strict';

  // ─── SEEDED PRNG (xorshift32) ─────────────────────────────
  let _seed = GHOST_SEED;
  function seededRand() {
    _seed ^= _seed << 13;
    _seed ^= _seed >> 17;
    _seed ^= _seed << 5;
    return (_seed >>> 0) / 0xFFFFFFFF;
  }

  // ─── 1. CANVAS FINGERPRINT NOISE ─────────────────────────
  const _origToDataURL    = HTMLCanvasElement.prototype.toDataURL;
  const _origToBlob       = HTMLCanvasElement.prototype.toBlob;
  const _origGetImageData = CanvasRenderingContext2D.prototype.getImageData;

  function addCanvasNoise(imageData) {
    const d = imageData.data;
    for (let i = 0; i < d.length; i += 4) {
      if (seededRand() < 0.005) {
        const ch = Math.floor(seededRand() * 3);
        d[i + ch] = Math.max(0, Math.min(255, d[i + ch] + (seededRand() < 0.5 ? 1 : -1)));
      }
    }
    return imageData;
  }

  Object.defineProperty(HTMLCanvasElement.prototype, 'toDataURL', {
    value: function(...args) {
      const ctx = this.getContext('2d');
      if (ctx) { const img = ctx.getImageData(0,0,this.width,this.height); addCanvasNoise(img); ctx.putImageData(img,0,0); }
      return _origToDataURL.apply(this, args);
    }, configurable: false, writable: false
  });

  Object.defineProperty(HTMLCanvasElement.prototype, 'toBlob', {
    value: function(cb, ...args) {
      const ctx = this.getContext('2d');
      if (ctx) { const img = ctx.getImageData(0,0,this.width,this.height); addCanvasNoise(img); ctx.putImageData(img,0,0); }
      return _origToBlob.call(this, cb, ...args);
    }, configurable: false, writable: false
  });

  Object.defineProperty(CanvasRenderingContext2D.prototype, 'getImageData', {
    value: function(...args) { return addCanvasNoise(_origGetImageData.apply(this, args)); },
    configurable: false, writable: false
  });

  // ─── 2. WEBGL PARAMETER NORMALIZATION ─────────────────────
  const WEBGL_OVERRIDES = {
    0x1F00: 'Intel Inc.',
    0x1F01: 'ANGLE (Intel, Intel(R) UHD Graphics 630 Direct3D11 vs_5_0 ps_5_0)',
    0x1F02: 'WebGL 1.0 (OpenGL ES 2.0 Chromium)',
    0x8B8C: 'WebGL GLSL ES 1.0 (OpenGL ES GLSL ES 1.0 Chromium)',
  };
  function patchWebGL(proto) {
    const _orig = proto.getParameter;
    Object.defineProperty(proto, 'getParameter', {
      value: function(p) { return WEBGL_OVERRIDES[p] !== undefined ? WEBGL_OVERRIDES[p] : _orig.call(this, p); },
      configurable: false, writable: false
    });
  }
  if (window.WebGLRenderingContext)  patchWebGL(WebGLRenderingContext.prototype);
  if (window.WebGL2RenderingContext) patchWebGL(WebGL2RenderingContext.prototype);

  // ─── 3. AUDIOCONTEXT FINGERPRINT NOISE ───────────────────
  if (window.AudioBuffer) {
    const _origGCD = AudioBuffer.prototype.getChannelData;
    Object.defineProperty(AudioBuffer.prototype, 'getChannelData', {
      value: function(ch) {
        const d = _origGCD.call(this, ch);
        for (let i = 0; i < d.length; i++) d[i] += (seededRand() - 0.5) * 0.0001;
        return d;
      }, configurable: false, writable: false
    });
  }

  // ─── 4. FONT ENUMERATION BLOCK ────────────────────────────
  const BASELINE_FONTS = new Set([
    'Arial','Arial Black','Comic Sans MS','Courier New','Georgia',
    'Impact','Lucida Console','Lucida Sans Unicode','Palatino Linotype',
    'Tahoma','Times New Roman','Trebuchet MS','Verdana','Segoe UI',
    'Calibri','Cambria','Consolas','Helvetica','Roboto','Open Sans'
  ]);
  const _origFontCheck = FontFaceSet.prototype.check;
  Object.defineProperty(FontFaceSet.prototype, 'check', {
    value: function(font) {
      const m = (font||'').match(/["']([^"']+)["']/);
      return m ? BASELINE_FONTS.has(m[1]) : false;
    }, configurable: false, writable: false
  });

  // ─── 5. NAVIGATOR OVERRIDES ───────────────────────────────
  const NAV = { hardwareConcurrency: 4, deviceMemory: 8, platform: 'Win32',
                languages: Object.freeze(['en-US','en']),
                plugins: Object.freeze({length:0, item:()=>null, namedItem:()=>null}) };
  for (const [k,v] of Object.entries(NAV))
    Object.defineProperty(navigator, k, { get: ()=>v, configurable: false });

  // ─── 6. SCREEN NORMALIZATION ──────────────────────────────
  Object.defineProperty(screen, 'colorDepth', { get: ()=>24, configurable: false });
  Object.defineProperty(screen, 'pixelDepth',  { get: ()=>24, configurable: false });

  // ═══════════════════════════════════════════════════════════
  // ISOLATED + TOR MODE ONLY  (GHOST_MODE >= 2)
  // ═══════════════════════════════════════════════════════════
  if (GHOST_MODE >= 2) {

    // ─── 7. PERFORMANCE.NOW() PRECISION ──────────────────────
    const _origNow = Performance.prototype.now;
    Object.defineProperty(Performance.prototype, 'now', {
      value: function() { return Math.floor(_origNow.call(this) / 100) * 100; },
      configurable: false, writable: false
    });

    // ─── 8. DATE PRECISION ───────────────────────────────────
    const _origDN = Date.now;
    Object.defineProperty(Date, 'now', {
      value: function() { return Math.floor(_origDN() / 1000) * 1000; },
      configurable: false, writable: false
    });

    // ─── 9. WEBRTC COMPLETE DISABLE ──────────────────────────
    ['RTCPeerConnection','webkitRTCPeerConnection','mozRTCPeerConnection',
     'RTCDataChannel','RTCSessionDescription','RTCIceCandidate'].forEach(cls => {
      if (window[cls]) Object.defineProperty(window, cls, {value:undefined, configurable:false});
    });
    Object.defineProperty(navigator, 'mediaDevices',  { get: ()=>undefined, configurable: false });
    Object.defineProperty(navigator, 'getUserMedia',  { value: undefined,   configurable: false });

    // ─── 10. BATTERY API BLOCK ───────────────────────────────
    Object.defineProperty(navigator, 'getBattery', {
      value: ()=>Promise.reject(new Error('Not available')), configurable:false, writable:false
    });

    // ─── 11. NETWORK INFORMATION BLOCK ───────────────────────
    ['connection','mozConnection','webkitConnection'].forEach(k =>
      Object.defineProperty(navigator, k, { get: ()=>undefined, configurable: false })
    );

    // ─── 12. SPEECH API BLOCK ────────────────────────────────
    Object.defineProperty(window,    'SpeechSynthesis',  { value: undefined, configurable: false });
    Object.defineProperty(navigator, 'speechSynthesis',  { get: ()=>undefined, configurable: false });

    // ─── 13. VIRTUAL CLIPBOARD BRIDGE ────────────────────────
    if (navigator.clipboard && navigator.clipboard.writeText) {
      Object.defineProperty(navigator.clipboard, 'writeText', {
        value: async function(text) {
          try { window.chrome.webview.postMessage({type:'CLIPBOARD_WRITE', data: btoa(unescape(encodeURIComponent(text)))}); }
          catch(e) {}
          return Promise.resolve();
        }, configurable: false, writable: false
      });
    }

  } // end GHOST_MODE >= 2

})();
)ghost_js";

// ─────────────────────────────────────────────────────────────────────────────

uint32_t JSInjector::GenerateSeed() {
    uint32_t seed = 0;
    NTSTATUS status = BCryptGenRandom(
        nullptr,
        reinterpret_cast<PUCHAR>(&seed),
        sizeof(seed),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG
    );
    if (!BCRYPT_SUCCESS(status)) {
        spdlog::critical("JSInjector: BCryptGenRandom failed: {:#010x}", status);
        std::terminate();
    }
    return seed == 0 ? 1 : seed;  // xorshift32 breaks on seed=0
}

std::string JSInjector::BuildHookScript(ipc::SecurityMode mode, uint32_t seed) {
    // Prepend the two compile-time constants that the JS body references.
    std::string preamble =
        "const GHOST_MODE = " + std::to_string(static_cast<int>(mode)) + ";\n"
        "const GHOST_SEED = " + std::to_string(seed) + ";\n";

    return preamble + std::string(kJsHooksSource);
}

bool JSInjector::InjectHooks(ICoreWebView2* webview, ipc::SecurityMode mode) {
    if (!webview) {
        spdlog::error("JSInjector::InjectHooks called with null webview");
        return false;
    }

    // If already injected (e.g., mode change on same tab), remove old script first
    if (injected_ && !injection_id_.empty()) {
        webview->RemoveScriptToExecuteOnDocumentCreated(injection_id_.c_str());
        injection_id_.clear();
        injected_ = false;
    }

    uint32_t seed = GenerateSeed();
    std::string script = BuildHookScript(mode, seed);

    // Convert to wide string for WebView2 API
    int wide_len = MultiByteToWideChar(CP_UTF8, 0,
                                        script.c_str(),
                                        static_cast<int>(script.size()),
                                        nullptr, 0);
    std::wstring wide_script(wide_len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0,
                         script.c_str(),
                         static_cast<int>(script.size()),
                         wide_script.data(), wide_len);

    wil::unique_event inject_done(wil::EventOptions::ManualReset);
    bool inject_success = false;

    HRESULT hr = webview->AddScriptToExecuteOnDocumentCreated(
        wide_script.c_str(),
        Microsoft::WRL::Callback<
            ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
            [&](HRESULT result, LPCWSTR id) -> HRESULT {
                if (SUCCEEDED(result) && id) {
                    injection_id_ = id;
                    inject_success = true;
                } else {
                    spdlog::error("AddScriptToExecuteOnDocumentCreated failed: {:#010x}", result);
                }
                inject_done.SetEvent();
                return S_OK;
            }
        ).Get()
    );

    if (FAILED(hr)) {
        spdlog::error("JSInjector: AddScriptToExecuteOnDocumentCreated HRESULT: {:#010x}", hr);
        return false;
    }

    // Wait for the async callback (pump messages while waiting)
    WaitWithMessagePump(inject_done.get(), 5000);

    if (inject_success) {
        spdlog::info("JSInjector: hooks injected, id={}, mode={}, seed={}",
                      WideToUtf8(injection_id_),
                      static_cast<int>(mode), seed);
        injected_ = true;
    }

    return inject_success;
}

} // namespace ghost::renderer