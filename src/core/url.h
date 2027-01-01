#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace ghost::url {

enum class InputKind {
    Empty,     // nothing typed
    Navigate,  // `url` is ready to load
    Search,    // `url` is a search results page
    Blocked,   // a scheme the address bar refuses, such as javascript:
};

struct ResolvedInput {
    InputKind kind = InputKind::Empty;
    std::string url;
};

// Search template: "%s" is replaced with the percent-encoded query.
inline constexpr std::string_view kDefaultSearch = "https://duckduckgo.com/?q=%s";

// Turns what the user typed into something to load.
ResolvedInput ResolveInput(std::string_view input, std::string_view search_template = kDefaultSearch);

std::string PercentEncode(std::string_view text);

// Lower-case scheme without ':', or empty.
std::string SchemeOf(std::string_view url);
// Lower-case host without credentials or port, or empty.
std::string HostOf(std::string_view url);
// scheme://host[:port], or empty for URLs without a host.
std::string OriginOf(std::string_view url);

// http or https with a valid host. Used for URLs from other programs and from
// the saved session, which must not be able to open anything else.
bool IsWebUrl(std::string_view url);

// Addresses that exist only inside Tor.
bool IsOnion(std::string_view host);

}  // namespace ghost::url
