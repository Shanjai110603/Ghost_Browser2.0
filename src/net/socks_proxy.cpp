#include "net/socks_proxy.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <utility>

#include "net/sockets.h"

namespace ghost::net {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
constexpr size_t kBuffer = 64 * 1024;
constexpr size_t kMaxConnections = 1024;
constexpr auto kHandshakeTime = std::chrono::seconds(30);
constexpr auto kNextAttempt = milliseconds(250);
constexpr size_t kMaxAttempts = 6;

enum Reply : char { kOk = 0, kFailed = 1, kUnreachable = 4, kNotSupported = 7, kBadAddress = 8 };

struct Buffer {
    std::string data;
    size_t at = 0;
    bool ended = false;  // the sender closed its side
    bool closed = false; // and the receiver was told
    bool empty() const { return at == data.size(); }
};

struct Connection {
    enum class Stage { Greeting, Request, Resolving, Connecting, Login, Relay } stage = Stage::Greeting;
    Socket client = kNoSocket, server = kNoSocket;
    std::vector<Socket> attempts;
    std::vector<dns::Address> addresses;
    size_t next_address = 0;
    uint16_t port = 0;
    Clock::time_point started = Clock::now(), next_attempt{};
    std::string input;
    std::string login, request;  // for the next proxy
    int login_step = 0;
    Buffer up, down;
    bool dead = false;

    ~Connection() {
        for (const Socket s : attempts) CloseSocket(s);
        if (client != kNoSocket) CloseSocket(client);
        if (server != kNoSocket) CloseSocket(server);
    }
};

// Reads into an empty buffer. Returns false on error.
bool ReadSome(Socket from, Buffer& b) {
    b.data.resize(kBuffer);
    b.at = 0;
    const auto n = recv(from, b.data.data(), static_cast<IoSize>(b.data.size()), 0);
    b.data.resize(n > 0 ? static_cast<size_t>(n) : 0);
    if (n == 0) b.ended = true;
    return n >= 0 || WouldBlock();
}
bool WriteSome(Socket to, Buffer& b) {
    while (!b.empty()) {
        const auto n = send(to, b.data.data() + b.at, static_cast<IoSize>(b.data.size() - b.at), kSendFlags);
        if (n < 0) return WouldBlock();
        b.at += static_cast<size_t>(n);
    }
    if (b.ended && !std::exchange(b.closed, true)) shutdown(to, kShutdownSend);
    return true;
}
void NoDelay(Socket s) {
    const int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
}

}  // namespace

struct SocksProxy::Loop : std::enable_shared_from_this<Loop> {
    Resolve resolve;  // empty when everything goes to another proxy
    Socket listener = kNoSocket;
    Socket waker = kNoSocket;  // a UDP socket connected to itself
    std::map<uint64_t, std::unique_ptr<Connection>> connections;
    uint64_t next_id = 1;

    std::mutex mutex;  // guards the members below
    std::vector<std::pair<uint64_t, std::vector<dns::Address>>> resolved;
    bool stop = false;
    bool drop = false;  // end every connection
    std::optional<Route> route;

    ~Loop() {
        if (listener != kNoSocket) CloseSocket(listener);
        if (waker != kNoSocket) CloseSocket(waker);
    }

    void Wake() { send(waker, "x", 1, kSendFlags); }

    void Answer(Connection& c, Reply reply) {
        const char message[10] = {5, reply, 0, 1, 0, 0, 0, 0, 0, 0};
        // Ten bytes into an empty socket always fit.
        if (send(c.client, message, sizeof(message), kSendFlags) != 10 || reply != kOk) c.dead = true;
    }

    void TryNext(Connection& c) {
        while (c.next_address < std::min(c.addresses.size(), kMaxAttempts)) {
            const auto& a = c.addresses[c.next_address++];
            const Socket s = socket(a.v6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0);
            if (s == kNoSocket) continue;
            NoDelay(s);
            int result = -1;
            if (SetNonBlocking(s)) {
                if (a.v6) {
                    sockaddr_in6 to{};
                    to.sin6_family = AF_INET6;
                    to.sin6_port = htons(c.port);
                    std::copy(a.bytes.begin(), a.bytes.end(), reinterpret_cast<uint8_t*>(&to.sin6_addr));
                    result = connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
                } else {
                    sockaddr_in to{};
                    to.sin_family = AF_INET;
                    to.sin_port = htons(c.port);
                    std::copy_n(a.bytes.begin(), 4, reinterpret_cast<uint8_t*>(&to.sin_addr));
                    result = connect(s, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
                }
            }
            if (result != 0 && !WouldBlock()) {
                CloseSocket(s);
                continue;
            }
            c.attempts.push_back(s);
            c.next_attempt = Clock::now() + kNextAttempt;
            return;
        }
        if (c.attempts.empty()) Answer(c, kUnreachable);
    }

    void Connected(Connection& c, size_t index) {
        c.server = c.attempts[index];
        c.attempts.erase(c.attempts.begin() + static_cast<std::ptrdiff_t>(index));
        for (const Socket s : c.attempts) CloseSocket(s);
        c.attempts.clear();
        if (!resolve) {
            c.stage = Connection::Stage::Login;
            if (send(c.server, "\5\1\2", 3, kSendFlags) != 3) c.dead = true;
            return;
        }
        c.stage = Connection::Stage::Relay;
        Answer(c, kOk);
        // Bytes the client sent early belong to the website.
        c.up.data = std::exchange(c.input, {});
        if (!WriteSome(c.server, c.up)) c.dead = true;
    }

    // Logs in to the next proxy, then sends it the client's own request. Its
    // answer to that goes straight back to the client.
    void Login(Connection& c) {
        char reply[2];
        const auto n = recv(c.server, reply, 2, 0);
        if (n < 0 && WouldBlock()) return;
        const bool first = c.login_step++ == 0;
        if (n != 2 || reply[0] != (first ? 5 : 1) || reply[1] != (first ? 2 : 0)) return Answer(c, kFailed);
        if (first) {
            if (send(c.server, c.login.data(), static_cast<IoSize>(c.login.size()), kSendFlags) != static_cast<std::ptrdiff_t>(c.login.size())) c.dead = true;
            return;
        }
        c.stage = Connection::Stage::Relay;
        c.up.data = std::exchange(c.request, {}) + std::exchange(c.input, {});
        if (!WriteSome(c.server, c.up)) c.dead = true;
    }

    void Handshake(uint64_t id, Connection& c) {
        auto& in = c.input;
        const auto byte = [&](size_t i) { return static_cast<unsigned char>(in[i]); };
        if (c.stage == Connection::Stage::Greeting) {
            if (!in.empty() && byte(0) != 5) { c.dead = true; return; }  // not SOCKS5, such as a web page probing ports
            if (in.size() < 2 || in.size() < 2u + byte(1)) return;
            const bool open = in.substr(2, byte(1)).find('\0') != in.npos;
            in.erase(0, 2u + byte(1));
            const char reply[2] = {5, static_cast<char>(open ? 0 : 0xFF)};
            if (send(c.client, reply, 2, kSendFlags) != 2 || !open) { c.dead = true; return; }
            c.stage = Connection::Stage::Request;
        }
        if (c.stage != Connection::Stage::Request || in.size() < 5) return;
        if (byte(0) != 5) { c.dead = true; return; }
        const size_t length = byte(3) == 1 ? 4 : byte(3) == 4 ? 16 : byte(3) == 3 ? 1u + byte(4) : 0;
        if (length == 0) return Answer(c, kBadAddress);
        if (in.size() < 4 + length + 2) return;
        const auto address = in.substr(4, length);
        c.port = static_cast<uint16_t>(byte(4 + length) << 8 | byte(5 + length));
        const bool connect_command = byte(1) == 1, is_name = byte(3) == 3, v6 = byte(3) == 4;
        auto request = in.substr(0, 4 + length + 2);
        in.erase(0, 4 + length + 2);
        if (!connect_command) return Answer(c, kNotSupported);
        if (!resolve) {
            std::lock_guard lock(mutex);
            if (!route) return Answer(c, kFailed);
            c.request = std::move(request);
            c.login = std::string("\1") + static_cast<char>(route->user.size()) + route->user + static_cast<char>(route->password.size()) + route->password;
            c.port = route->port;
            dns::Address local;
            local.bytes = {127, 0, 0, 1};
            c.addresses = {local};
            c.stage = Connection::Stage::Connecting;
            return TryNext(c);
        }
        if (!is_name) {
            dns::Address a;
            a.v6 = v6;
            for (size_t i = 0; i < length; ++i) a.bytes[i] = static_cast<uint8_t>(address[i]);
            c.addresses = {a};
            c.stage = Connection::Stage::Connecting;
            return TryNext(c);
        }
        c.stage = Connection::Stage::Resolving;
        resolve(address.substr(1), [weak = weak_from_this(), id](std::vector<dns::Address> found) {
            const auto self = weak.lock();
            if (!self) return;
            {
                std::lock_guard lock(self->mutex);
                self->resolved.emplace_back(id, std::move(found));
            }
            self->Wake();
        });
    }

    void Run() {
        std::vector<PollEntry> polls;
        struct Target { uint64_t id; Socket socket; };
        std::vector<Target> targets;
        while (true) {
            polls.assign({PollEntry{waker, POLLIN, 0}, PollEntry{listener, static_cast<short>(connections.size() < kMaxConnections ? POLLIN : 0), 0}});
            targets.assign(2, {0, kNoSocket});
            const auto add = [&](uint64_t id, Socket s, short events) {
                polls.push_back({s, events, 0});
                targets.push_back({id, s});
            };
            bool busy = false;
            for (const auto& [id, c] : connections) {
                using S = Connection::Stage;
                if (c->stage != S::Relay) busy = true;
                if (c->stage == S::Greeting || c->stage == S::Request) add(id, c->client, POLLIN);
                else if (c->stage == S::Login) add(id, c->server, POLLIN);
                else if (c->stage == S::Connecting) for (const Socket s : c->attempts) add(id, s, POLLOUT);
                else if (c->stage == S::Relay) {
                    const auto events = [](const Buffer& in, const Buffer& out) {
                        return static_cast<short>((in.empty() && !in.ended ? POLLIN : 0) | (out.empty() ? 0 : POLLOUT));
                    };
                    // Entries without events are left out: a half-closed
                    // socket would otherwise wake the loop forever.
                    if (const short e = events(c->up, c->down)) add(id, c->client, e);
                    if (const short e = events(c->down, c->up)) add(id, c->server, e);
                }
            }
            if (Poll(polls.data(), polls.size(), busy ? 100 : 60000) < 0 && !WouldBlock()) std::this_thread::sleep_for(milliseconds(50));

            if (polls[0].revents) {
                char drop[64];
                while (recv(waker, drop, sizeof(drop), 0) > 0) {}
            }
            std::vector<std::pair<uint64_t, std::vector<dns::Address>>> answers;
            {
                std::lock_guard lock(mutex);
                if (stop) return;
                answers.swap(resolved);
                if (std::exchange(drop, false)) connections.clear();
            }
            for (auto& [id, found] : answers) {
                const auto it = connections.find(id);
                if (it == connections.end()) continue;
                it->second->addresses = std::move(found);
                it->second->stage = Connection::Stage::Connecting;
                TryNext(*it->second);
            }
            for (size_t i = 2; i < polls.size(); ++i) {
                if (!polls[i].revents) continue;
                const auto it = connections.find(targets[i].id);
                if (it != connections.end() && !it->second->dead) Handle(it->first, *it->second, targets[i].socket, polls[i].revents);
            }
            if (polls[1].revents & POLLIN) Accept();

            const auto now = Clock::now();
            for (auto it = connections.begin(); it != connections.end();) {
                auto& c = *it->second;
                if (c.stage != Connection::Stage::Relay && now - c.started > kHandshakeTime) c.dead = true;
                if (!c.dead && c.stage == Connection::Stage::Connecting && now >= c.next_attempt) TryNext(c);
                if (c.stage == Connection::Stage::Relay && c.up.closed && c.down.closed) c.dead = true;
                it = c.dead ? connections.erase(it) : std::next(it);
            }
        }
    }

    void Accept() {
        const Socket s = accept(listener, nullptr, nullptr);
        if (s == kNoSocket) return;
        if (!SetNonBlocking(s)) return CloseSocket(s);
        NoDelay(s);
        auto c = std::make_unique<Connection>();
        c->client = s;
        connections.emplace(next_id++, std::move(c));
    }

    void Handle(uint64_t id, Connection& c, Socket s, short events) {
        using S = Connection::Stage;
        if (c.stage == S::Greeting || c.stage == S::Request) {
            char data[1024];
            const auto n = recv(c.client, data, sizeof(data), 0);
            if (n == 0 || (n < 0 && !WouldBlock()) || c.input.size() > 4096) { c.dead = true; return; }
            if (n > 0) c.input.append(data, static_cast<size_t>(n));
            return Handshake(id, c);
        }
        if (c.stage == S::Connecting) {
            const auto it = std::find(c.attempts.begin(), c.attempts.end(), s);
            if (it == c.attempts.end()) return;
            int error = 0;
            socklen_t size = sizeof(error);
            getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size);
            if (error == 0 && (events & POLLOUT) && !(events & (POLLERR | POLLNVAL))) return Connected(c, static_cast<size_t>(it - c.attempts.begin()));
            CloseSocket(s);
            c.attempts.erase(it);
            return TryNext(c);
        }
        if (c.stage == S::Login) return Login(c);
        if (c.stage != S::Relay) return;
        const bool client = s == c.client;
        auto& in = client ? c.up : c.down;
        auto& out = client ? c.down : c.up;
        const Socket other = client ? c.server : c.client;
        bool ok = true;
        if ((events & (POLLIN | POLLHUP | POLLERR)) && in.empty() && !in.ended) ok = ReadSome(s, in) && WriteSome(other, in);
        if (ok && (events & POLLOUT)) ok = WriteSome(s, out);
        if (!ok || (events & POLLNVAL) || ((events & POLLERR) && in.ended)) c.dead = true;
    }
};

SocksProxy::SocksProxy(Resolve resolve) : resolve_(std::move(resolve)) {}
SocksProxy::SocksProxy() = default;

void SocksProxy::SetRoute(std::optional<Route> route) {
    if (!loop_) return;
    if (route && (route->user.empty() || route->user.size() > 255 || route->password.empty() || route->password.size() > 255)) route.reset();
    {
        std::lock_guard lock(loop_->mutex);
        loop_->route = std::move(route);
        loop_->drop = true;
    }
    loop_->Wake();
}

bool SocksProxy::Start() {
    if (!StartSockets()) return false;
    const auto loop = std::make_shared<Loop>();
    loop->resolve = resolve_;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(address);
    loop->waker = socket(AF_INET, SOCK_DGRAM, 0);
    if (loop->waker == kNoSocket || bind(loop->waker, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
        getsockname(loop->waker, reinterpret_cast<sockaddr*>(&address), &size) != 0 ||
        connect(loop->waker, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || !SetNonBlocking(loop->waker))
        return false;
    address.sin_port = 0;
    loop->listener = socket(AF_INET, SOCK_STREAM, 0);
    if (loop->listener == kNoSocket) return false;
#ifdef _WIN32
    // Keeps another program from taking over the port.
    const int exclusive = 1;
    setsockopt(loop->listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
#endif
    if (bind(loop->listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(loop->listener, 128) != 0 ||
        getsockname(loop->listener, reinterpret_cast<sockaddr*>(&address), &size) != 0 || !SetNonBlocking(loop->listener))
        return false;
    port_ = ntohs(address.sin_port);
    loop_ = loop;
    thread_ = std::thread([loop] { loop->Run(); });
    return true;
}

SocksProxy::~SocksProxy() {
    if (!loop_) return;
    {
        std::lock_guard lock(loop_->mutex);
        loop_->stop = true;
    }
    loop_->Wake();
    thread_.join();
}

}  // namespace ghost::net
