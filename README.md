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
- Ad and tracker blocking with the EasyList and EasyPrivacy lists, a count per page, and a shield button to switch it off for one site
- Encrypted DNS through Quad9 or Cloudflare. If it can't be reached you are asked; it never switches to normal DNS by itself.
- Canvas, WebGL and audio readings that differ per site, to make fingerprinting harder
- WebRTC never shows websites your PC's local network addresses
- Settings, and clearing of history, cookies and cache
- Connection label taken from Chromium's own verdict
- Tor tabs with a separate route for every tab, optional bridges, `.onion` addresses, and "New Tor identity" to start over
- Password vault, encrypted with a master password or your Windows account. It offers to save, fills in when you click, makes random passwords and locks by itself.
- Four kinds of tab:

| Mode | What it does |
|---|---|
| Normal | Keeps cookies and cache. Open tabs come back next time. |
| Stealth | Uses an InPrivate profile, shared by all Stealth tabs. |
| Isolated | Its own browser process and its own folder, which is deleted when the tab closes, or at the next start if Windows still holds it. |
| Tor | Like Isolated, and reaches the internet only through Tor. Nothing loads until Tor is ready, and the tab stops if Tor stops. |

**A Tor tab hides your IP address, but it is not Tor Browser.** Websites can still recognise your browser by its fingerprint. If being identified would put you in danger, use [Tor Browser](https://www.torproject.org).

Stealth, Isolated and Tor tabs are never written to history, bookmarks, the saved download list or the saved session. Files you download from them stay on your PC.

The other three modes don't hide your IP address. Fingerprinting gets harder, but websites can still recognise many devices.

## Planned, not built yet
1. AI sidebar
2. Installer and signed releases. The files in `installers/` and the Python files in `scripts/` belong to the old prototype and don't work with this version.

## Build
You need Windows 10 21H2 or newer and Visual Studio 2022 or newer with the **Desktop development with C++** workload. Libraries are downloaded and checked against fixed SHA-256 hashes.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -SelfTest
```

The browser is at `build\bin\Release\ghost_browser.exe`. The self test opens a window by itself, visits `example.com` and `iana.org` using a temporary profile, downloads the filter lists once, connects to Tor and visits `check.torproject.org` through it, and closes again. The Tor checks fail on networks that block Tor. The results are in `build-report.txt`.

## Code
| Folder | Contents |
|---|---|
| `src/core` | Browser logic without any Windows code; builds and is tested on Linux too |
| `src/net` | Encrypted DNS, the local proxy behind it, and the connection to Tor; also tested on Linux |
| `src/vault` | Encryption of saved passwords and the handling of sign-in forms; also tested on Linux |
| `src/app` | Window, tabs and WebView2 |
| `ui` | Toolbar and built-in pages, and in `ui/inject` the scripts that run in web pages; compiled into the program |
| `tests` | Core tests, fuzz test, `node tests/ui/ui.test.js` for the toolbar, and `node tests/ui/fingerprint.test.js` and `node tests/ui/login.test.js` for the page scripts (all need Playwright) |

Security design and known limits: [THREAT_MODEL.md](THREAT_MODEL.md)

## Included programs and data
- [Monocypher](https://monocypher.org) 4.0.3, for Argon2id. BSD-2-Clause or CC0.
- [Tor](https://www.torproject.org) and its bridge program lyrebird, unchanged from the Tor Project's release 16.0.4 (Tor Expert Bundle), whose signature was checked. Their licences are in `tor\licenses` next to the browser.
- [EasyList and EasyPrivacy](https://easylist.to) by the EasyList authors, under GPL-3.0 or CC BY-SA 3.0. Included unchanged, from the `@eyeo/filterlists` package (GPL-3.0).
- [Public Suffix List](https://publicsuffix.org) by Mozilla, under MPL-2.0, from the `psl` package (MIT).
