#include "net/resolver.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "net/sockets.h"

namespace ghost::net {
namespace {
using Clock = std::chrono::steady_clock;
constexpr int kThreads = 8;
constexpr size_t kMaxCache = 4096;
}  // namespace

struct Resolver::State : std::enable_shared_from_this<State> {
    Transport transport;
    SystemLookup system_lookup;
    std::function<void()> unreachable;

    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::function<void()>> tasks;
    bool stop = false;
    bool use_system = false;
    struct Cached { std::vector<dns::Address> addresses; Clock::time_point until; };
    std::unordered_map<std::string, Cached> cache;
    std::unordered_map<std::string, std::vector<Done>> waiting;
    std::atomic<int> encrypted{0}, failed{0}, system{0};

    void Submit(std::function<void()> task) {
        {
            std::lock_guard lock(mutex);
            tasks.push_back(std::move(task));
        }
        wake.notify_one();
    }

    void Finish(const std::string& host, const std::vector<dns::Address>& addresses, std::optional<uint32_t> ttl) {
        std::vector<Done> done;
        {
            std::lock_guard lock(mutex);
            if (stop) return;
            if (ttl) {
                if (cache.size() >= kMaxCache) cache.clear();
                cache[host] = {addresses, Clock::now() + std::chrono::seconds(std::clamp<uint32_t>(*ttl, 30, 3600))};
            }
            const auto it = waiting.find(host);
            if (it == waiting.end()) return;
            done = std::move(it->second);
            waiting.erase(it);
        }
        for (auto& d : done) d(addresses);
    }

    // IPv4 and IPv6 are asked for at the same time; the last one to finish
    // delivers both.
    struct Pair {
        std::mutex mutex;
        std::vector<dns::Address> found[2];
        uint32_t ttl = 3600;
        int left = 2, answered = 0;
    };
    void Lookup(const std::string& host) {
        const auto pair = std::make_shared<Pair>();
        for (const int i : {0, 1})
            Submit([self = shared_from_this(), pair, host, i] {
                const auto type = i == 0 ? dns::Type::AAAA : dns::Type::A;
                const auto reply = self->transport(dns::BuildQuery(host, type));
                auto answer = reply ? dns::ParseResponse(*reply, type) : std::nullopt;
                std::lock_guard lock(pair->mutex);
                if (answer) {
                    ++pair->answered;
                    pair->ttl = std::min(pair->ttl, answer->addresses.empty() ? 30 : answer->ttl);
                    // A public name must not lead into the home network, or a
                    // website could attack the router (DNS rebinding).
                    std::erase_if(answer->addresses, dns::IsPrivateAddress);
                    pair->found[i] = std::move(answer->addresses);
                }
                if (!reply) ++self->failed;
                if (--pair->left > 0) return;
                if (pair->answered == 0) {
                    self->Finish(host, {}, std::nullopt);
                    if (!reply && self->unreachable) self->unreachable();
                    return;
                }
                ++self->encrypted;
                // Alternate, so a broken IPv6 connection costs only one attempt.
                std::vector<dns::Address> all;
                for (size_t n = 0; n < std::max(pair->found[0].size(), pair->found[1].size()); ++n)
                    for (const auto& list : pair->found)
                        if (n < list.size()) all.push_back(list[n]);
                self->Finish(host, all, pair->ttl);
            });
    }
};

Resolver::Resolver(Transport transport, SystemLookup system, std::function<void()> unreachable) : state_(std::make_shared<State>()) {
    state_->transport = std::move(transport);
    state_->system_lookup = std::move(system);
    state_->unreachable = std::move(unreachable);
    for (int i = 0; i < kThreads; ++i) std::thread(Work, state_).detach();
}

Resolver::~Resolver() {
    {
        std::lock_guard lock(state_->mutex);
        state_->stop = true;
        state_->tasks.clear();
        state_->waiting.clear();
    }
    state_->wake.notify_all();
}

void Resolver::Work(std::shared_ptr<State> state) {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock lock(state->mutex);
            state->wake.wait(lock, [&] { return state->stop || !state->tasks.empty(); });
            if (state->stop) return;
            task = std::move(state->tasks.front());
            state->tasks.pop_front();
        }
        task();
    }
}

void Resolver::Resolve(std::string host, Done done) {
    for (char& c : host)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    while (host.ends_with('.')) host.pop_back();
    // .onion addresses only exist inside Tor. Asking anyone else would only
    // tell them about the visit.
    if (host.empty() || host.size() > 253 || host.ends_with(".onion") || host == "onion") return done({});
    std::vector<dns::Address> cached;
    bool system = false;
    {
        std::lock_guard lock(state_->mutex);
        const auto it = state_->cache.find(host);
        if (it != state_->cache.end() && it->second.until > Clock::now()) {
            cached = it->second.addresses;
        } else {
            auto& waiting = state_->waiting[host];
            waiting.push_back(std::move(done));
            if (waiting.size() > 1) return;  // already being looked up
            system = state_->use_system || dns::IsLocalName(host);
            done = nullptr;
        }
    }
    if (done) return done(std::move(cached));
    if (!system) return state_->Lookup(host);
    state_->Submit([state = state_, host] {
        ++state->system;
        state->Finish(host, state->system_lookup(host), std::nullopt);
    });
}

void Resolver::UseSystem(bool on) {
    std::lock_guard lock(state_->mutex);
    state_->use_system = on;
    state_->cache.clear();
}

Resolver::Counts Resolver::counts() const { return {state_->encrypted, state_->failed, state_->system}; }

std::vector<dns::Address> SystemResolve(const std::string& host) {
    std::vector<dns::Address> out;
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &found) != 0) return out;
    for (const auto* i = found; i && out.size() < 16; i = i->ai_next) {
        dns::Address a;
        if (i->ai_family == AF_INET) {
            std::copy_n(reinterpret_cast<const uint8_t*>(&reinterpret_cast<const sockaddr_in*>(i->ai_addr)->sin_addr), 4, a.bytes.begin());
        } else if (i->ai_family == AF_INET6) {
            a.v6 = true;
            std::copy_n(reinterpret_cast<const uint8_t*>(&reinterpret_cast<const sockaddr_in6*>(i->ai_addr)->sin6_addr), 16, a.bytes.begin());
        } else {
            continue;
        }
        out.push_back(a);
    }
    freeaddrinfo(found);
    return out;
}

}  // namespace ghost::net
