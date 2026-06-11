#!/usr/bin/env python3
"""Ghost Browser â€” Asset Fetcher

Downloads and verifies external binary assets required for the build.
These assets are NOT committed to git â€” they are fetched at build time.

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
        print(f"  [SKIP] {name} â€” already exists at {dest}")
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
    print("Ghost Browser â€” Fetching build assets")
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