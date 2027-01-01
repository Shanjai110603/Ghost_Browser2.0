#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghost {

// Messages to and from the sign-in script (ui/inject/login.js), which runs in a
// world of its own inside web pages.
inline constexpr char kLoginBinding[] = "ghostLogin";

std::string IsolatedWorldRequest(std::string_view frame_tree_reply);  // empty if malformed
std::optional<int64_t> ParseWorld(std::string_view reply);
std::string BindingRequest(int64_t world);
std::string CallRequest(int64_t world, std::string_view function, const std::vector<std::string>& arguments);
std::string ParseCallResult(std::string_view reply);

struct LoginEvent {
    bool done = false;  // the form sent earlier has gone away
    std::string origin, username, password;
};
// The world has to be the one the browser set up for the page shown now.
std::optional<LoginEvent> ParseLoginEvent(std::string_view event, int64_t world);

}  // namespace ghost
