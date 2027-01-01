#pragma once
#include <string>
#include <vector>
#include <optional>
#include <mutex>
#include <unordered_map>
#include <chrono>
#include <cstdint>

namespace ghost::networking {

enum class DnsRecordType : uint16_t {
    A     = 1,
    CNAME = 5,
    AAAA  = 28,
};

struct DnsRecord {
    std::string   address;      // IPv4 or IPv6 string
    DnsRecordType type;
    uint32_t      ttl_seconds;
};

struct DnsCacheEntry {
    std::vector<DnsRecord>                  records;
    std::chrono::steady_clock::time_point   expires_at;
};

class DoHClient {
public:
    DoHClient();
    ~DoHClient();

    // Set primary resolver URL. Default: Cloudflare. Must be called before Resolve().
    void SetResolver(const std::string& url);
    // Add fallback resolver tried in order if primary fails.
    void AddFallback(const std::string& url);

    // Thread-safe resolve. Blocks until resolved or all resolvers fail.
    // Returns empty on total failure.
    std::vector<DnsRecord> Resolve(const std::string& hostname);

    // Convenience: IPv4 addresses only.
    std::vector<std::string> ResolveA(const std::string& hostname);

    // Pre-populate cache (for testing).
    void InjectCacheEntry(const std::string& hostname,
                          std::vector<DnsRecord> records,
                          uint32_t ttl_seconds);

    void     FlushCache();
    uint64_t CacheHits()   const;
    uint64_t CacheMisses() const;
    uint64_t QueryErrors() const;

    static constexpr const char* kCloudflareUrl = "https://1.1.1.1/dns-query";
    static constexpr const char* kGoogleUrl     = "https://8.8.8.8/dns-query";
    static constexpr const char* kQuad9Url      = "https://9.9.9.9/dns-query";
    static constexpr size_t      kMaxCacheSize   = 512;

private:
    static std::vector<uint8_t> BuildDnsQuery(
        const std::string& hostname, DnsRecordType type, uint16_t query_id);

    static std::vector<DnsRecord> ParseDnsResponse(
        const std::vector<uint8_t>& response, uint16_t expected_query_id);

    std::vector<uint8_t> SendDoHRequest(
        const std::string& resolver_url,
        const std::vector<uint8_t>& dns_query);

    std::optional<std::vector<DnsRecord>> LookupCache(const std::string& hostname);

    void InsertCache(const std::string& hostname,
                     const std::vector<DnsRecord>& records);

    std::string              primary_resolver_url_{kCloudflareUrl};
    std::vector<std::string> fallback_urls_{kGoogleUrl, kQuad9Url};

    mutable std::mutex cache_mutex_;
    std::unordered_map<std::string, DnsCacheEntry> cache_;

    mutable std::mutex stats_mutex_;
    uint64_t cache_hits_   = 0;
    uint64_t cache_misses_ = 0;
    uint64_t query_errors_ = 0;
};

} // namespace ghost::networking