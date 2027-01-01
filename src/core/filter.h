#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/suffix_list.h"

namespace ghost {

// What a request is for. Bits, because one rule can cover several.
enum RequestType : uint32_t {
    kScript = 1, kImage = 2, kStyle = 4, kXhr = 8, kSubdocument = 16, kWebSocket = 32, kMedia = 64, kFont = 128, kObject = 256, kPing = 512, kOther = 1024,
    kAnyRequest = 2047,
    // Exceptions for a whole page rather than for one request.
    kPageAll = 2048, kPageHiding = 4096, kPageGenericHiding = 8192, kPageGenericBlocking = 16384,
};

struct FilterRequest {
    std::string_view url;
    std::string_view page_host;  // site in the address bar
    uint32_t type = kOther;
    uint32_t page_flags = 0;     // from PageFlags()
};

// Ad and tracker rules in Adblock Plus syntax, as used by EasyList and
// EasyPrivacy. Immutable once the lists are added, so threads can share it.
// Rules it does not fully understand are dropped, never guessed.
class FilterEngine {
public:
    explicit FilterEngine(SuffixList suffixes) : suffixes_(std::move(suffixes)) {}
    void AddList(std::string_view text);

    bool ShouldBlock(const FilterRequest& request) const;
    // Page-wide exceptions for a page, as RequestType bits.
    uint32_t PageFlags(std::string_view page_url) const;
    // Style sheet that hides ad boxes on a page.
    std::string HidingCss(std::string_view page_host, uint32_t page_flags) const;

    const SuffixList& suffixes() const { return suffixes_; }
    size_t rule_count() const { return rules_.size() + selectors_.size(); }
    size_t dropped_count() const { return dropped_; }

private:
    struct Rule {
        std::string pattern;
        std::vector<std::string> only_on, not_on;  // page domains
        uint32_t types = kAnyRequest;
        int8_t party = 0;  // 1 third-party only, -1 first-party only
        bool host_anchor = false, start_anchor = false, end_anchor = false;
        bool match_case = false, important = false;
    };
    using Index = std::unordered_map<uint32_t, std::vector<uint32_t>>;
    struct Context;

    bool AddNetworkRule(std::string_view line);
    bool AddHidingRule(std::string_view domains, std::string_view selector, bool exception);
    bool Applies(const Rule& rule, const Context& c) const;
    bool AnyMatch(const Index& index, const Context& c) const;
    static bool PatternMatches(const Rule& rule, std::string_view url, size_t host_start, size_t host_end);

    SuffixList suffixes_;
    std::vector<Rule> rules_;
    Index block_, important_, allow_;
    std::unordered_map<uint32_t, uint32_t> token_use_;

    std::vector<std::string> selectors_;
    std::unordered_map<std::string, uint32_t> selector_ids_;
    std::vector<uint32_t> generic_;
    std::unordered_map<std::string, std::vector<uint32_t>> show_on_, hide_on_;  // page domain -> selectors
    size_t dropped_ = 0;
};

// A complete filter list rather than an error page or half a download.
bool LooksLikeFilterList(std::string_view text);

}  // namespace ghost
