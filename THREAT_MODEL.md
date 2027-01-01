# Threat model

Describes the code as it is now. Planned features are in the README and give no protection until they are built.

## What the browser tries to prevent
| Threat | Protection | Limit |
|---|---|---|
| A web page attacks your PC | Chromium's sandbox stays on. No browser switches are passed. | Depends on the WebView2 Runtime being up to date. Windows updates it. |
| A web page controls the browser | Only the toolbar page can send commands. It is compiled into the program, can't leave its own address, and runs in a separate browser process from your tabs. Pages have messaging turned off. All commands are strictly checked. | |
| A web page fakes its identity | The address and connection label come from Chromium. Page titles are only ever shown as text. | A valid certificate doesn't mean a site is honest. |
| Sites link your visits across tabs | Isolated tabs share no cookies or storage with any other tab. | Your IP address and device fingerprint still link them. |
| Someone looks at your PC later | Stealth and Isolated tabs are never written to history, bookmarks, the download list or the saved session. The storage code itself refuses them. Deleted history is overwritten in the database file. | See below. |
| Another program sends the browser a command | Only complete http and https addresses are accepted. | Software running as you can read the browser's files and memory. |
| A downloaded file attacks your PC | File types that can run programs need a confirmation before saving and again before opening. Windows still does its own checks. | Ordinary documents and archives can be harmful too. |
| An imported bookmark file carries a script | Only http and https addresses are imported. | |
| A tampered library in the build | Downloads are checked against fixed SHA-256 hashes. | |

## What it doesn't prevent
- **Seeing your traffic.** Your network provider can see which sites you visit. Websites see your IP address.
- **Fingerprinting.** There is no protection yet.
- **Forensics.** Deleted files can be recovered from a disk. Windows can also write memory to its page file.
- **Malware or administrators on your PC.**

## Data sent to Microsoft
WebView2's SmartScreen is on and may send addresses and download details to Microsoft to check for malicious sites. The WebView2 Runtime has its own diagnostics, controlled by your Windows settings.

## Data on disk
Turning history off stops Ghost Browser's own history. WebView2 may keep a separate record inside `profile`; "Clear browsing data" asks it to delete that too.

Closing a Stealth or Isolated tab during a download keeps its session alive until the download ends.

In `%LOCALAPPDATA%\GhostBrowser`:

| Item | Contents |
|---|---|
| `profile` | Cookies, cache and site data of Normal tabs |
| `ghost.db` | History, bookmarks, the download list of Normal tabs, and settings. Not encrypted. |
| `session.json` | Addresses and titles of open Normal tabs |
| `isolated` | Folders of open Isolated tabs |
| `ui` | WebView2 files for the toolbar |
| `errors.log` | Error codes and times, never addresses or titles |
