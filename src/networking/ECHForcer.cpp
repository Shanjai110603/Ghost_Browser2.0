#include "ECHForcer.h"

namespace ghost::networking {

std::vector<std::wstring> ECHForcer::GetChromiumFlags() const {
    return {
        // Encrypted Client Hello — conceals SNI from network observers
        L"--enable-features=EncryptedClientHello",
        // Required for ECH to work with CDNs that publish HTTPS SVCB records
        L"--use-dns-https-svcb-alpn",
        // Enforce TLS 1.3 minimum — TLS 1.2 leaks more metadata
        L"--ssl-version-min=tls1.3",
        // Privacy hardening — no background connections
        L"--disable-background-networking",
        // Disable the FLOC / Topics API
        L"--disable-features=InterestCohortAPI",
        // Suppress SafeBrowsing pings (avoid leaking URLs to Google)
        L"--safebrowsing-disable-auto-update",
        // Do not send browser crash reports
        L"--no-crash-upload",
        // Disable built-in translate service (avoids leaking page content)
        L"--disable-translate",
        // Disable sync
        L"--disable-sync",
        // Disable client-side phishing detection (avoids URL leaks)
        L"--disable-client-side-phishing-detection",
    };
}

std::vector<std::wstring> ECHForcer::GetTorModeFlags() const {
    auto flags = GetChromiumFlags();

    // QUIC uses UDP — bypasses TCP-based SOCKS5 proxy. Disable in Tor/Isolated mode.
    flags.push_back(L"--disable-quic");

    // Prevent Chromium from bypassing the proxy for local/localhost addresses
    flags.push_back(L"--proxy-bypass-list=<-loopback>");

    // Prevent WebRTC from leaking the real IP address
    flags.push_back(L"--disable-webrtc");

    // Force all DNS resolution through the proxy (hostname never leaves the machine)
    // The socks5h:// prefix in the proxy URL already achieves this, but belt+suspenders:
    flags.push_back(L"--host-resolver-rules=MAP * ~NOTFOUND , EXCLUDE 127.0.0.1");

    return flags;
}

} // namespace ghost::networking