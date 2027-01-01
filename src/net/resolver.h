#pragma once
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/dns.h"

namespace ghost::net {

// Turns names into addresses through DNS over HTTPS. Public names are never
// sent to the system's DNS unless UseSystem(true) was called.
class Resolver {
public:
    using Done = std::function<void(std::vector<dns::Address>)>;
    // Sends one DNS message and returns the reply. Blocks; called from several
    // threads at once. nullopt when no server could be reached.
    using Transport = std::function<std::optional<std::string>(const std::string& query)>;
    using SystemLookup = std::function<std::vector<dns::Address>(const std::string& host)>;
    struct Counts { int encrypted = 0, failed = 0, system = 0; };

    // `unreachable` runs on a worker thread when encrypted DNS can't be reached.
    Resolver(Transport transport, SystemLookup system, std::function<void()> unreachable);
    ~Resolver();  // does not wait for lookups that are still running
    Resolver(const Resolver&) = delete;
    Resolver& operator=(const Resolver&) = delete;

    // `done` runs on a worker thread, with no addresses on failure.
    void Resolve(std::string host, Done done);
    // Also forgets every answer, so call it when the DNS server changes.
    void UseSystem(bool on);
    Counts counts() const;

private:
    struct State;
    static void Work(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

std::vector<dns::Address> SystemResolve(const std::string& host);

}  // namespace ghost::net
