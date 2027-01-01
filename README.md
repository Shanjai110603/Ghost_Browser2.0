# Ghost Browser

A privacy-focused web browser for Windows, built on Microsoft's WebView2 (Chromium).

**Status: early development.** It is not ready to protect anyone at risk. Only what is listed under "Works now" exists.

## Works now
- Tabs: open, close, reorder, mute, duplicate, reopen, and restore after a restart
- Address bar with search (DuckDuckGo), back, forward, reload, find in page, zoom, full screen, print
- Popups open as tabs; popups you didn't click for are blocked
- Permission prompts that count once and are never remembered
- Connection label taken from Chromium's own verdict
- Three kinds of tab:

| Mode | What it does |
|---|---|
| Normal | Keeps cookies and cache. Open tabs come back next time. |
| Stealth | Uses an InPrivate profile, shared by all Stealth tabs. |
| Isolated | Its own browser process and its own folder, which is deleted when the tab closes, or at the next start if Windows still holds it. |

None of these modes hides your IP address or stops websites from recognising your device.

## Planned, not built yet
1. History, bookmarks, downloads page, settings
2. Tracker and ad blocking, encrypted DNS, fingerprinting and WebRTC protection
3. Tor tabs
4. Password vault
5. AI sidebar
6. Installer and signed releases. The files in `installers/` and the Python files in `scripts/` belong to the old prototype and don't work with this version.

## Build
You need Windows 10 21H2 or newer and Visual Studio 2022 or newer with the **Desktop development with C++** workload. Libraries are downloaded and checked against fixed SHA-256 hashes.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -SelfTest
```

The browser is at `build\bin\Release\ghost_browser.exe`. The self test opens a window by itself, visits `example.com` and `iana.org` using a temporary profile, and closes again. The results are in `build-report.txt`.

## Code
| Folder | Contents |
|---|---|
| `src/core` | Browser logic without any Windows code; builds and is tested on Linux too |
| `src/app` | Window, tabs and WebView2 |
| `ui` | Toolbar, new tab page and crash page; compiled into the program |
| `tests` | Core tests, fuzz test, and `node tests/ui/ui.test.js` for the toolbar (needs Playwright) |

Security design and known limits: [THREAT_MODEL.md](THREAT_MODEL.md)
