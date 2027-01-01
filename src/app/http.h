#pragma once
#include <memory>
#include <optional>
#include <string>

namespace ghost::app {

// Downloads a small file. Blocks, so never call it on the UI thread. Returns
// nothing unless the server answered 200 and the body is within `limit`.
std::optional<std::string> HttpGet(const std::wstring& url, size_t limit);

// Sends DNS messages to a DNS-over-HTTPS server. Servers are addressed by IP,
// so that nothing has to be looked up first. Usable from several threads.
class DohClient {
public:
    DohClient();
    ~DohClient();
    DohClient(const DohClient&) = delete;
    DohClient& operator=(const DohClient&) = delete;

    void UseCloudflare(bool on);  // otherwise Quad9
    std::optional<std::string> Send(const std::string& query);

private:
    struct State;
    std::unique_ptr<State> state_;
};

// True if Windows sends this user's web traffic through a proxy.
bool SystemHasProxy();

}  // namespace ghost::app
