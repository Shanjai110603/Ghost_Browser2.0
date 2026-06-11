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