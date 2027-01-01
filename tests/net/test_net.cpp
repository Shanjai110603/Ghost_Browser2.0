#include <doctest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <string>
#include <thread>
#include <vector>

#include "core/dns.h"
#include "net/resolver.h"
#include "net/sockets.h"
#include "net/socks_proxy.h"

using namespace ghost;
using namespace ghost::net;
using namespace std::chrono_literals;

namespace {

dns::Address V4(int a, int b, int c, int d) {
    dns::Address x;
    x.bytes = {static_cast<uint8_t>(a), static_cast<uint8_t>(b), static_cast<uint8_t>(c), static_cast<uint8_t>(d)};
    return x;
}
// A reply to `query` with the given IPv4 address, or none for AAAA.
std::string Reply(const std::string& query, dns::Address a) {
    size_t end = 12;
    while (query[end]) end += static_cast<size_t>(query[end]) + 1;
    const bool is_a = query[end + 2] == 1;
    std::string r = query.substr(0, end + 5);
    r[2] = '\x81';
    r[3] = '\x80';
    r[7] = is_a ? 1 : 0;
    r[11] = 0;
    if (is_a) r += std::string("\xc0\x0c\0\1\0\1\0\0\0\x3c\0\4", 12) + std::string(a.bytes.begin(), a.bytes.begin() + 4);
    return r;
}
std::string NameIn(const std::string& query) {
    std::string out;
    for (size_t at = 12; query[at]; at += static_cast<size_t>(query[at]) + 1) out += (out.empty() ? "" : ".") + query.substr(at + 1, static_cast<size_t>(query[at]));
    return out;
}
std::vector<dns::Address> Wait(Resolver& r, const std::string& host) {
    std::promise<std::vector<dns::Address>> p;
    auto f = p.get_future();
    r.Resolve(host, [&](std::vector<dns::Address> a) { p.set_value(std::move(a)); });
    REQUIRE(f.wait_for(5s) == std::future_status::ready);
    return f.get();
}

// Sends back everything it gets, in capitals, until the client stops sending.
struct EchoServer {
    Socket listener = kNoSocket;
    uint16_t port = 0;
    std::thread thread;
    EchoServer() {
        StartSockets();
        listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(a);
        REQUIRE(bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
        listen(listener, 64);
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &size);
        port = ntohs(a.sin_port);
        thread = std::thread([this] {
            std::vector<std::thread> clients;
            while (true) {
                const Socket s = accept(listener, nullptr, nullptr);
                if (s == kNoSocket) break;
                char first = 0;
                if (recv(s, &first, 1, MSG_PEEK) == 1 && first == '!') { CloseSocket(s); break; }
                clients.emplace_back([s] {
                    char data[8192];
                    for (;;) {
                        const auto n = recv(s, data, sizeof(data), 0);
                        if (n <= 0) break;
                        for (int i = 0; i < static_cast<int>(n); ++i) if (data[i] >= 'a' && data[i] <= 'z') data[i] = static_cast<char>(data[i] - 32);
                        for (int at = 0; at < static_cast<int>(n);) {
                            const auto w = send(s, data + at, static_cast<IoSize>(n - at), kSendFlags);
                            if (w <= 0) break;
                            at += static_cast<int>(w);
                        }
                    }
                    CloseSocket(s);
                });
            }
            for (auto& t : clients) t.join();
        });
    }
    ~EchoServer();
};
Socket Dial(uint16_t port) {
    const Socket s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(port);
    REQUIRE(connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
#ifndef _WIN32
    timeval limit{10, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit));
#endif
    return s;
}
EchoServer::~EchoServer() {
    const Socket s = Dial(port);
    send(s, "!", 1, kSendFlags);
    thread.join();
    CloseSocket(s);
    CloseSocket(listener);
}
void Send(Socket s, const std::string& data) {
    for (size_t at = 0; at < data.size();) {
        const auto n = send(s, data.data() + at, static_cast<IoSize>(data.size() - at), kSendFlags);
        if (n <= 0) return;
        at += static_cast<size_t>(n);
    }
}
std::string Receive(Socket s, size_t want) {
    std::string out;
    char data[8192];
    while (out.size() < want) {
        const auto n = recv(s, data, static_cast<IoSize>(std::min(sizeof(data), want - out.size())), 0);
        if (n <= 0) break;
        out.append(data, static_cast<size_t>(n));
    }
    return out;
}
std::string ConnectTo(const std::string& host, uint16_t port) {
    return std::string("\5\1\0\3", 4) + static_cast<char>(host.size()) + host + static_cast<char>(port >> 8) + static_cast<char>(port & 255);
}

}  // namespace

TEST_CASE("DNS messages") {
    const auto q = dns::BuildQuery("www.example.com", dns::Type::A);
    CHECK(q.size() % 128 == 0);
    CHECK(dns::BuildQuery("a.test", dns::Type::AAAA).size() == q.size());
    CHECK(dns::BuildQuery("a..b", dns::Type::A).empty());
    CHECK(dns::BuildQuery(std::string(64, 'a') + ".com", dns::Type::A).empty());
    const auto a = dns::ParseResponse(Reply(q, V4(1, 2, 3, 4)), dns::Type::A);
    REQUIRE(a);
    REQUIRE(a->addresses.size() == 1);
    CHECK(a->addresses[0] == V4(1, 2, 3, 4));
    CHECK(a->ttl == 60);
    CHECK(!dns::ParseResponse(q, dns::Type::A));  // a query is not an answer
    CHECK(!dns::ParseResponse("", dns::Type::A));
}

TEST_CASE("private addresses and local names") {
    for (const auto& a : {V4(10, 0, 0, 1), V4(127, 0, 0, 1), V4(192, 168, 1, 1), V4(172, 31, 0, 1), V4(169, 254, 1, 1), V4(100, 64, 0, 1), V4(0, 0, 0, 0)}) CHECK(dns::IsPrivateAddress(a));
    for (const auto& a : {V4(1, 1, 1, 1), V4(172, 32, 0, 1), V4(100, 128, 0, 1), V4(193, 168, 1, 1)}) CHECK(!dns::IsPrivateAddress(a));
    dns::Address v6;
    v6.v6 = true;
    CHECK(dns::IsPrivateAddress(v6));
    v6.bytes = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 192, 168, 0, 1};
    CHECK(dns::IsPrivateAddress(v6));
    v6.bytes = {0x26, 6, 0x47};
    CHECK(!dns::IsPrivateAddress(v6));
    CHECK(dns::IsLocalName("printer"));
    CHECK(dns::IsLocalName("nas.local"));
    CHECK(!dns::IsLocalName("example.com"));
    CHECK(!dns::IsLocalName("notlocal.com"));
}

TEST_CASE("resolver: public names never reach the system DNS") {
    std::atomic<int> asked{0}, system{0}, unreachable{0};
    std::atomic<bool> online{true};
    Resolver r(
        [&](const std::string& q) -> std::optional<std::string> {
            ++asked;
            if (!online) return std::nullopt;
            return Reply(q, NameIn(q) == "rebind.test" ? V4(192, 168, 0, 1) : V4(9, 8, 7, 6));
        },
        [&](const std::string&) { ++system; return std::vector{V4(192, 168, 0, 5)}; }, [&] { ++unreachable; });
    CHECK(Wait(r, "Example.COM.") == std::vector{V4(9, 8, 7, 6)});
    CHECK(asked == 2);
    CHECK(Wait(r, "example.com").size() == 1);  // from the cache
    CHECK(asked == 2);
    CHECK(Wait(r, "rebind.test").empty());
    CHECK(system == 0);
    CHECK(Wait(r, "printer").size() == 1);
    CHECK(system == 1);
    online = false;
    CHECK(Wait(r, "offline.test").empty());
    std::this_thread::sleep_for(50ms);
    CHECK(unreachable == 1);
    CHECK(system == 1);  // no silent fallback
    r.UseSystem(true);
    CHECK(Wait(r, "offline.test").size() == 1);
    CHECK(system == 2);
    online = true;
    r.UseSystem(false);
    CHECK(Wait(r, "offline.test") == std::vector{V4(9, 8, 7, 6)});
    CHECK(system == 2);
}

TEST_CASE("proxy: names, large transfers, half-close, failures") {
    EchoServer echo;
    std::atomic<int> lookups{0};
    SocksProxy proxy([&](const std::string& host, SocksProxy::Done done) {
        ++lookups;
        // The first address does not answer, the second one does.
        if (host == "echo.test") std::thread([done] { done({V4(127, 0, 0, 2), V4(127, 0, 0, 1)}); }).detach();
        else done({});
    });
    REQUIRE(proxy.Start());

    const auto transfer = [&](const std::string& prefix) {
        const Socket s = Dial(proxy.port());
        Send(s, std::string("\5\1\0", 3));
        REQUIRE(Receive(s, 2) == std::string("\5\0", 2));
        // Early data right behind the request must arrive too.
        Send(s, ConnectTo("echo.test", echo.port) + prefix);
        const auto reply = Receive(s, 10);
        REQUIRE(reply.size() == 10);
        REQUIRE(reply[1] == 0);
        const std::string body(300000, 'q');
        std::thread sender([&] { Send(s, body); shutdown(s, kShutdownSend); });
        const auto got = Receive(s, prefix.size() + body.size() + 1);  // until the server closes
        sender.join();
        CloseSocket(s);
        return got.size() == prefix.size() + body.size() && got.starts_with("HELLO") && got.ends_with("Q");
    };
    std::vector<std::future<bool>> all;
    for (int i = 0; i < 12; ++i) all.push_back(std::async(std::launch::async, transfer, "hello"));
    for (auto& f : all) CHECK(f.get());
    CHECK(lookups == 12);

    const auto talk = [&](const std::string& data, size_t want) {
        const Socket s = Dial(proxy.port());
        Send(s, data);
        const auto got = Receive(s, want);
        CloseSocket(s);
        return got;
    };
    CHECK(talk(std::string("\5\1\0", 3) + ConnectTo("missing.test", 80), 12).substr(2, 2) == std::string("\5\4", 2));
    CHECK(talk("GET / HTTP/1.1\r\n\r\n", 10).empty());                                          // a web page probing the port
    CHECK(talk(std::string("\5\1\2", 3), 10) == "\5\xFF");                                      // wants a password
    CHECK(talk(std::string("\5\1\0\5\2\0\1\1\1\1\1\0\x50", 13), 12).substr(2, 2) == "\5\7");    // BIND command
}

TEST_CASE("resolver never asks anyone about .onion addresses") {
    std::atomic<int> asked{0};
    Resolver r([&](const std::string&) -> std::optional<std::string> { ++asked; return std::nullopt; }, [&](const std::string&) { ++asked; return std::vector<dns::Address>{}; }, [] {});
    CHECK(Wait(r, "abc.ONION").empty());
    r.UseSystem(true);
    CHECK(Wait(r, "www.abc.onion.").empty());
    CHECK(asked == 0);
}

namespace {
// Stands in for Tor: asks for a login, then answers as the website itself with
// the login, host and port it was given.
struct FakeTor {
    Socket listener = kNoSocket;
    uint16_t port = 0;
    std::vector<std::thread> threads;
    std::thread accepter;
    std::atomic<bool> stopping{false};
    FakeTor() {
        StartSockets();
        listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t size = sizeof(a);
        REQUIRE(bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
        listen(listener, 16);
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &size);
        port = ntohs(a.sin_port);
        accepter = std::thread([this] {
            while (true) {
                const Socket s = accept(listener, nullptr, nullptr);
                if (stopping) { CloseSocket(s); return; }
                threads.emplace_back([s] {
                    if (Receive(s, 3) == "\5\1\2") {
                        Send(s, "\5\2");
                        const auto take = [s] { return Receive(s, static_cast<unsigned char>(Receive(s, 1)[0])); };
                        (void)Receive(s, 1);
                        const auto user = take(), password = take();
                        Send(s, std::string("\1\0", 2));
                        (void)Receive(s, 4);
                        const auto host = take();
                        (void)Receive(s, 2);
                        Send(s, std::string("\5\0\0\1\0\0\0\0\0\0", 10) + user + ":" + password + "@" + host);
                        (void)Receive(s, 1);  // until the other side closes
                    }
                    CloseSocket(s);
                });
            }
        });
    }
    ~FakeTor() {
        stopping = true;
        CloseSocket(Dial(port));
        accepter.join();
        for (auto& t : threads) t.join();
        CloseSocket(listener);
    }
};
}  // namespace

TEST_CASE("proxy to Tor: own login, no direct connections, closed without a route") {
    FakeTor tor;
    EchoServer direct;
    SocksProxy proxy;
    REQUIRE(proxy.Start());
    const auto ask = [&](const std::string& host, size_t want) {
        const Socket s = Dial(proxy.port());
        Send(s, std::string("\5\1\0", 3) + ConnectTo(host, direct.port));
        const auto got = Receive(s, 2 + 10 + want);
        return std::pair(s, got.size() > 2 ? got.substr(2) : std::string());
    };
    const auto refused = [&] {
        const auto [s, reply] = ask("site.test", 0);
        CloseSocket(s);
        return reply.size() == 10 && reply[1] != 0;
    };
    CHECK(refused());  // Tor has not started yet

    proxy.SetRoute(SocksProxy::Route{tor.port, "tab1", "secret"});
    const std::string want = "tab1:secret@site.test";
    const auto [first, reply] = ask("site.test", want.size());
    REQUIRE(reply.size() == 10 + want.size());
    CHECK(reply.substr(10) == want);

    // A new identity ends what is open and uses the new login from then on.
    proxy.SetRoute(SocksProxy::Route{tor.port, "tab1", "second"});
    CHECK(Receive(first, 1).empty());
    CloseSocket(first);
    const auto [second, again] = ask("site.test", want.size());
    CHECK(again.substr(10) == "tab1:second@site.test");

    proxy.SetRoute(std::nullopt);  // Tor stopped
    CHECK(Receive(second, 1).empty());
    CloseSocket(second);
    CHECK(refused());
    proxy.SetRoute(SocksProxy::Route{direct.port, "a", "b"});  // not Tor at all
    CHECK(refused());
    proxy.SetRoute(SocksProxy::Route{1, "a", "b"});  // nobody there
    CHECK(refused());
}
