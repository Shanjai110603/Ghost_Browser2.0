#pragma once
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <optional>
#include <regex>

namespace ghost::networking {

enum class ResourceType : uint8_t {
    UNKNOWN,
    SCRIPT,
    IMAGE,
    STYLESHEET,
    OBJECT,
    XMLHTTPREQUEST,
    SUBDOCUMENT,
    DOCUMENT,
    FONT,
    WEBSOCKET,
    OTHER,
};

struct FilterRule {
    std::string pattern;
    bool is_exception     = false; // @@ prefix
    bool third_party_only = false; // $third-party
    bool first_party_only = false; // $first-party (or ~third-party)

    std::unordered_set<ResourceType> resource_types; // empty = all types
    std::unordered_set<std::string>  domains;         // $domain=  include
    std::unordered_set<std::string>  excl_domains;    // $domain=~ exclude

    bool        is_domain_anchor = false; // starts with ||
    std::string domain_anchor;            // the extracted domain
    bool        is_regex         = false;
    std::string regex_pattern;            // converted from Adblock pattern
};

class BlocklistEngine {
public:
    BlocklistEngine() = default;

    // Load rules from an Adblock Plus / uBlock Origin format file.
    // Can be called multiple times — rules accumulate.
    // Returns number of rules loaded from this file.
    size_t LoadList(const std::filesystem::path& path);

    // Returns true if this request should be blocked.
    bool ShouldBlock(const std::string& request_url,
                     const std::string& page_url,
                     ResourceType       type) const;

    size_t RuleCount()        const { return rules_.size(); }
    size_t DomainAnchorCount() const { return domain_trie_.size(); }

    void Clear();

private:
    static std::optional<FilterRule> ParseRule(const std::string& line);
    static std::string ExtractHost(const std::string& url);
    static bool IsThirdParty(const std::string& req_host,
                              const std::string& page_host);

    // Key: reversed domain string (e.g. "moc.elgoog.www" for "www.google.com")
    // Value: index into rules_
    std::unordered_map<std::string, size_t> domain_trie_;

    std::vector<FilterRule> rules_;
};

} // namespace ghost::networking