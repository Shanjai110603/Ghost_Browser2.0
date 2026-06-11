#!/usr/bin/env python3
"""Ghost Browser â€” Binary Signing Automation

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
        print(f"  [WARN] No signing certificate â€” skipping {binary_path}")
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
    print(f"Ghost Browser â€” Signing {len(binaries)} binaries")
    for b in binaries:
        sign_windows(str(b), cert)

if __name__ == "__main__":
    main()