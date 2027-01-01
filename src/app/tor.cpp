#include "app/tor.h"

#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstdio>

#include "app/win_util.h"

namespace ghost::app {
namespace fs = std::filesystem;
namespace {

fs::path ProgramFolder() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return fs::path(path).parent_path() / L"tor";
}

std::string Sha256(HANDLE file) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::array<unsigned char, 32> digest{};
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 && BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::vector<unsigned char> block(1024 * 1024);
    DWORD got = 0;
    while (ok && (ok = ReadFile(file, block.data(), static_cast<DWORD>(block.size()), &got, nullptr) != FALSE) && got)
        ok = BCryptHashData(hash, block.data(), got, 0) >= 0;
    ok = ok && BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    std::string out;
    for (const unsigned char byte : digest) {
        out.push_back("0123456789abcdef"[byte >> 4]);
        out.push_back("0123456789abcdef"[byte & 15]);
    }
    return ok ? out : std::string();
}

// Tor can't open folders with characters outside the PC's old code page, which
// user names can contain. Their short names always work.
std::wstring FolderForTor(const fs::path& folder) {
    const auto usable = [](const std::wstring& path) {
        BOOL lost = FALSE;
        return !path.empty() && WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, path.c_str(), -1, nullptr, 0, nullptr, &lost) > 0 && !lost;
    };
    if (usable(folder.wstring())) return folder.wstring();
    std::wstring path(32768, L'\0');
    path.resize(GetShortPathNameW(folder.c_str(), path.data(), static_cast<DWORD>(path.size())));
    return usable(path) ? path : std::wstring();
}

}  // namespace

TorProcess LaunchTor(const fs::path& programs, const fs::path& folder, const std::string& config) {
    TorProcess out;
    const auto failed = [&out](const char* problem) {
        Log(std::string("Tor could not start, error ") + std::to_string(GetLastError()));
        out.problem = problem;
        return std::move(out);
    };
    const std::pair<const wchar_t*, std::string_view> wanted[] = {{L"tor.exe", GHOST_TOR_HASH}, {L"lyrebird.exe", GHOST_LYREBIRD_HASH}};
    for (size_t i = 0; i < 2; ++i) {
        // Nobody can write to or replace the file while this is open.
        out.files[i] = Handle(CreateFileW((programs / wanted[i].first).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!out.files[i]) return failed("A file that belongs to Tor is missing. Install or build Ghost Browser again.");
        if (Sha256(out.files[i].get()) != wanted[i].second) return failed("A file that belongs to Tor was changed, so it was not started. Install or build Ghost Browser again.");
    }

    std::error_code ec;
    fs::create_directories(folder / L"data", ec);
    for (const char* old : {kTorPortFile, kTorCookieFile, kTorLogFile}) fs::remove(folder / old, ec);
    // An empty file for the defaults, or Tor would look for one elsewhere.
    if (fs::exists(folder / kTorPortFile, ec) || !WriteFileAtomically(folder / L"torrc", config) || !WriteFileAtomically(folder / L"torrc-defaults", "")) return failed("Tor's folder could not be written to.");
    const auto start_in = FolderForTor(folder);
    if (start_in.empty()) return failed("Tor can't use your Windows user folder, because its name contains special characters.");

    out.job = Handle(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    if (!out.job || !SetInformationJobObject(out.job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return failed("Windows refused to start Tor.");
    const auto program = programs / L"tor.exe";
    auto command = L"\"" + program.wstring() + L"\" --defaults-torrc torrc-defaults -f torrc --quiet";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    // Started paused, so it can't do anything before it is tied to the job.
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, start_in.c_str(), &startup, &info)) return failed("Windows refused to start Tor.");
    out.process = Handle(info.hProcess);
    const Handle thread(info.hThread);
    if (!AssignProcessToJobObject(out.job.get(), info.hProcess) || ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        TerminateProcess(info.hProcess, 1);
        return failed("Windows refused to start Tor.");
    }
    return out;
}

TorService::TorService(Post post, std::function<void()> changed) : post_(std::move(post)), changed_(std::move(changed)) {}
TorService::~TorService() { Stop(); }

void TorService::Start(const Settings& settings) {
    if (status_.state == TorStatus::State::Starting || status_.state == TorStatus::State::Ready) return;
    Stop();
    status_ = {};
    std::vector<std::string> bridges;
    if (settings.tor_bridge == "custom") bridges = ParseBridges(settings.tor_bridge_lines).value_or(bridges);
    else if (settings.tor_bridge != "none") bridges = BuiltInBridges(ReadWholeFile(ProgramFolder() / L"pt_config.json"), settings.tor_bridge);
    // Whoever chose a bridge doesn't want the network to see Tor, so never go on
    // without one.
    if (settings.tor_bridge != "none" && bridges.empty())
        return Fail(settings.tor_bridge == "custom" ? "No bridge has been entered in Settings." : "The list of bridges is missing. Install or build Ghost Browser again.");

    status_.state = TorStatus::State::Starting;
    // Checking the files can take a moment on a slow disk.
    launch_ = std::async(std::launch::async, [this, run = ++run_, post = post_, programs = ProgramFolder(), folder = DataFolder() / L"tor", config = TorConfig(bridges, GetCurrentProcessId())] {
        post([this, run, process = std::make_shared<TorProcess>(LaunchTor(programs, folder, config))] {
            if (run == run_) Launched(std::move(*process));
        });
    });
    changed_();
}

void TorService::Launched(TorProcess process) {
    if (!process.problem.empty()) return Fail(std::move(process.problem));
    process_ = std::make_shared<TorProcess>(std::move(process));
    const auto later = [this, run = run_, post = post_](auto work) {
        post([this, run, work = std::move(work)] { if (run == run_) work(); });
    };
    control_ = std::make_unique<net::TorControl>(DataFolder() / L"tor", net::TorControl::Events{
        [process = process_] { return WaitForSingleObject(process->process.get(), 0) == WAIT_TIMEOUT; },
        [this, later](const TorBootstrap& step) {
            later([this, step] {
                status_.progress = step.progress;
                status_.summary = step.summary;
                // A warning stays until there is progress again.
                status_.problem = step.warning;
                changed_();
            });
        },
        [this, later](uint16_t port) {
            later([this, port] {
                port_ = port;
                status_ = {};
                status_.state = TorStatus::State::Ready;
                status_.progress = 100;
                RouteAll();
                changed_();
            });
        },
        [this, later] { later([this] { Fail("Tor stopped unexpectedly."); }); },
    });
}

void TorService::Stop() {
    ++run_;
    port_ = 0;
    RouteAll();
    control_.reset();
    process_.reset();
    if (launch_.valid()) launch_.wait();
    status_ = {};
}

void TorService::Fail(std::string problem) {
    Stop();
    status_.state = TorStatus::State::Failed;
    status_.problem = std::move(problem);
    changed_();
}

std::wstring TorService::Circuit::BrowserArguments() const {
    // Port 1 has no server: if the proxy is missing, nothing works, rather than
    // everything working without Tor.
    const auto proxy = L"socks5://127.0.0.1:" + std::to_wstring(started_ ? proxy_.port() : 1);
    return L"--proxy-server=" + proxy +
           L" --proxy-bypass-list=<-loopback>"  // not even this PC's own servers
           L" --host-resolver-rules=\"MAP * ~NOTFOUND , EXCLUDE 127.0.0.1\""
           L" --force-webrtc-ip-handling-policy=disable_non_proxied_udp"
           L" --disable-background-networking --disable-component-update --disable-domain-reliability";
}

std::shared_ptr<TorService::Circuit> TorService::NewCircuit() {
    auto circuit = std::make_shared<Circuit>();
    circuit->started_ = circuit->proxy_.Start();
    if (!circuit->started_) Log("The local proxy of a Tor tab could not start");
    circuit->user_ = ToUtf8(RandomName());
    std::erase_if(circuits_, [](const auto& c) { return c.expired(); });
    circuits_.push_back(circuit);
    RenewCircuit(*circuit);
    return circuit;
}

void TorService::RenewCircuit(Circuit& circuit) {
    // Tor never shares a circuit between different logins.
    circuit.password_ = ToUtf8(RandomName());
    Route(circuit);
}

void TorService::NewIdentity() {
    for (const auto& c : circuits_)
        if (const auto circuit = c.lock()) RenewCircuit(*circuit);
    if (control_) control_->NewIdentity();
}

void TorService::Route(Circuit& circuit) {
    if (port_) circuit.proxy_.SetRoute(net::SocksProxy::Route{port_, circuit.user_, circuit.password_});
    else circuit.proxy_.SetRoute(std::nullopt);
}

void TorService::RouteAll() {
    for (const auto& c : circuits_)
        if (const auto circuit = c.lock()) Route(*circuit);
}

}  // namespace ghost::app
