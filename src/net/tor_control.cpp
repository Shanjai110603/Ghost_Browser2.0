#include "net/tor_control.h"

#include <charconv>
#include <chrono>
#include <fstream>
#include <iterator>

#include "net/sockets.h"

namespace ghost::net {
namespace {
using Clock = std::chrono::steady_clock;

std::string ReadSmallFile(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

struct Connection {
    Socket socket = kNoSocket;
    std::string input;
    ~Connection() { if (socket != kNoSocket) CloseSocket(socket); }

    bool Open(uint16_t port) {
        socket = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        to.sin_port = htons(port);
        return socket != kNoSocket && connect(socket, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0 && SetNonBlocking(socket);
    }
    bool Send(const std::string& text) { return send(socket, text.data(), static_cast<IoSize>(text.size()), kSendFlags) == static_cast<std::ptrdiff_t>(text.size()); }
    // Waits a moment for input. False when the other side is gone.
    bool Fill() {
        PollEntry entry{socket, POLLIN, 0};
        if (Poll(&entry, 1, 200) <= 0) return true;
        char data[4096];
        const auto n = recv(socket, data, sizeof(data), 0);
        if (n > 0) input.append(data, static_cast<size_t>(n));
        return (n > 0 || (n < 0 && WouldBlock())) && input.size() < 1024 * 1024;
    }
    bool Line(std::string& out) {
        const auto end = input.find("\r\n");
        if (end == input.npos) return false;
        out = input.substr(0, end);
        input.erase(0, end + 2);
        return true;
    }
};
}  // namespace

TorControl::TorControl(std::filesystem::path folder, Events events) : folder_(std::move(folder)), events_(std::move(events)), thread_([this] { Run(); }) {}

TorControl::~TorControl() {
    stop_ = true;
    thread_.join();
}

void TorControl::Run() {
    const auto give_up = Clock::now() + std::chrono::seconds(60);
    while (!stop_ && events_.alive() && Clock::now() < give_up && StartSockets()) {
        // "PORT=127.0.0.1:12345", written once Tor listens.
        const auto text = ReadSmallFile(folder_ / kTorPortFile);
        const auto cookie = ReadSmallFile(folder_ / kTorCookieFile);
        constexpr std::string_view start = "PORT=127.0.0.1:";
        uint16_t port = 0;
        if (text.starts_with(start) && text.ends_with('\n')) std::from_chars(text.data() + start.size(), text.data() + text.size(), port);
        if (port && cookie.size() == 32) {
            Talk(port, cookie);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!stop_) events_.lost();
}

bool TorControl::Talk(uint16_t port, const std::string& cookie) {
    Connection c;
    if (!c.Open(port)) return false;
    std::string hex;
    for (const char ch : cookie) {
        hex.push_back("0123456789abcdef"[static_cast<unsigned char>(ch) >> 4]);
        hex.push_back("0123456789abcdef"[static_cast<unsigned char>(ch) & 15]);
    }
    if (!c.Send("AUTHENTICATE " + hex + "\r\nTAKEOWNERSHIP\r\nSETEVENTS STATUS_CLIENT\r\nGETINFO net/listeners/socks status/bootstrap-phase\r\n")) return false;

    uint16_t socks = 0;
    bool complete = false, reported = false;
    std::string line;
    while (!stop_) {
        if (!c.Fill()) return false;
        while (c.Line(line)) {
            // Every command has to work, above all the login and the ownership.
            if (line.starts_with('4') || line.starts_with('5')) return false;
            if (const auto found = ParseTorListener(line)) socks = *found;
            if (const auto step = ParseTorBootstrap(line)) {
                complete = complete || step->progress == 100;
                events_.progress(*step);
            }
        }
        if (complete && socks && !reported) {
            reported = true;
            events_.ready(socks);
        }
        if (new_identity_.exchange(false) && !c.Send("SIGNAL NEWNYM\r\n")) return false;
    }
    return true;
}

}  // namespace ghost::net
