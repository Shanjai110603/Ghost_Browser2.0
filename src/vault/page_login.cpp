#include "vault/page_login.h"

#include <nlohmann/json.hpp>

#include "vault/vault.h"

namespace ghost {
namespace {
using nlohmann::json;
std::string Dump(const json& doc) { return doc.dump(-1, ' ', false, json::error_handler_t::replace); }
const json* At(const json& doc, const char* path) {
    const json::json_pointer pointer(path);
    return doc.is_object() && doc.contains(pointer) ? &doc[pointer] : nullptr;
}
std::string TextAt(const json& doc, const char* path) {
    const auto* v = At(doc, path);
    return v && v->is_string() ? v->get<std::string>() : std::string();
}
json Parse(std::string_view text) { return json::parse(text, nullptr, false); }
}  // namespace

std::string IsolatedWorldRequest(std::string_view reply) {
    const auto frame = TextAt(Parse(reply), "/frameTree/frame/id");
    return frame.empty() ? std::string() : Dump({{"frameId", frame}, {"worldName", "ghost"}});
}

std::optional<int64_t> ParseWorld(std::string_view reply) {
    const auto doc = Parse(reply);
    const auto* id = At(doc, "/executionContextId");
    return id && id->is_number_integer() ? std::optional(id->get<int64_t>()) : std::nullopt;
}

std::string BindingRequest(int64_t world) { return Dump({{"name", kLoginBinding}, {"executionContextId", world}}); }

std::string CallRequest(int64_t world, std::string_view function, const std::vector<std::string>& arguments) {
    json list = json::array();
    for (const auto& a : arguments) list.push_back({{"value", a}});
    return Dump({{"executionContextId", world}, {"functionDeclaration", std::string(function)}, {"arguments", list}, {"returnByValue", true}});
}

std::string ParseCallResult(std::string_view reply) { return TextAt(Parse(reply), "/result/value"); }

std::optional<LoginEvent> ParseLoginEvent(std::string_view event, int64_t world) {
    const auto doc = Parse(event);
    const auto* id = At(doc, "/executionContextId");
    if (TextAt(doc, "/name") != kLoginBinding || !id || *id != world) return std::nullopt;
    const auto payload = Parse(TextAt(doc, "/payload"));
    const auto step = TextAt(payload, "/step");
    LoginEvent out;
    out.done = step == "done";
    if (out.done) return out;
    out.origin = TextAt(payload, "/origin");
    out.username = TextAt(payload, "/username");
    out.password = TextAt(payload, "/password");
    if (step != "attempt" || out.origin.empty() || LoginOrigin(out.origin) != out.origin || out.password.empty() || out.password.size() > 1000 || out.username.size() > 1000) return std::nullopt;
    return out;
}

}  // namespace ghost
