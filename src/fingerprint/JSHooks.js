// ============================================================
// GHOST BROWSER FINGERPRINT COUNTERMEASURES
// Injected at document_start before ANY page script executes.
// Shield mode is injected as a global constant by JSInjector.cpp:
//   const GHOST_MODE = 0; // 0=NORMAL 1=STEALTH 2=ISOLATED 3=TOR
//   const GHOST_SEED = 0xDEADBEEF; // Per-session CSPRNG seed
// ============================================================

(function() {
  'use strict';

  // Deterministic per-session seed (replaced by JSInjector from C++ CSPRNG)
  let _seed = typeof GHOST_SEED !== 'undefined' ? GHOST_SEED : 0xDEADBEEF;
  const _mode = typeof GHOST_MODE !== 'undefined' ? GHOST_MODE : 0;

  // Seeded PRNG (xorshift32 — fast, deterministic, good distribution)
  function seededRand() {
    _seed ^= _seed << 13;
    _seed ^= _seed >> 17;
    _seed ^= _seed << 5;
    return (_seed >>> 0) / 0xFFFFFFFF;
  }

  // ─── 1. CANVAS FINGERPRINT NOISE ─────────────────────────
  function addCanvasNoise(imageData) {
    const d = imageData.data;
    for (let i = 0; i < d.length; i += 4) {
      if (seededRand() < 0.005) { // 1 in 200 pixels
        const channel = Math.floor(seededRand() * 3);
        const delta = seededRand() < 0.5 ? 1 : -1;
        d[i + channel] = Math.max(0, Math.min(255, d[i + channel] + delta));
      }
    }
    return imageData;
  }

  const _origToDataURL = HTMLCanvasElement.prototype.toDataURL;
  const _origGetImageData = CanvasRenderingContext2D.prototype.getImageData;

  Object.defineProperty(HTMLCanvasElement.prototype, 'toDataURL', {
    value: function(...args) {
      try {
        const ctx = this.getContext('2d');
        if (ctx) {
          const img = _origGetImageData.call(ctx, 0, 0, this.width, this.height);
          addCanvasNoise(img);
          ctx.putImageData(img, 0, 0);
        }
      } catch(e) { /* ignore cross-origin canvas errors */ }
      return _origToDataURL.apply(this, args);
    },
    configurable: false, writable: false
  });

  Object.defineProperty(CanvasRenderingContext2D.prototype, 'getImageData', {
    value: function(...args) {
      const result = _origGetImageData.apply(this, args);
      return addCanvasNoise(result);
    },
    configurable: false, writable: false
  });

  // ─── 2. WEBGL PARAMETER NORMALIZATION ─────────────────────
  const WEBGL_OVERRIDES = {
    [0x1F00]: 'Intel Inc.',
    [0x1F01]: 'ANGLE (Intel, Intel(R) UHD Graphics 630 Direct3D11 vs_5_0 ps_5_0)',
    [0x1F02]: 'WebGL 1.0 (OpenGL ES 2.0 Chromium)',
    [0x8B8C]: 'WebGL GLSL ES 1.0 (OpenGL ES GLSL ES 1.0 Chromium)',
  };

  function patchWebGL(proto) {
    const _orig = proto.getParameter;
    Object.defineProperty(proto, 'getParameter', {
      value: function(pname) {
        if (WEBGL_OVERRIDES[pname] !== undefined) return WEBGL_OVERRIDES[pname];
        // Also intercept UNMASKED_VENDOR_WEBGL and UNMASKED_RENDERER_WEBGL
        if (pname === 0x9245) return 'Intel Inc.';
        if (pname === 0x9246) return 'Intel(R) UHD Graphics 630';
        return _orig.call(this, pname);
      },
      configurable: false, writable: false
    });
  }

  if (window.WebGLRenderingContext)  patchWebGL(WebGLRenderingContext.prototype);
  if (window.WebGL2RenderingContext) patchWebGL(WebGL2RenderingContext.prototype);

  // ─── 3. AUDIOCONTEXT NOISE ────────────────────────────────
  if (window.AudioBuffer) {
    const _origGetChannelData = AudioBuffer.prototype.getChannelData;
    Object.defineProperty(AudioBuffer.prototype, 'getChannelData', {
      value: function(channel) {
        const data = _origGetChannelData.call(this, channel);
        for (let i = 0; i < data.length; i++) {
          data[i] += (seededRand() - 0.5) * 0.0001;
        }
        return data;
      },
      configurable: false, writable: false
    });
  }

  if (window.AnalyserNode) {
    const _origGetFloat = AnalyserNode.prototype.getFloatFrequencyData;
    Object.defineProperty(AnalyserNode.prototype, 'getFloatFrequencyData', {
      value: function(array) {
        _origGetFloat.call(this, array);
        for (let i = 0; i < array.length; i++) {
          array[i] += (seededRand() - 0.5) * 0.0001;
        }
      },
      configurable: false, writable: false
    });
  }

  // ─── 4. FONT ENUMERATION BLOCK ────────────────────────────
  const BASELINE_FONTS = new Set([
    'Arial', 'Arial Black', 'Comic Sans MS', 'Courier New', 'Georgia',
    'Impact', 'Lucida Console', 'Lucida Sans Unicode', 'Palatino Linotype',
    'Tahoma', 'Times New Roman', 'Trebuchet MS', 'Verdana', 'Segoe UI',
    'Calibri', 'Cambria', 'Consolas', 'Helvetica', 'Roboto', 'Open Sans'
  ]);

  if (window.FontFaceSet) {
    Object.defineProperty(FontFaceSet.prototype, 'check', {
      value: function(font /*, text */) {
        const match = font.match(/["']([^"']+)["']/);
        const family = match ? match[1] : font.split(',')[0].trim();
        return BASELINE_FONTS.has(family);
      },
      configurable: false, writable: false
    });
  }

  // ─── 5. NAVIGATOR PROPERTY OVERRIDES ─────────────────────
  const NAV_OVERRIDES = {
    hardwareConcurrency: 4,
    deviceMemory: 8,
    platform: 'Win32',
    languages: Object.freeze(['en-US', 'en']),
    plugins: Object.freeze({ length: 0, item: () => null, namedItem: () => null,
                             [Symbol.iterator]: function*() {} }),
  };
  for (const [prop, val] of Object.entries(NAV_OVERRIDES)) {
    try {
      Object.defineProperty(navigator, prop, { get: () => val, configurable: false });
    } catch(e) { /* some properties may not be overridable */ }
  }

  // ─── 6. SCREEN NORMALIZATION ──────────────────────────────
  Object.defineProperty(screen, 'colorDepth', { get: () => 24, configurable: false });
  Object.defineProperty(screen, 'pixelDepth', { get: () => 24, configurable: false });

  // ═══════════════════════════════════════════════════════════
  // ISOLATED + TOR MODE ONLY (_mode >= 2)
  // ═══════════════════════════════════════════════════════════
  if (_mode >= 2) {

    // ─── 7. PERFORMANCE.NOW() PRECISION REDUCTION ───────────
    const _origNow = Performance.prototype.now;
    Object.defineProperty(Performance.prototype, 'now', {
      value: function() {
        return Math.floor(_origNow.call(this) / 100) * 100;
      },
      configurable: false, writable: false
    });

    // ─── 8. DATE PRECISION REDUCTION ────────────────────────
    const _origDateNow = Date.now;
    Object.defineProperty(Date, 'now', {
      value: function() {
        return Math.floor(_origDateNow() / 1000) * 1000;
      },
      configurable: false, writable: false
    });

    // ─── 9. WEBRTC COMPLETE DISABLE ─────────────────────────
    const rtcClasses = [
      'RTCPeerConnection', 'webkitRTCPeerConnection', 'mozRTCPeerConnection',
      'RTCDataChannel', 'RTCSessionDescription', 'RTCIceCandidate'
    ];
    for (const cls of rtcClasses) {
      try {
        if (window[cls]) {
          Object.defineProperty(window, cls, { value: undefined, configurable: false });
        }
      } catch(e) {}
    }
    try {
      Object.defineProperty(navigator, 'mediaDevices', { get: () => undefined, configurable: false });
      Object.defineProperty(navigator, 'getUserMedia', { value: undefined, configurable: false });
    } catch(e) {}

    // ─── 10. BATTERY API BLOCK ──────────────────────────────
    try {
      Object.defineProperty(navigator, 'getBattery', {
        value: () => Promise.reject(new DOMException('Not available', 'NotAllowedError')),
        configurable: false, writable: false
      });
    } catch(e) {}

    // ─── 11. NETWORK INFORMATION API BLOCK ──────────────────
    for (const prop of ['connection', 'mozConnection', 'webkitConnection']) {
      try {
        Object.defineProperty(navigator, prop, { get: () => undefined, configurable: false });
      } catch(e) {}
    }

    // ─── 12. SPEECH SYNTHESIS / RECOGNITION BLOCK ───────────
    try {
      Object.defineProperty(window, 'SpeechSynthesis', { value: undefined, configurable: false });
      Object.defineProperty(navigator, 'speechSynthesis', { get: () => undefined, configurable: false });
    } catch(e) {}

    // ─── 13. VIRTUAL CLIPBOARD BRIDGE ───────────────────────
    if (navigator.clipboard) {
      try {
        Object.defineProperty(navigator.clipboard, 'writeText', {
          value: async function(text) {
            if (window.chrome && window.chrome.webview) {
              window.chrome.webview.postMessage({
                type: 'CLIPBOARD_WRITE',
                data: btoa(unescape(encodeURIComponent(text)))
              });
            }
            return Promise.resolve();
          },
          configurable: false, writable: false
        });
      } catch(e) {}
    }

  } // end ISOLATED+TOR block

})();
