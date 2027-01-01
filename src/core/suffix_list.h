#pragma once
#include <string>
#include <string_view>
#include <unordered_set>

namespace ghost {

// The Public Suffix List: tells which domains belong to one owner, so that
// "a.example.co.uk" and "b.example.co.uk" are one site but two ".co.uk"
// domains are not.
class SuffixList {
public:
    SuffixList() = default;
    // Takes every double-quoted string in `text` as one rule.
    explicit SuffixList(std::string_view text);
    // The registrable domain of a lower-case host. IP addresses and unknown
    // names are returned unchanged.
    std::string_view SiteOf(std::string_view host) const;
    size_t size() const { return rules_.size(); }

private:
    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
    };
    std::unordered_set<std::string, Hash, std::equal_to<>> rules_;
};

// True if `host` is `domain` or one of its subdomains.
bool IsWithin(std::string_view host, std::string_view domain);

}  // namespace ghost
