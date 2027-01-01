# Threat model

Describes the code as it is now. Planned features are in the README and give no protection until they are built.

## What the browser tries to prevent
| Threat | Protection | Limit |
|---|---|---|
| A web page attacks your PC | Chromium's sandbox stays on. The only browser switches passed set the local proxy and the WebRTC address policy, and in Tor tabs also turn off local name lookups and background updates. | Depends on the WebView2 Runtime being up to date. Windows updates it. |
| A web page controls the browser | Only the toolbar page can send commands. It is compiled into the program, can't leave its own address, and runs in a separate browser process from your tabs. Pages have messaging turned off. All commands are strictly checked. | |
| A web page fakes its identity | The address and connection label come from Chromium. Page titles are only ever shown as text. | A valid certificate doesn't mean a site is honest. |
| Sites link your visits across tabs | Isolated tabs share no cookies or storage with any other tab. | Your IP address, and often your device fingerprint, still link them. |
| Ads and trackers follow you | Requests matching EasyList and EasyPrivacy are stopped, and ad boxes hidden. | Lists are never complete. Rules this engine doesn't understand (about 3%) are skipped. Ad boxes inside frames aren't hidden. Older WebView2 runtimes don't report requests made by frames from other sites. |
| Your network reads or fakes the site names you look up | Names go to Quad9 or Cloudflare over HTTPS. There is no silent switch to normal DNS. | See "Encrypted DNS" below. |
| A website attacks devices in your home through DNS tricks | With encrypted DNS, public names that point to private addresses are refused. | Not active with normal DNS. |
| A website learns your local address through WebRTC | Chromium only offers the address used for the internet. | Your public IP address is visible anyway. |
| Websites and your network link your visits to your IP address | Tor tabs reach the internet only through Tor. | See "Tor tabs" below. |
| Someone looks at your PC later | Stealth, Isolated and Tor tabs are never written to history, bookmarks, the download list or the saved session. The storage code itself refuses them. Deleted history is overwritten in the database file. | See below. |
| Someone copies your saved passwords | They are encrypted as a whole, including sites and user names. | See "Saved passwords" below. |
| A fake site asks for your password | The vault offers a login only on the exact address it was saved for, over https, and fills it in only when you click. | You can still copy and paste it yourself. |
| Another program sends the browser a command | Only complete http and https addresses are accepted. | Software running as you can read the browser's files and memory. |
| A downloaded file attacks your PC | File types that can run programs need a confirmation before saving and again before opening. Windows still does its own checks. | Ordinary documents and archives can be harmful too. |
| An imported bookmark file carries a script | Only http and https addresses are imported. | |
| A tampered library in the build | Downloads are checked against fixed SHA-256 hashes. | |
| Someone replaces `tor.exe` | Tor and its bridge program are checked against the built-in hash before every start and can't be changed while they run. | Software with your rights can replace the browser itself. |

## What it doesn't prevent
- **Seeing your traffic.** Outside Tor tabs, websites see your IP address, and your network sees the addresses you connect to. Site names are usually still readable when a connection starts, because Encrypted Client Hello is not guaranteed.
- **Fingerprinting as a whole.** See below.
- **Forensics.** Deleted files can be recovered from a disk. Windows can also write memory to its page file.
- **Malware or administrators on your PC.**

## Fingerprint protection
Canvas, WebGL and audio readings get tiny changes that differ per site and per browser start, and for every Isolated tab. The graphics card's name and the battery are withheld. Pages see their own canvas and sound unchanged.

- Scripts inside web workers still get real readings.
- Fonts, screen size, time zone, language, processor and memory are not hidden. Together they can identify many PCs.
- A determined script can find out that readings are being changed.
- This is not comparable to Tor Browser, where all users look alike.

## Tor tabs
Each Tor tab has its own browser process, its own deleted-on-close folder and its own local proxy. That proxy knows only one way out, which is Tor. Until Tor is ready, and after it stops, it refuses every connection. Popups share the tab and route of the page that opened them.

- Each tab uses its own route, so websites can't link two tabs by address. "New Tor identity" closes all Tor tabs and starts again with new routes.
- Names are looked up by Tor, never by your PC or the encrypted DNS service.
- WebRTC can't make connections outside the proxy, so calls don't work in Tor tabs. Location access is always refused, and links that open other programs are blocked.
- Pages are told the time zone is UTC and the language is English. Frames from other sites may still see your real time zone.
- **It is not Tor Browser.** Screen size, fonts, processor and the Edge browser version stay visible and can make you recognisable. Very few people use Tor with this browser, which alone makes you stand out.
- The last Tor server can read and change pages that don't use https. Look for the "Secure" label. `.onion` pages are encrypted by Tor but may show "Not secure".
- Your network can see that you use Tor, unless you use a bridge.
- Opening a downloaded file in another program can reveal your IP address. The browser warns you first.
- SmartScreen is off in Tor tabs, because it would report addresses to Microsoft. Anything else WebView2 sends from a Tor tab also goes through Tor.
- Tor keeps running until you close the browser.
- Updates to Tor come only with a new version of Ghost Browser.

## Saved passwords
A random key encrypts the vault with AES-256-GCM. You choose what protects that key:

- **Master password.** Turned into a key with Argon2id (128 MiB, 3 passes), so guessing is slow. A weak password can still be guessed by someone who has the file. Nobody can recover a forgotten one.
- **Windows account.** Windows encrypts the key for your account. This protects a stolen disk, if your Windows password is strong, but not against programs running as you.

What else to know:

- The vault locks when the PC isn't used for 15 minutes (you can change this), when Windows is locked or sleeps, and when the browser closes.
- While it is open, a harmful program running as you can read passwords from memory. They are erased from the vault's memory when it locks, but copies in the toolbar page, in the website and in Windows may remain for a while.
- A filled-in password belongs to the website. Scripts on that page, including ones it loads from others, can read it.
- The browser watches sign-in forms only in Normal tabs, from a script area that websites can't see. It notices only what you type. Turning off "Offer to save passwords" stops this for pages opened afterwards.
- Stealth and Isolated tabs can fill in logins but never offer to save them. Tor tabs do neither.
- Sign-in boxes inside frames aren't supported, such as some banks and "Sign in with" windows embedded in a page.
- A copied password is removed from the clipboard after 30 seconds and kept out of Windows clipboard history. Other programs can read it until then.
- There is no copy anywhere else. If the file is lost, so are the passwords. Changing the lock doesn't affect old copies of the file, such as backups.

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
WebView2's SmartScreen is on, except in Tor tabs, and may send addresses and download details to Microsoft to check for malicious sites. The WebView2 Runtime has its own diagnostics, controlled by your Windows settings.

## Data on disk
Turning history off stops Ghost Browser's own history. WebView2 may keep a separate record inside `profile`; "Clear browsing data" asks it to delete that too.

Closing a private tab during a download keeps its session alive until the download ends.

In `%LOCALAPPDATA%\GhostBrowser`:

| Item | Contents |
|---|---|
| `profile` | Cookies, cache and site data of Normal tabs |
| `ghost.db` | History, bookmarks, the download list of Normal tabs, sites where you turned protection off in a Normal tab, and settings. Not encrypted. |
| `vault.dat` | Saved passwords, encrypted |
| `session.json` | Addresses and titles of open Normal tabs |
| `lists` | Downloaded filter lists |
| `isolated` | Folders of open Isolated and Tor tabs |
| `tor` | Which Tor servers it connects through first, your bridges, and Tor's error log, which can name them. It shows that Tor was used, and when. No websites. |
| `ui` | WebView2 files for the toolbar |
| `errors.log` | Error codes and times, never addresses or titles |
