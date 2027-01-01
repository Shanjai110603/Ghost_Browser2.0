#include "DoHClient.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>

#include <curl/curl.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <sstream>

#pragma comment(lib, "ws2_32.lib")

namespace ghost::networking {

// ─── Constructor / Destructor ─────────────────────────────────────────────────

DoHClient::DoHClient() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

DoHClient::~DoHClient() {
    curl_global_cleanup();
}

// ─── Configuration ─────────────────────────────────────────────────────────────

void DoHClient::SetResolver(const std::string& url) {
    std::lock_guard lock(stats_mutex_);
    primary_resolver_url_ = url;
}

void DoHClient::AddFallback(const std::string& url) {
    std::lock_guard lock(stats_mutex_);
    fallback_urls_.push_back(url);
}

void DoHClient::FlushCache() {
    std::lock_guard lock(cache_mutex_);
    cache_.clear();
}

uint64_t DoHClient::CacheHits()   const {
    std::lock_guard lock(stats_mutex_); return cache_hits_;
}
uint64_t DoHClient::CacheMisses() const {
    std::lock_guard lock(stats_mutex_); return cache_misses_;
}
uint64_t DoHClient::QueryErrors() const {
    std::lock_guard lock(stats_mutex_); return query_errors_;
}

// ─── DNS wire-format builder ───────────────────────────────────────────────────

std::vector<uint8_t> DoHClient::BuildDnsQuery(
    const std::string& hostname, DnsRecordType type, uint16_t query_id)
{
    std::vector<uint8_t> msg;
    msg.reserve(512);

    // Header (12 bytes)
    msg.push_back(static_cast<uint8_t>(query_id >> 8));
    msg.push_back(static_cast<uint8_t>(query_id & 0xFF));
    msg.push_back(0x01); msg.push_back(0x00); // Flags: RD=1
    msg.push_back(0x00); msg.push_back(0x01); // QDCOUNT = 1
    msg.insert(msg.end(), 6, 0x00);            // AN/NS/ARCOUNT = 0

    // Question — encode hostname as DNS labels
    std::string label;
    std::string dotted = hostname + '.';
    for (char c : dotted) {
        if (c == '.') {
            msg.push_back(static_cast<uint8_t>(label.size()));
            msg.insert(msg.end(), label.begin(), label.end());
            label.clear();
        } else {
            label += c;
        }
    }
    msg.push_back(0x00); // root label

    uint16_t qtype = static_cast<uint16_t>(type);
    msg.push_back(static_cast<uint8_t>(qtype >> 8));
    msg.push_back(static_cast<uint8_t>(qtype & 0xFF));
    msg.push_back(0x00); msg.push_back(0x01); // QCLASS = IN

    return msg;
}

// ─── DNS wire-format parser ────────────────────────────────────────────────────

std::vector<DnsRecord> DoHClient::ParseDnsResponse(
    const std::vector<uint8_t>& resp, uint16_t expected_id)
{
    std::vector<DnsRecord> records;
    if (resp.size() < 12) return records;

    uint16_t resp_id = (static_cast<uint16_t>(resp[0]) << 8) | resp[1];
    if (resp_id != expected_id) return records;
    if (!(resp[2] & 0x80)) return records;   // QR bit must be 1 (response)
    if ((resp[3] & 0x0F) != 0) return records; // RCODE must be NOERROR

    uint16_t qdcount = (static_cast<uint16_t>(resp[6]) << 8) | resp[7]; // wait — DNS header layout
    // Correct DNS header layout:
    // [0-1] ID, [2-3] Flags, [4-5] QDCOUNT, [6-7] ANCOUNT, [8-9] NSCOUNT, [10-11] ARCOUNT
    qdcount = (static_cast<uint16_t>(resp[4]) << 8) | resp[5];
    uint16_t ancount = (static_cast<uint16_t>(resp[6]) << 8) | resp[7];
    if (ancount == 0) return records;

    size_t pos = 12; // start of question section

    // Helper: skip a DNS name (handles compression pointers)
    auto skip_name = [&](size_t& p) {
        while (p < resp.size()) {
            uint8_t len = resp[p];
            if (len == 0) { p++; return; }
            if ((len & 0xC0) == 0xC0) { p += 2; return; } // compression pointer
            p += 1 + len;
        }
    };

    // Skip question section
    for (uint16_t q = 0; q < qdcount && pos < resp.size(); q++) {
        skip_name(pos);
        pos += 4; // QTYPE + QCLASS
    }

    // Parse answer records
    for (uint16_t i = 0; i < ancount && pos < resp.size(); i++) {
        skip_name(pos);
        if (pos + 10 > resp.size()) break;

        uint16_t rtype  = (static_cast<uint16_t>(resp[pos]) << 8) | resp[pos+1]; pos += 2;
        pos += 2; // CLASS
        uint32_t ttl    = (static_cast<uint32_t>(resp[pos])   << 24) |
                           (static_cast<uint32_t>(resp[pos+1]) << 16) |
                           (static_cast<uint32_t>(resp[pos+2]) << 8)  |
                            static_cast<uint32_t>(resp[pos+3]);        pos += 4;
        uint16_t rdlen  = (static_cast<uint16_t>(resp[pos]) << 8) | resp[pos+1]; pos += 2;

        if (rtype == 1 && rdlen == 4 && pos + 4 <= resp.size()) {
            // A record
            char addr[INET_ADDRSTRLEN] = {};
            snprintf(addr, sizeof(addr), "%u.%u.%u.%u",
                     resp[pos], resp[pos+1], resp[pos+2], resp[pos+3]);
            records.push_back({addr, DnsRecordType::A, ttl});
        } else if (rtype == 28 && rdlen == 16 && pos + 16 <= resp.size()) {
            // AAAA record
            struct in6_addr in6{};
            memcpy(in6.s6_addr, &resp[pos], 16);
            char addr[INET6_ADDRSTRLEN] = {};
            inet_ntop(AF_INET6, &in6, addr, sizeof(addr));
            records.push_back({addr, DnsRecordType::AAAA, ttl});
        }
        pos += rdlen;
    }

    return records;
}

// ─── libcurl HTTP POST ─────────────────────────────────────────────────────────

namespace {
size_t CurlWriteCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* buf = static_cast<std::vector<uint8_t>*>(userdata);
    buf->insert(buf->end(), ptr, ptr + size * nmemb);
    return size * nmemb;
}
} // namespace

std::vector<uint8_t> DoHClient::SendDoHRequest(
    const std::string& resolver_url,
    const std::vector<uint8_t>& dns_query)
{
    CURL* curl = curl_easy_init();
    if (!curl) return {};

    std::vector<uint8_t> response_buf;
    response_buf.reserve(512);

    curl_easy_setopt(curl, CURLOPT_URL,           resolver_url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST,           1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS,     dns_query.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,  static_cast<long>(dns_query.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  CurlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &response_buf);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,     3000L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION,     CURL_SSLVERSION_TLSv1_3);
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION,   CURL_HTTP_VERSION_2TLS);
    // Suppress default User-Agent (privacy)
    curl_easy_setopt(curl, CURLOPT_USERAGENT,      "");

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/dns-message");
    headers = curl_slist_append(headers, "Accept: application/dns-message");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    CURLcode res = curl_easy_perform(curl);

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || http_code != 200) {
        spdlog::warn("DoH request failed: url={} curl_code={} http={}",
                     resolver_url, static_cast<int>(res), http_code);
        return {};
    }

    return response_buf;
}

// ─── Cache operations ─────────────────────────────────────────────────────────

std::optional<std::vector<DnsRecord>> DoHClient::LookupCache(
    const std::string& hostname)
{
    std::lock_guard lock(cache_mutex_);
    auto it = cache_.find(hostname);
    if (it == cache_.end()) return std::nullopt;
    if (std::chrono::steady_clock::now() >= it->second.expires_at) {
        cache_.erase(it);
        return std::nullopt;
    }
    return it->second.records;
}

void DoHClient::InsertCache(const std::string& hostname,
                             const std::vector<DnsRecord>& records)
{
    std::lock_guard lock(cache_mutex_);
    if (cache_.size() >= kMaxCacheSize) {
        // Evict the entry with the earliest expiry
        auto oldest = std::min_element(cache_.begin(), cache_.end(),
            [](const auto& a, const auto& b) {
                return a.second.expires_at < b.second.expires_at;
            });
        if (oldest != cache_.end()) cache_.erase(oldest);
    }

    uint32_t min_ttl = records.empty() ? 60u : records[0].ttl_seconds;
    for (const auto& r : records) min_ttl = std::min(min_ttl, r.ttl_seconds);
    min_ttl = std::max(min_ttl, 1u); // never store with 0s TTL

    cache_[hostname] = {
        records,
        std::chrono::steady_clock::now() + std::chrono::seconds(min_ttl)
    };
}

void DoHClient::InjectCacheEntry(const std::string& hostname,
                                  std::vector<DnsRecord> records,
                                  uint32_t ttl_seconds)
{
    InsertCache(hostname, records);
    // Override expiry
    std::lock_guard lock(cache_mutex_);
    auto it = cache_.find(hostname);
    if (it != cache_.end()) {
        it->second.expires_at =
            std::chrono::steady_clock::now() + std::chrono::seconds(ttl_seconds);
    }
}

// ─── Public Resolve ───────────────────────────────────────────────────────────

std::vector<DnsRecord> DoHClient::Resolve(const std::string& hostname) {
    // 1. Cache lookup
    {
        auto cached = LookupCache(hostname);
        if (cached.has_value()) {
            std::lock_guard lock(stats_mutex_);
            cache_hits_++;
            return *cached;
        }
    }
    {
        std::lock_guard lock(stats_mutex_);
        cache_misses_++;
    }

    // 2. Build A and AAAA queries with random IDs
    uint16_t id_a    = static_cast<uint16_t>((GetTickCount64() & 0xFFFF) | 1);
    uint16_t id_aaaa = static_cast<uint16_t>(id_a ^ 0x5555);
    auto q_a    = BuildDnsQuery(hostname, DnsRecordType::A,    id_a);
    auto q_aaaa = BuildDnsQuery(hostname, DnsRecordType::AAAA, id_aaaa);

    // 3. Try resolvers in order
    std::vector<std::string> chain = {primary_resolver_url_};
    chain.insert(chain.end(), fallback_urls_.begin(), fallback_urls_.end());

    for (const auto& resolver : chain) {
        std::vector<DnsRecord> all;

        auto resp_a = SendDoHRequest(resolver, q_a);
        if (!resp_a.empty()) {
            auto recs = ParseDnsResponse(resp_a, id_a);
            all.insert(all.end(), recs.begin(), recs.end());
        }

        auto resp_aaaa = SendDoHRequest(resolver, q_aaaa);
        if (!resp_aaaa.empty()) {
            auto recs = ParseDnsResponse(resp_aaaa, id_aaaa);
            all.insert(all.end(), recs.begin(), recs.end());
        }

        if (!all.empty()) {
            InsertCache(hostname, all);
            spdlog::debug("DoH resolved {}: {} records via {}", hostname,
                          all.size(), resolver);
            return all;
        }
        spdlog::warn("DoH resolver {} failed for {}, trying next", resolver, hostname);
    }

    {
        std::lock_guard lock(stats_mutex_);
        query_errors_++;
    }
    spdlog::error("DoH: all resolvers failed for {}", hostname);
    return {};
}

std::vector<std::string> DoHClient::ResolveA(const std::string& hostname) {
    auto records = Resolve(hostname);
    std::vector<std::string> addrs;
    for (const auto& r : records) {
        if (r.type == DnsRecordType::A) addrs.push_back(r.address);
    }
    return addrs;
}

} // namespace ghost::networking