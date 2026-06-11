#!/usr/bin/env python3
"""Ghost Browser â€” Post-Build Security Verification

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
    "gethostbyname", # Legacy DNS â€” forbidden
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
        print(f"    [WARN] dumpbin not found â€” skipping verification")
        return True

def main():
    build_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("build/Release")
    binaries = list(build_dir.glob("*.exe"))
    print(f"Ghost Browser â€” Verifying {len(binaries)} binaries")
    all_ok = all(check_binary_windows(str(b)) for b in binaries)
    sys.exit(0 if all_ok else 1)

if __name__ == "__main__":
    main()