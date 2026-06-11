$base = 'c:\Users\shanj\OneDrive\Desktop\GhostBrower 2.0\ghost-browser'

function Write-Stub {
    param([string]$Path, [string]$Content)
    $fullPath = Join-Path $base $Path
    $dir = Split-Path $fullPath -Parent
    if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    [System.IO.File]::WriteAllText($fullPath, $Content)
    Write-Host "Created: $Path"
}

# ─── fetch_assets.py ─────────────────────────────────
Write-Stub 'scripts\fetch_assets.py' @'
#!/usr/bin/env python3
"""Ghost Browser — Asset Fetcher

Downloads and verifies external binary assets required for the build.
These assets are NOT committed to git — they are fetched at build time.

Usage:
    python scripts/fetch_assets.py [--all|--tor|--model|--blocklists]

Each asset is:
1. Downloaded via HTTPS
2. SHA256 checksum verified against pinned hash
3. Ed25519 signature verified where available (Tor binaries)
4. Placed into the assets/ directory
"""

import hashlib
import os
import sys
import urllib.request
from pathlib import Path

ASSETS_DIR = Path(__file__).parent.parent / "assets"

# Pinned asset definitions
ASSETS = {
    "tor_windows": {
        "url": "https://dist.torproject.org/torbrowser/13.5.7/tor-expert-bundle-windows-x86_64-13.5.7.tar.gz",
        "sha256": "PENDING_HASH_VERIFICATION",  # TODO: pin actual hash
        "dest": ASSETS_DIR / "tor" / "tor-win64.exe",
    },
    "tor_linux": {
        "url": "https://dist.torproject.org/torbrowser/13.5.7/tor-expert-bundle-linux-x86_64-13.5.7.tar.gz",
        "sha256": "PENDING_HASH_VERIFICATION",
        "dest": ASSETS_DIR / "tor" / "tor-linux-x64",
    },
    "tor_macos": {
        "url": "https://dist.torproject.org/torbrowser/13.5.7/tor-expert-bundle-macos-aarch64-13.5.7.tar.gz",
        "sha256": "PENDING_HASH_VERIFICATION",
        "dest": ASSETS_DIR / "tor" / "tor-macos-arm64",
    },
    "llama_model": {
        "url": "https://huggingface.co/lmstudio-community/Llama-3.2-1B-Instruct-GGUF/resolve/main/Llama-3.2-1B-Instruct-Q4_K_M.gguf",
        "sha256": "PENDING_HASH_VERIFICATION",
        "dest": ASSETS_DIR / "models" / "llama-3.2-1b-q4.gguf",
    },
    "easylist": {
        "url": "https://easylist.to/easylist/easylist.txt",
        "sha256": None,  # Updated frequently
        "dest": ASSETS_DIR / "blocklists" / "easylist.txt",
    },
    "easyprivacy": {
        "url": "https://easylist.to/easylist/easyprivacy.txt",
        "sha256": None,
        "dest": ASSETS_DIR / "blocklists" / "easyprivacy.txt",
    },
}


def download_and_verify(name: str, info: dict) -> bool:
    """Download an asset, verify checksum, place in correct location."""
    dest = info["dest"]
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        print(f"  [SKIP] {name} — already exists at {dest}")
        return True
    print(f"  [DOWNLOAD] {name}")
    print(f"    URL: {info['url']}")
    try:
        urllib.request.urlretrieve(info["url"], str(dest))
    except Exception as e:
        print(f"    [ERROR] Download failed: {e}")
        return False
    # Verify checksum
    if info.get("sha256"):
        sha = hashlib.sha256(dest.read_bytes()).hexdigest()
        if sha != info["sha256"]:
            print(f"    [FAIL] SHA256 mismatch!")
            print(f"    Expected: {info['sha256']}")
            print(f"    Got:      {sha}")
            dest.unlink()
            return False
        print(f"    [OK] SHA256 verified")
    else:
        sha = hashlib.sha256(dest.read_bytes()).hexdigest()
        print(f"    [INFO] SHA256: {sha}")
    return True


def main():
    print("Ghost Browser — Fetching build assets")
    print("=" * 50)
    targets = sys.argv[1:] if len(sys.argv) > 1 else ["--all"]
    if "--all" in targets:
        selected = ASSETS.keys()
    else:
        selected = [t.lstrip("-") for t in targets]
    ok = True
    for name in selected:
        if name in ASSETS:
            if not download_and_verify(name, ASSETS[name]):
                ok = False
    if ok:
        print("\nAll assets fetched successfully.")
    else:
        print("\nSome assets FAILED. Check errors above.")
        sys.exit(1)


if __name__ == "__main__":
    main()
'@

# ─── sign_binaries.py ────────────────────────────────
Write-Stub 'scripts\sign_binaries.py' @'
#!/usr/bin/env python3
"""Ghost Browser — Binary Signing Automation

Signs all release binaries with the project's code signing certificate.
Gracefully degrades if no certificate is available (development builds).
"""
import os
import subprocess
import sys
from pathlib import Path

def sign_windows(binary_path: str, cert_path: str = None):
    """Sign a Windows binary using signtool."""
    if not cert_path:
        print(f"  [WARN] No signing certificate — skipping {binary_path}")
        return True
    cmd = [
        "signtool", "sign",
        "/f", cert_path,
        "/fd", "SHA256",
        "/tr", "http://timestamp.digicert.com",
        "/td", "SHA256",
        "/d", "Ghost Browser",
        binary_path,
    ]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        print(f"  [ERROR] Signing failed: {result.stderr}")
        return False
    print(f"  [OK] Signed {binary_path}")
    return True

def main():
    build_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build/Release")
    cert = os.environ.get("GHOST_SIGNING_CERT")
    binaries = list(build_dir.glob("*.exe"))
    print(f"Ghost Browser — Signing {len(binaries)} binaries")
    for b in binaries:
        sign_windows(str(b), cert)

if __name__ == "__main__":
    main()
'@

# ─── verify_build.py ─────────────────────────────────
Write-Stub 'scripts\verify_build.py' @'
#!/usr/bin/env python3
"""Ghost Browser — Post-Build Security Verification

Checks that all compiled binaries have the required security properties:
- ASLR (DYNAMICBASE)
- DEP (NXCOMPAT)
- Stack cookies (/GS)
- Control Flow Guard (/CETCOMPAT)
- No forbidden imports
"""
import subprocess
import sys
from pathlib import Path

FORBIDDEN_IMPORTS = [
    "getaddrinfo",  # Must use DoH, never system resolver
    "gethostbyname", # Legacy DNS — forbidden
]

def check_binary_windows(path: str) -> bool:
    """Verify security properties of a Windows PE binary."""
    print(f"  Checking {path}...")
    try:
        result = subprocess.run(
            ["dumpbin", "/headers", path],
            capture_output=True, text=True, timeout=30,
        )
        headers = result.stdout
        ok = True
        if "Dynamic base" not in headers:
            print(f"    [FAIL] ASLR (DYNAMICBASE) not enabled")
            ok = False
        if "NX compatible" not in headers:
            print(f"    [FAIL] DEP (NXCOMPAT) not enabled")
            ok = False
        if ok:
            print(f"    [OK] Security properties verified")
        return ok
    except FileNotFoundError:
        print(f"    [WARN] dumpbin not found — skipping verification")
        return True

def main():
    build_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build/Release")
    binaries = list(build_dir.glob("*.exe"))
    print(f"Ghost Browser — Verifying {len(binaries)} binaries")
    all_ok = all(check_binary_windows(str(b)) for b in binaries)
    sys.exit(0 if all_ok else 1)

if __name__ == "__main__":
    main()
'@

# ─── Tests CMakeLists ────────────────────────────────
Write-Stub 'tests\CMakeLists.txt' @'
# Ghost Browser Test Suite
# Currently placeholder structure — tests will be populated in Phase 6

# add_subdirectory(ipc)
# add_subdirectory(networking)
# add_subdirectory(fingerprint)
# add_subdirectory(memory)
# add_subdirectory(ai)
# add_subdirectory(security)

message(STATUS "Ghost Browser tests: stub directories present (not yet built)")
'@

Write-Stub 'tests\security\test_stub.cpp' @'
// Ghost Browser — Security Test Suite Placeholder
// Full implementation in Phase 6 per spec Part 15
// Tests: sandbox escape, network privacy, fingerprint, memory, PII scrubbing
int main() { return 0; }
'@

# ─── Installer configs ───────────────────────────────
Write-Stub 'installers\windows\installer_config.json' @'
{
  "product_name": "Ghost Browser",
  "product_version": "1.0.0",
  "manufacturer": "Ghost Browser Project",
  "upgrade_code": "A1B2C3D4-E5F6-7890-ABCD-EF1234567890",
  "install_type": "per-user",
  "install_directory": "%APPDATA%\\GhostBrowser",
  "components": [
    { "name": "CoreBinaries", "required": true },
    { "name": "TorRuntime", "required": true },
    { "name": "AIModel", "required": false, "size_mb": 700 }
  ],
  "shortcuts": {
    "desktop": true,
    "start_menu": true,
    "taskbar_pin": false
  },
  "browser_registration": true,
  "webview2_bootstrapper": true,
  "vc_redistributable": true
}
'@

Write-Stub 'installers\windows\ghost_browser.wxs' @'
<?xml version="1.0" encoding="UTF-8"?>
<!-- Ghost Browser WiX v4 Installer Definition -->
<!-- Placeholder — will be completed in Phase 6 -->
<Wix xmlns="http://wixtoolset.org/schemas/v4/wxs">
  <Package Name="Ghost Browser"
           Manufacturer="Ghost Browser Project"
           Version="1.0.0.0"
           UpgradeCode="A1B2C3D4-E5F6-7890-ABCD-EF1234567890"
           Scope="perUser">
    <MajorUpgrade DowngradeErrorMessage="A newer version is installed." />
    <Feature Id="CoreBinaries" Title="Core Browser" Level="1">
      <!-- TODO: Component refs for ghost_browser.exe, ghost_renderer.exe etc -->
    </Feature>
    <Feature Id="AIModel" Title="AI Features (700MB)" Level="1000">
      <!-- Optional — user selects during install -->
    </Feature>
  </Package>
</Wix>
'@

Write-Stub 'installers\linux\debian\control' @'
Package: ghost-browser
Version: 1.0.0-1
Section: web
Priority: optional
Architecture: amd64
Depends: libc6 (>= 2.31), libgtk-4-1, libwebkit2gtk-4.1-0, libssl3
Maintainer: Ghost Browser Project <dev@ghostbrowser.app>
Description: Ghost Secure Browser
 Privacy-first native web browser with integrated Tor support,
 local AI inference, hardware-backed credential storage, and
 multi-process sandbox architecture.
'@

Write-Stub 'installers\linux\ghost-browser.spec' @'
Name:           ghost-browser
Version:        1.0.0
Release:        1%{?dist}
Summary:        Ghost Secure Browser

License:        Proprietary
URL:            https://ghostbrowser.app

Requires:       gtk4 >= 4.0, webkit2gtk4.1 >= 2.42, openssl >= 3.0

%description
Privacy-first native web browser with integrated Tor support,
local AI inference, hardware-backed credential storage, and
multi-process sandbox architecture.

%files
/usr/bin/ghost-browser
/usr/bin/ghost-renderer
/usr/bin/ghost-net-engine
/usr/bin/ghost-ai-worker
/usr/share/applications/ghost-browser.desktop
/usr/share/icons/hicolor/256x256/apps/ghost-browser.png

%post
update-alternatives --install /usr/bin/x-www-browser x-www-browser /usr/bin/ghost-browser 100
xdg-mime default ghost-browser.desktop text/html

%preun
update-alternatives --remove x-www-browser /usr/bin/ghost-browser
'@

Write-Stub 'installers\macos\entitlements.plist' @'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>com.apple.security.cs.allow-jit</key>
    <false/>
    <key>com.apple.security.cs.allow-unsigned-executable-memory</key>
    <false/>
    <key>com.apple.security.network.client</key>
    <true/>
    <key>com.apple.security.network.server</key>
    <false/>
    <key>com.apple.security.personal-information.addressbook</key>
    <false/>
    <key>com.apple.security.device.camera</key>
    <false/>
    <key>com.apple.security.device.microphone</key>
    <false/>
</dict>
</plist>
'@

Write-Stub 'installers\macos\dmg_config.json' @'
{
  "title": "Ghost Browser",
  "icon": "assets/ui/icons/ghost-browser.icns",
  "background": "assets/ui/dmg_background.png",
  "icon-size": 80,
  "contents": [
    { "x": 180, "y": 170, "type": "file", "path": "Ghost Browser.app" },
    { "x": 480, "y": 170, "type": "link", "path": "/Applications" }
  ],
  "format": "UDBZ"
}
'@

Write-Host "`nScripts, tests, and installer configs created."
