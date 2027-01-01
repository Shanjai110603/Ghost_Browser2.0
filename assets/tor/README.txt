Ghost Browser — Tor Bundle Placeholder
=====================================

To enable Tor mode, download the Tor Expert Bundle from:
  https://www.torproject.org/download/tor/

Extract tor.exe (and its dependencies) into this directory:
  assets/tor/tor.exe
  assets/tor/tor-geoip.mmdb  (optional, for ExcludeExitNodes by country)

The TorController will automatically locate tor.exe from this directory at runtime.

For production builds, the installer script (installers/ghost_installer.nsi) will
bundle the official Tor Expert Bundle from the Tor Project.
