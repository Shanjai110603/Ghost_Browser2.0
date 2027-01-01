# Threat model

Describes the code as it is now. Planned features are in the README and give no protection until they are built.

## What the browser tries to prevent
| Threat | Protection | Limit |
|---|---|---|
| A web page attacks your PC | Chromium's sandbox stays on. The only browser switches passed set the local DNS proxy and the WebRTC address policy. | Depends on the WebView2 Runtime being up to date. Windows updates it. |
| A web page controls the browser | Only the toolbar page can send commands. It is compiled into the program, can't leave its own address, and runs in a separate browser process from your tabs. Pages have messaging turned off. All commands are strictly checked. | |
| A web page fakes its identity | The address and connection label come from Chromium. Page titles are only ever shown as text. | A valid certificate doesn't mean a site is honest. |
| Sites link your visits across tabs | Isolated tabs share no cookies or storage with any other tab. | Your IP address, and often your device fingerprint, still link them. |
| Ads and trackers follow you | Requests matching EasyList and EasyPrivacy are stopped, and ad boxes hidden. | Lists are never complete. Rules this engine doesn't understand (about 3%) are skipped. Ad boxes inside frames aren't hidden. Older WebView2 runtimes don't report requests made by frames from other sites. |
| Your network reads or fakes the site names you look up | Names go to Quad9 or Cloudflare over HTTPS. There is no silent switch to normal DNS. | See "Encrypted DNS" below. |
| A website attacks devices in your home through DNS tricks | With encrypted DNS, public names that point to private addresses are refused. | Not active with normal DNS. |
| A website learns your local address through WebRTC | Chromium only offers the address used for the internet. | Your public IP address is visible anyway. |
| Someone looks at your PC later | Stealth and Isolated tabs are never written to history, bookmarks, the download list or the saved session. The storage code itself refuses them. Deleted history is overwritten in the database file. | See below. |
| Another program sends the browser a command | Only complete http and https addresses are accepted. | Software running as you can read the browser's files and memory. |
| A downloaded file attacks your PC | File types that can run programs need a confirmation before saving and again before opening. Windows still does its own checks. | Ordinary documents and archives can be harmful too. |
| An imported bookmark file carries a script | Only http and https addresses are imported. | |
| A tampered library in the build | Downloads are checked against fixed SHA-256 hashes. | |

## What it doesn't prevent
- **Seeing your traffic.** Websites see your IP address, and your network sees the addresses you connect to. Site names are usually still readable when a connection starts, because Encrypted Client Hello is not guaranteed.
- **Fingerprinting as a whole.** See below.
- **Forensics.** Deleted files can be recovered from a disk. Windows can also write memory to its page file.
- **Malware or administrators on your PC.**

## Fingerprint protection
Canvas, WebGL and audio readings get tiny changes that differ per site and per browser start, and for every Isolated tab. The graphics card's name and the battery are withheld. Pages see their own canvas and sound unchanged.

- Scripts inside web workers still get real readings.
- Fonts, screen size, time zone, language, processor and memory are not hidden. Together they can identify many PCs.
- A determined script can find out that readings are being changed.
- This is not comparable to Tor Browser, where all users look alike.

## Encrypted DNS
WebView2 connects through a small proxy inside the browser, reachable only from your PC. It looks names up over HTTPS and passes the traffic on without reading it.

- Quad9 or Cloudflare sees the names you look up and your IP address.
- Names without a dot, and ones ending in `.local`, `.lan`, `.internal` and similar, use Windows DNS.
- If Windows is set to use a proxy, encrypted DNS is off and Settings says so.
- Not covered: the browser's own filter list download from `easylist.to`, the names of call servers used by WebRTC, and everything outside the browser.
- Other programs on your PC could use the proxy while the browser runs. It gives them nothing they don't already have.

## Data sent to others
The filter lists are downloaded from `easylist.to` every few days, which shows that server your IP address. Turning off ad blocking stops this.

## Data sent to Microsoft
WebView2's SmartScreen is on and may send addresses and download details to Microsoft to check for malicious sites. The WebView2 Runtime has its own diagnostics, controlled by your Windows settings.

## Data on disk
Turning history off stops Ghost Browser's own history. WebView2 may keep a separate record inside `profile`; "Clear browsing data" asks it to delete that too.

Closing a Stealth or Isolated tab during a download keeps its session alive until the download ends.

In `%LOCALAPPDATA%\GhostBrowser`:

| Item | Contents |
|---|---|
| `profile` | Cookies, cache and site data of Normal tabs |
| `ghost.db` | History, bookmarks, the download list of Normal tabs, sites where you turned protection off in a Normal tab, and settings. Not encrypted. |
| `session.json` | Addresses and titles of open Normal tabs |
| `lists` | Downloaded filter lists |
| `isolated` | Folders of open Isolated tabs |
| `ui` | WebView2 files for the toolbar |
| `errors.log` | Error codes and times, never addresses or titles |
