# Ghost Browser

A privacy-focused web browser for Windows, built on Microsoft's WebView2 (Chromium).

**Status: early development.** It is not ready to protect anyone at risk. Only what is listed under "Works now" exists.

## Works now
- Tabs: open, close, reorder, mute, duplicate, reopen, and restore after a restart
- Address bar with a choice of search engine and suggestions from your own bookmarks and history. Nothing you type is sent anywhere until you press Enter.
- Back, forward, reload, find in page, zoom, full screen, print
- Popups open as tabs; popups you didn't click for are blocked
- Permission prompts that count once and are never remembered
- History, with search and automatic deletion
- Bookmarks, with folders and import from and export to other browsers
- Downloads, with pause, resume and a warning before files that can run programs
- Settings, and clearing of history, cookies and cache
- Connection label taken from Chromium's own verdict
- Three kinds of tab:

| Mode | What it does |
|---|---|
| Normal | Keeps cookies and cache. Open tabs come back next time. |
| Stealth | Uses an InPrivate profile, shared by all Stealth tabs. |
| Isolated | Its own browser process and its own folder, which is deleted when the tab closes, or at the next start if Windows still holds it. |

Stealth and Isolated tabs are never written to history, bookmarks, the saved download list or the saved session. Files you download from them stay on your PC.

None of these modes hides your IP address or stops websites from recognising your device.

## Planned, not built yet
1. Tracker and ad blocking, encrypted DNS, fingerprinting and WebRTC protection
2. Tor tabs
3. Password vault
4. AI sidebar
5. Installer and signed releases. The files in `installers/` and the Python files in `scripts/` belong to the old prototype and don't work with this version.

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
| `ui` | Toolbar and built-in pages; compiled into the program |
| `tests` | Core tests, fuzz test, and `node tests/ui/ui.test.js` for the toolbar (needs Playwright) |

Security design and known limits: [THREAT_MODEL.md](THREAT_MODEL.md)
