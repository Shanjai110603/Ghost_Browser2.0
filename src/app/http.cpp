#include "app/http.h"

#include <windows.h>
#include <winhttp.h>

#include <atomic>
#include <iterator>

namespace ghost::app {
namespace {

class Handle {
public:
    Handle(HINTERNET h = nullptr) : h_(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (h_) WinHttpCloseHandle(h_); }
    HINTERNET get() const { return h_; }
    explicit operator bool() const { return h_ != nullptr; }

private:
    HINTERNET h_;
};

void AllowHttp2(HINTERNET session) {
    DWORD protocols = 0x1;  // WINHTTP_PROTOCOL_FLAG_HTTP2
    WinHttpSetOption(session, 133 /* WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL */, &protocols, sizeof(protocols));
}

std::optional<std::string> ReadReply(HINTERNET request, size_t limit) {
    if (!WinHttpReceiveResponse(request, nullptr)) return std::nullopt;
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) || status != 200)
        return std::nullopt;
    std::string body;
    char buffer[16384];
    while (true) {
        DWORD got = 0;
        if (!WinHttpReadData(request, buffer, sizeof(buffer), &got)) return std::nullopt;
        if (got == 0) return body;
        if (body.size() + got > limit) return std::nullopt;
        body.append(buffer, got);
    }
}

}  // namespace

std::optional<std::string> HttpGet(const std::wstring& url, size_t limit) {
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return std::nullopt;
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength), path(parts.lpszUrlPath, parts.dwUrlPathLength);
    const Handle session(WinHttpOpen(L"Mozilla/5.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return std::nullopt;
    AllowHttp2(session.get());
    WinHttpSetTimeouts(session.get(), 10000, 10000, 10000, 30000);
    DWORD compression = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(session.get(), WINHTTP_OPTION_DECOMPRESSION, &compression, sizeof(compression));
    const Handle connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0));
    if (!connection) return std::nullopt;
    const Handle request(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
    if (!request || !WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) return std::nullopt;
    return ReadReply(request.get(), limit);
}

// ── DNS over HTTPS ───────────────────────────────────────────

namespace {
constexpr const wchar_t* kQuad9[] = {L"9.9.9.9", L"149.112.112.112", L"[2620:fe::fe]"};
constexpr const wchar_t* kCloudflare[] = {L"1.1.1.1", L"1.0.0.1", L"[2606:4700:4700::1111]"};
constexpr size_t kServers = std::size(kQuad9);
static_assert(std::size(kCloudflare) == kServers);
}  // namespace

struct DohClient::State {
    // Never through a proxy and without cookies; kept open between questions.
    Handle session{WinHttpOpen(L"Mozilla/5.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    HINTERNET connections[2][kServers] = {};
    std::atomic<bool> cloudflare{false};
    std::atomic<size_t> working{0};  // the server that answered last
    ~State() {
        for (auto& provider : connections)
            for (const HINTERNET c : provider)
                if (c) WinHttpCloseHandle(c);
    }
};

DohClient::DohClient() : state_(std::make_unique<State>()) {
    const HINTERNET session = state_->session.get();
    if (!session) return;
    AllowHttp2(session);
    WinHttpSetTimeouts(session, 3000, 3000, 3000, 4000);
    for (size_t i = 0; i < kServers; ++i) {
        state_->connections[0][i] = WinHttpConnect(session, kQuad9[i], INTERNET_DEFAULT_HTTPS_PORT, 0);
        state_->connections[1][i] = WinHttpConnect(session, kCloudflare[i], INTERNET_DEFAULT_HTTPS_PORT, 0);
    }
}
DohClient::~DohClient() = default;

void DohClient::UseCloudflare(bool on) { state_->cloudflare = on; }

std::optional<std::string> DohClient::Send(const std::string& query) {
    const auto& connections = state_->connections[state_->cloudflare ? 1 : 0];
    const size_t first = state_->working;
    for (size_t n = 0; n < kServers; ++n) {
        const size_t i = (first + n) % kServers;
        if (!connections[i]) continue;
        const Handle request(WinHttpOpenRequest(connections[i], L"POST", L"/dns-query", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        if (!request) continue;
        DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        WinHttpSetOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off));
        const auto size = static_cast<DWORD>(query.size());
        if (!WinHttpSendRequest(request.get(), L"Content-Type: application/dns-message\r\nAccept: application/dns-message", static_cast<DWORD>(-1),
                                const_cast<char*>(query.data()), size, size, 0))
            continue;
        if (auto reply = ReadReply(request.get(), 65535)) {
            state_->working = i;
            return reply;
        }
    }
    return std::nullopt;
}

bool SystemHasProxy() {
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG config{};
    if (!WinHttpGetIEProxyConfigForCurrentUser(&config)) return false;
    // "Detect automatically" is on by default almost everywhere, so it says nothing.
    const bool found = (config.lpszProxy && *config.lpszProxy) || (config.lpszAutoConfigUrl && *config.lpszAutoConfigUrl);
    for (const LPWSTR text : {config.lpszProxy, config.lpszProxyBypass, config.lpszAutoConfigUrl})
        if (text) GlobalFree(text);
    return found;
}

}  // namespace ghost::app
