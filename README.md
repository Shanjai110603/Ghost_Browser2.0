# Ghost Secure Browser

**Built for the People, Not the Panopticon.**

A native, security-first web browser with multi-process architecture, integrated Tor support, local AI inference, and hardware-backed credential storage.

## Architecture Overview

Ghost Browser uses a strict multi-process model where the UI orchestrator never touches the network or renders web content directly:

```
┌─────────────────────┐
│   Orchestrator      │  ← Win32/Direct2D UI (ghost_browser.exe)
│   (Main Process)    │
├─────────────────────┤
│  ┌───────────────┐  │
│  │ Tab Manager   │──┼──→ ghost_renderer.exe (per-tab WebView2)
│  │ IPC Broker    │──┼──→ ghost_net_engine.exe (networking)
│  │ Shield Ctrl   │──┼──→ ghost_ai_worker.exe (local LLM)
│  └───────────────┘  │
└─────────────────────┘
```

## Shield Modes

| Mode | Color | Protection Level |
|------|-------|-----------------|
| **Normal** | Gray | Baseline fingerprint resistance, DoH DNS |
| **Stealth** | Green | + No persistent history, enhanced countermeasures |
| **Isolated** | Purple | + AppContainer sandbox, RAM-only storage, pixel streaming |
| **Tor** | Yellow | + Onion routing, per-tab circuit isolation |

## Building

### Prerequisites

- CMake 3.25+
- MSVC 2022 (19.40+) or Clang 18+
- vcpkg (for dependency management)
- Python 3.10+ (for asset fetching and build scripts)

### Build Steps

```bash
# 1. Fetch binary assets (Tor, AI model, blocklists)
python scripts/fetch_assets.py

# 2. Configure with CMake + vcpkg
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=[vcpkg-root]/scripts/buildsystems/vcpkg.cmake

# 3. Build
cmake --build build --config Release

# 4. Verify build security properties
python scripts/verify_build.py build/
```

### Executable Targets

| Binary | Purpose |
|--------|---------|
| `ghost_browser.exe` | Main orchestrator (UI + tab management) |
| `ghost_renderer.exe` | Per-tab WebView2 renderer worker |
| `ghost_net_engine.exe` | Network proxy (DoH, Tor, blocklist) |
| `ghost_ai_worker.exe` | Local LLM inference (llama.cpp) |

## Security

See [THREAT_MODEL.md](THREAT_MODEL.md) for the complete threat model covering:
- T1–T8 threat actors and mitigations
- Trust boundary matrix
- Attack surface analysis
- Accepted risks

## Minimum System Requirements

- **Windows**: Windows 10 21H2 (Build 19044) or later
- **RAM**: 4GB minimum, 8GB recommended (16GB for AI features)
- **Disk**: 2GB (without AI model), 3GB (with AI model)

## License

Proprietary. All rights reserved.
