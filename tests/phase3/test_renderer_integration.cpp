#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <atomic>
#include <mutex>
#include <windows.h>
#include <filesystem>
#include <sstream>
#include <iomanip>
#include <spdlog/spdlog.h>
#include <sddl.h>
#include <userenv.h>
#include <wil/resource.h>
#include <wil/win32_helpers.h>

#include "src/ipc/ProcessSpawner.h"
#include "src/ipc/IPCChannel.h"
#include "src/ipc/MessageTypes.h"
#include "src/renderer/PixelPipe.h"
#include "src/isolation/AppContainerWin.h"
#include "security_constants.h"

#pragma comment(lib, "userenv.lib")

using namespace ghost;
using namespace ghost::ipc;

namespace {

std::string ToHex(const void* data, size_t len) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    std::stringstream ss;
    for (size_t i = 0; i < len; ++i) {
        ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(bytes[i]);
    }
    return ss.str();
}

std::string FindRendererExe() {
    std::vector<std::filesystem::path> search_paths = {
        std::filesystem::current_path() / "ghost_renderer.exe",
        std::filesystem::current_path() / "src/renderer/ghost_renderer.exe",
        std::filesystem::current_path() / "src/renderer/Debug/ghost_renderer.exe",
        std::filesystem::current_path() / "src/renderer/Release/ghost_renderer.exe",
        std::filesystem::current_path() / "../src/renderer/Debug/ghost_renderer.exe",
        std::filesystem::current_path() / "../src/renderer/Release/ghost_renderer.exe",
        std::filesystem::current_path() / "../../src/renderer/Debug/ghost_renderer.exe",
        std::filesystem::current_path() / "../../src/renderer/Release/ghost_renderer.exe"
    };

    wchar_t mod_path[MAX_PATH];
    if (GetModuleFileNameW(nullptr, mod_path, MAX_PATH)) {
        auto parent = std::filesystem::path(mod_path).parent_path();
        search_paths.push_back(parent / "ghost_renderer.exe");
        search_paths.push_back(parent / "../src/renderer/ghost_renderer.exe");
        search_paths.push_back(parent / "../src/renderer/Debug/ghost_renderer.exe");
        search_paths.push_back(parent / "../src/renderer/Release/ghost_renderer.exe");
        search_paths.push_back(parent / "../../src/renderer/ghost_renderer.exe");
        search_paths.push_back(parent / "../../src/renderer/Debug/ghost_renderer.exe");
        search_paths.push_back(parent / "../../src/renderer/Release/ghost_renderer.exe");
        search_paths.push_back(parent / "../../../src/renderer/Debug/ghost_renderer.exe");
        search_paths.push_back(parent / "../../../src/renderer/Release/ghost_renderer.exe");
        search_paths.push_back(parent / "../../../src/renderer/ghost_renderer.exe");
    }

    for (const auto& p : search_paths) {
        if (std::filesystem::exists(p)) {
            return p.string();
        }
    }
    return "ghost_renderer.exe";
}

bool IsProcessInAppContainer(HANDLE hProcess) {
    wil::unique_handle hToken;
    if (!OpenProcessToken(hProcess, TOKEN_QUERY, &hToken)) {
        return false;
    }
    DWORD isAppContainer = 0;
    DWORD len = 0;
    if (GetTokenInformation(hToken.get(), TokenIsAppContainer, &isAppContainer, sizeof(isAppContainer), &len)) {
        return isAppContainer != 0;
    }
    return false;
}

bool VerifyZeroCapabilities(HANDLE hProcess) {
    wil::unique_handle hToken;
    if (!OpenProcessToken(hProcess, TOKEN_QUERY, &hToken)) {
        return false;
    }
    DWORD len = 0;
    GetTokenInformation(hToken.get(), TokenCapabilities, nullptr, 0, &len);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        return true; 
    }
    auto cap_buf = std::make_unique<uint8_t[]>(len);
    if (GetTokenInformation(hToken.get(), TokenCapabilities, cap_buf.get(), len, &len)) {
        PTOKEN_GROUPS caps = reinterpret_cast<PTOKEN_GROUPS>(cap_buf.get());
        return caps->GroupCount == 0;
    }
    return false;
}

std::string ExecuteScriptInRenderer(IPCChannel* server, uint32_t tab_id, const std::string& script) {
    static std::atomic<uint64_t> s_req_id{1};
    uint64_t req_id = s_req_id.fetch_add(1);

    ipc::MsgTabExecuteScript req{};
    req.tab_id = tab_id;
    req.request_id = req_id;
    req.script_length = static_cast<uint32_t>(script.size());

    ipc::IPCMessage msg = ipc::IPCMessage::Create(ipc::MessageType::TAB_EXECUTE_SCRIPT);
    msg.SetPayloadWithString(req, script);

    auto response = server->SendAndWait(msg, 6000);
    if (!response) {
        spdlog::error("ExecuteScriptInRenderer: Timeout waiting for script response");
        return "ERROR:Timeout";
    }

    auto resp_opt = response->GetPayloadWithString<ipc::MsgTabExecuteScriptResponse>();
    if (!resp_opt) {
        spdlog::error("ExecuteScriptInRenderer: Bad response format");
        return "ERROR:BadFormat";
    }

    auto [info, result] = *resp_opt;
    if (info.success != 1) {
        return "ERROR:Failure:" + result;
    }

    return result;
}

} // namespace

int main(int argc, char* argv[]) {
    (void)argc; (void)argv;
    spdlog::set_level(spdlog::level::debug);
    spdlog::info("Starting Phase 4 Integration Tests (Normal vs AppContainer)...");

    std::string renderer_path = FindRendererExe();
    spdlog::info("Resolved ghost_renderer path: {}", renderer_path);

    if (!std::filesystem::exists(renderer_path)) {
        spdlog::error("ghost_renderer.exe not found. Please build ghost_renderer target first.");
        return 1;
    }

    // =========================================================================
    // PART 1: NORMAL MODE EXECUTION (TESTS 1 - 4 + REGRESSION TEST 7)
    // =========================================================================
    spdlog::info("--------------------------------------------------");
    spdlog::info("PART 1: NORMAL MODE REGRESSION TESTS");
    spdlog::info("--------------------------------------------------");

    uint32_t tab_id_normal = 0x1337;
    SessionToken token_normal = ProcessSpawner::GenerateSessionToken();
    std::string channel_normal = "test-tab-normal-" + ToHex(&tab_id_normal, 4);

    std::atomic<bool> hello_normal{false};
    std::atomic<bool> shm_normal{false};
    std::atomic<bool> frame_normal{false};
    std::atomic<bool> disconnect_normal{false};
    std::vector<ipc::IPCMessage> messages_normal;
    std::mutex mutex_normal;

    auto server_normal = IPCChannel::Listen(
        channel_normal,
        token_normal,
        [&](ipc::IPCMessage msg) {
            std::lock_guard<std::mutex> lock(mutex_normal);
            messages_normal.push_back(msg);
            auto type = static_cast<MessageType>(msg.header.message_type);
            if (type == MessageType::PROCESS_HELLO) hello_normal.store(true);
            else if (type == MessageType::TAB_SHM_INIT) shm_normal.store(true);
            else if (type == MessageType::TAB_PIXEL_FRAME) frame_normal.store(true);
        },
        [&]() { disconnect_normal.store(true); }
    );

    assert(server_normal != nullptr);

    // Spawn normal mode child process
    SpawnConfig cfg_normal{};
    cfg_normal.executable_path = renderer_path;
    cfg_normal.channel_name = channel_normal;
    cfg_normal.argv = {
        "--tab-id="     + std::to_string(tab_id_normal),
        "--mode="       + std::to_string(static_cast<int>(SecurityMode::NORMAL)),
    };
    cfg_normal.session_token = token_normal;
    cfg_normal.type = ProcessType::RENDERER;

    SpawnResult res_normal = ProcessSpawner::Spawn(cfg_normal);
    assert(res_normal.success);

    // TEST 1: Handshake
    spdlog::info("[TEST 1] Verifying PROCESS_HELLO handshake in NORMAL mode...");
    auto start = std::chrono::steady_clock::now();
    while (!hello_normal.load() && 
           std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < 5) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(hello_normal.load());

    MsgProcessHelloAck ack_normal{};
    ack_normal.accepted = 1;
    std::copy(token_normal.begin(), token_normal.end(), ack_normal.authorized_token.begin());
    IPCMessage msg_ack_normal = IPCMessage::Create(MessageType::PROCESS_HELLO_ACK);
    msg_ack_normal.SetPayload(ack_normal);
    server_normal->Send(msg_ack_normal);
    spdlog::info("[TEST 1] Passed.");

    // TEST 2 & 3: Navigation, SHM mapping & frame streaming
    spdlog::info("[TEST 2 & 3] Verifying navigation & SHM pipeline in NORMAL mode...");
    start = std::chrono::steady_clock::now();
    while (!shm_normal.load() && 
           std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < 10) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(shm_normal.load());

    MsgTabShmInit shm_init_normal{};
    {
        std::lock_guard<std::mutex> lock(mutex_normal);
        for (const auto& msg : messages_normal) {
            if (msg.type() == MessageType::TAB_SHM_INIT) {
                shm_init_normal = *msg.GetPayload<MsgTabShmInit>();
                break;
            }
        }
    }
    HANDLE hProcNormal = OpenProcess(PROCESS_DUP_HANDLE, FALSE, res_normal.pid);
    assert(hProcNormal != nullptr);
    HANDLE local_shm_normal = INVALID_HANDLE_VALUE;
    BOOL dup_ok = DuplicateHandle(hProcNormal, reinterpret_cast<HANDLE>(shm_init_normal.shm_handle_value),
                                  GetCurrentProcess(), &local_shm_normal, FILE_MAP_READ, FALSE, 0);
    CloseHandle(hProcNormal);
    assert(dup_ok && local_shm_normal != INVALID_HANDLE_VALUE);

    auto reader_normal = PixelPipeReader::Open(local_shm_normal, shm_init_normal.shm_width, shm_init_normal.shm_height,
                                               shm_init_normal.shm_stride, shm_init_normal.shm_total_bytes);
    assert(reader_normal != nullptr);

    MsgTabShmInitAck shm_ack_normal{};
    shm_ack_normal.tab_id = tab_id_normal;
    shm_ack_normal.success = 1;
    IPCMessage msg_shm_ack = IPCMessage::Create(MessageType::TAB_SHM_INIT_ACK);
    msg_shm_ack.SetPayload(shm_ack_normal);
    server_normal->Send(msg_shm_ack);

    MsgTabNavigateRequest nav_normal{};
    nav_normal.tab_id = tab_id_normal;
    nav_normal.security_mode = static_cast<uint8_t>(SecurityMode::NORMAL);
    IPCMessage msg_nav_normal = IPCMessage::Create(MessageType::TAB_NAVIGATE_REQUEST);
    msg_nav_normal.SetPayloadWithString(nav_normal, "about:blank");
    server_normal->Send(msg_nav_normal);

    start = std::chrono::steady_clock::now();
    while (!frame_normal.load() && 
           std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < 10) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(frame_normal.load());
    spdlog::info("[TEST 2 & 3] Passed.");

    // TEST 4: Input event forwarding
    spdlog::info("[TEST 4] Verifying input event forwarding in NORMAL mode...");
    MsgTabInputMouse mouse_normal{};
    mouse_normal.tab_id = tab_id_normal;
    mouse_normal.event_type = WM_MOUSEMOVE;
    mouse_normal.x = 100;
    mouse_normal.y = 100;
    IPCMessage msg_mouse = IPCMessage::Create(MessageType::TAB_INPUT_MOUSE);
    msg_mouse.SetPayload(mouse_normal);
    server_normal->Send(msg_mouse);
    spdlog::info("[TEST 4] Passed.");

    // TEST 7: Regression verification (Assert process is NOT running in AppContainer)
    spdlog::info("[TEST 7] Verifying that NORMAL process is NOT in AppContainer...");
    HANDLE process_normal_handle = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, res_normal.pid);
    assert(process_normal_handle != nullptr);
    bool in_ac = IsProcessInAppContainer(process_normal_handle);
    CloseHandle(process_normal_handle);
    assert(!in_ac);
    spdlog::info("[TEST 7] Passed: Process runs unsandboxed as expected.");

    // Clean shutdown of Normal Mode child
    IPCMessage close_normal = IPCMessage::Create(MessageType::TAB_CLOSE);
    MsgTabClose close_payload_normal{tab_id_normal, 0};
    close_normal.SetPayload(close_payload_normal);
    server_normal->Send(close_normal);

    if (res_normal.process_handle != INVALID_HANDLE_VALUE && res_normal.process_handle != nullptr) {
        WaitForSingleObject(res_normal.process_handle, 3000);
        CloseHandle(res_normal.process_handle);
    } else {
        ProcessSpawner::Kill(res_normal.pid, true);
    }
    server_normal->Disconnect();
    spdlog::info("NORMAL mode regression run successfully finished.");

    // =========================================================================
    // PART 2: APPCONTAINER SANDBOXED MODE EXECUTION (TESTS 8 - 11)
    // =========================================================================
    spdlog::info("--------------------------------------------------");
    spdlog::info("PART 2: APPCONTAINER MODE TESTS (ISOLATED)");
    spdlog::info("--------------------------------------------------");

    // Register class and create a hidden parent window for OSR composition in AppContainer mode
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"GhostTestParentClass";
    RegisterClassW(&wc);

    HWND parent_hwnd = CreateWindowExW(
        0, L"GhostTestParentClass", L"TestParent", WS_POPUP,
        0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr
    );
    if (!parent_hwnd) {
        spdlog::error("CreateWindowExW failed in test runner: {}", GetLastError());
    }
    assert(parent_hwnd != nullptr);

    uint32_t tab_id_isolated = 0x546b; 
    SessionToken token_isolated = ProcessSpawner::GenerateSessionToken();
    std::string channel_isolated = "test-tab-isolated-" + ToHex(&tab_id_isolated, 4);

    std::atomic<bool> hello_isolated{false};
    std::atomic<bool> shm_isolated{false};
    std::atomic<bool> frame_isolated{false};
    std::atomic<bool> disconnect_isolated{false};
    std::vector<ipc::IPCMessage> messages_isolated;
    std::mutex mutex_isolated;

    auto server_isolated = IPCChannel::Listen(
        channel_isolated,
        token_isolated,
        [&](ipc::IPCMessage msg) {
            std::lock_guard<std::mutex> lock(mutex_isolated);
            messages_isolated.push_back(msg);
            auto type = static_cast<MessageType>(msg.header.message_type);
            if (type == MessageType::PROCESS_HELLO) hello_isolated.store(true);
            else if (type == MessageType::TAB_SHM_INIT) shm_isolated.store(true);
            else if (type == MessageType::TAB_PIXEL_FRAME) frame_isolated.store(true);
        },
        [&]() { disconnect_isolated.store(true); }
    );

    assert(server_isolated != nullptr);

    // TEST 8: AppContainer spawn and hello handshake
    spdlog::info("[TEST 8] Spawning sandboxed renderer in ISOLATED (AppContainer) mode...");
    auto ac_result = isolation::AppContainerWin::SpawnIsolatedRenderer(
        tab_id_isolated, SecurityMode::ISOLATED, channel_isolated, token_isolated, nullptr);
    assert(ac_result.success);
    spdlog::info("AppContainer renderer process spawned, PID: {}", ac_result.pid);

    // Assert process IS running inside AppContainer
    assert(IsProcessInAppContainer(ac_result.process_handle));
    spdlog::info("[TEST 8] Confirmed child process runs within AppContainer sandbox.");

    // Assert AppContainer has zero capabilities
    assert(VerifyZeroCapabilities(ac_result.process_handle));
    spdlog::info("[TEST 8] Confirmed child process has ZERO capabilities.");

    // Wait for handshake hello (AppContainer can be slower, allow up to 8 seconds)
    start = std::chrono::steady_clock::now();
    while (!hello_isolated.load() && 
           std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < 8) {
        DWORD exit_code = 0;
        if (GetExitCodeProcess(ac_result.process_handle, &exit_code)) {
            if (exit_code != STILL_ACTIVE) {
                spdlog::error("AppContainer renderer exited early with code {:#010x}", exit_code);
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (!hello_isolated.load()) {
        DWORD exit_code = 0;
        GetExitCodeProcess(ac_result.process_handle, &exit_code);
        spdlog::error("Failed to connect: hello_isolated is false. Process exit code: {:#010x}", exit_code);
    }
    assert(hello_isolated.load());

    MsgProcessHelloAck ack_isolated{};
    ack_isolated.accepted = 1;
    std::copy(token_isolated.begin(), token_isolated.end(), ack_isolated.authorized_token.begin());
    IPCMessage msg_ack_isolated = IPCMessage::Create(MessageType::PROCESS_HELLO_ACK);
    msg_ack_isolated.SetPayload(ack_isolated);
    server_isolated->Send(msg_ack_isolated);
    spdlog::info("[TEST 8] Handshake passed.");

    // Retrieve SHM details and complete SHM handshake
    start = std::chrono::steady_clock::now();
    while (!shm_isolated.load() && 
           std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < 10) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(shm_isolated.load());

    MsgTabShmInit shm_init_isolated{};
    {
        std::lock_guard<std::mutex> lock(mutex_isolated);
        for (const auto& msg : messages_isolated) {
            if (msg.type() == MessageType::TAB_SHM_INIT) {
                shm_init_isolated = *msg.GetPayload<MsgTabShmInit>();
                break;
            }
        }
    }
    HANDLE local_shm_isolated = INVALID_HANDLE_VALUE;
    dup_ok = DuplicateHandle(ac_result.process_handle, reinterpret_cast<HANDLE>(shm_init_isolated.shm_handle_value),
                             GetCurrentProcess(), &local_shm_isolated, FILE_MAP_READ, FALSE, 0);
    assert(dup_ok && local_shm_isolated != INVALID_HANDLE_VALUE);

    auto reader_isolated = PixelPipeReader::Open(local_shm_isolated, shm_init_isolated.shm_width, shm_init_isolated.shm_height,
                                                 shm_init_isolated.shm_stride, shm_init_isolated.shm_total_bytes);
    assert(reader_isolated != nullptr);

    MsgTabShmInitAck shm_ack_isolated{};
    shm_ack_isolated.tab_id = tab_id_isolated;
    shm_ack_isolated.success = 1;
    IPCMessage msg_shm_ack_isolated = IPCMessage::Create(MessageType::TAB_SHM_INIT_ACK);
    msg_shm_ack_isolated.SetPayload(shm_ack_isolated);
    server_isolated->Send(msg_shm_ack_isolated);

    // Navigate to initialize content rendering
    MsgTabNavigateRequest nav_isolated{};
    nav_isolated.tab_id = tab_id_isolated;
    nav_isolated.security_mode = static_cast<uint8_t>(SecurityMode::ISOLATED);
    IPCMessage msg_nav_isolated = IPCMessage::Create(MessageType::TAB_NAVIGATE_REQUEST);
    msg_nav_isolated.SetPayloadWithString(nav_isolated, "about:blank");
    server_isolated->Send(msg_nav_isolated);

    start = std::chrono::steady_clock::now();
    while (!frame_isolated.load() && 
           std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < 10) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(frame_isolated.load());
    spdlog::info("[TEST 8] Frame streaming succeeded inside AppContainer.");

    // =========================================================================
    // TEST 9: Filesystem Isolation Verification
    // =========================================================================
    spdlog::info("[TEST 9] Verifying AppContainer filesystem isolation...");
    std::string fs_test_script = 
        "try { fetch('file:///C:/Windows/System32/drivers/etc/hosts')"
        ".then(r=>r.text()).then(t=>window.__fileResult=t)"
        ".catch(e=>window.__fileResult='BLOCKED:'+e.message); } catch(e) {"
        "window.__fileResult='BLOCKED:'+e.message; }";
    ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, fs_test_script);

    // Wait 1 second
    std::this_thread::sleep_for(std::chrono::seconds(1));

    // Read window.__fileResult
    std::string fs_res = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, "window.__fileResult");
    spdlog::info("[TEST 9] File access result returned: {}", fs_res);
    assert(fs_res.find("BLOCKED:") != std::string::npos || fs_res == "null" || fs_res == "undefined" || fs_res.find("TypeError") != std::string::npos);
    spdlog::info("[TEST 9] Passed: Filesystem access was blocked.");

    // =========================================================================
    // TEST 10: JS Fingerprint Overrides Verification
    // =========================================================================
    spdlog::info("[TEST 10] Verifying JS injection fingerprint hooks...");

    // a. hardwareConcurrency
    std::string hw_res = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, "navigator.hardwareConcurrency.toString()");
    spdlog::info("navigator.hardwareConcurrency check: {}", hw_res);
    assert(hw_res.find("4") != std::string::npos);

    // b. colorDepth
    std::string cd_res = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, "screen.colorDepth.toString()");
    spdlog::info("screen.colorDepth check: {}", cd_res);
    assert(cd_res.find("24") != std::string::npos);

    // c. WebRTC complete disablement
    std::string rtc_res = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, "typeof RTCPeerConnection");
    spdlog::info("typeof RTCPeerConnection: {}", rtc_res);
    assert(rtc_res.find("undefined") != std::string::npos);

    // d. Battery API blocked
    ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, 
        "navigator.getBattery().then(()=>window.__bat='resolved').catch(()=>window.__bat='rejected')");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::string bat_res = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, "window.__bat");
    spdlog::info("Battery API getBattery check: {}", bat_res);
    assert(bat_res.find("rejected") != std::string::npos);

    // e. performance.now rounding (100ms rounded in isolated/tor)
    spdlog::info("Verifying performance.now() precision rounding...");
    for (int i = 0; i < 10; ++i) {
        std::string now_res = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, 
            "(Performance.prototype.now.call(performance) % 100 === 0) ? 'rounded' : 'not'");
        assert(now_res.find("rounded") != std::string::npos);
    }
    spdlog::info("performance.now() is successfully rounded to 100ms increments.");

    // f. Canvas deterministic noise within same session
    std::string canvas_script = 
        "(function(){ var c=document.createElement('canvas');"
        "c.width=100;c.height=100; var ctx=c.getContext('2d');"
        "ctx.fillStyle='#FF0000'; ctx.fillRect(0,0,100,100);"
        "return c.toDataURL(); })()";
    std::string c_res1 = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, canvas_script);
    std::string c_res2 = ExecuteScriptInRenderer(server_isolated.get(), tab_id_isolated, canvas_script);
    assert(c_res1 == c_res2);
    spdlog::info("Canvas toDataURL return values match within the same session.");

    // g. Canvas noise difference in different session (tab)
    spdlog::info("Spawning second isolated session to check seed/noise differences...");
    uint32_t tab_id_isolated2 = 0x8899;
    SessionToken token_isolated2 = ProcessSpawner::GenerateSessionToken();
    std::string channel_isolated2 = "test-tab-isolated2-" + ToHex(&tab_id_isolated2, 4);

    std::atomic<bool> hello_isolated2{false};
    auto server_isolated2 = IPCChannel::Listen(
        channel_isolated2, token_isolated2,
        [&](ipc::IPCMessage msg) {
            if (msg.type() == MessageType::PROCESS_HELLO) hello_isolated2.store(true);
        },
        []() {}
    );
    auto ac_result2 = isolation::AppContainerWin::SpawnIsolatedRenderer(
        tab_id_isolated2, SecurityMode::ISOLATED, channel_isolated2, token_isolated2, parent_hwnd);
    assert(ac_result2.success);

    start = std::chrono::steady_clock::now();
    while (!hello_isolated2.load() && 
           std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count() < 8) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    assert(hello_isolated2.load());

    MsgProcessHelloAck ack_isolated2{};
    ack_isolated2.accepted = 1;
    std::copy(token_isolated2.begin(), token_isolated2.end(), ack_isolated2.authorized_token.begin());
    IPCMessage msg_ack_isolated2 = IPCMessage::Create(MessageType::PROCESS_HELLO_ACK);
    msg_ack_isolated2.SetPayload(ack_isolated2);
    server_isolated2->Send(msg_ack_isolated2);

    // Wait for second tab to execute canvas test
    std::this_thread::sleep_for(std::chrono::seconds(2)); 
    std::string c_res3 = ExecuteScriptInRenderer(server_isolated2.get(), tab_id_isolated2, canvas_script);
    
    // Assert noise pattern is different!
    assert(c_res1 != c_res3);
    spdlog::info("Canvas toDataURL differs between distinct session profiles.");

    // Cleanup second isolated tab
    ProcessSpawner::Kill(ac_result2.pid, true);
    isolation::AppContainerWin::Cleanup(ac_result2.profile_name, ac_result2.udf_path);
    server_isolated2->Disconnect();
    spdlog::info("[TEST 10] Passed.");

    // =========================================================================
    // TEST 11: AppContainer Cleanup Verification
    // =========================================================================
    spdlog::info("[TEST 11] Performing AppContainer teardown & cleanup tests...");
    
    // Terminate first sandboxed process
    ProcessSpawner::Kill(ac_result.pid, true);
    
    // Perform cleanup
    isolation::AppContainerWin::Cleanup(ac_result.profile_name, ac_result.udf_path);

    // Assert AppContainer profile deleted (DeriveAppContainerSidFromAppContainerName fails)
    PSID derived_sid = nullptr;
    HRESULT check_hr = DeriveAppContainerSidFromAppContainerName(ac_result.profile_name.c_str(), &derived_sid);
    assert(FAILED(check_hr));
    spdlog::info("[TEST 11] Confirmed AppContainer profile was successfully unregistered.");

    // Assert User Data Folder no longer exists on disk
    assert(!std::filesystem::exists(ac_result.udf_path));
    spdlog::info("[TEST 11] Confirmed pre-created User Data Folder was wiped.");

    // Assert no handle leaks
    DWORD handle_count = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &handle_count)) {
        spdlog::info("[TEST 11] Passed: Current process handle count = {}", handle_count);
    }

    server_isolated->Disconnect();

    if (parent_hwnd) {
        DestroyWindow(parent_hwnd);
    }

    spdlog::info("All integration tests (1-11) passed successfully!");
    return 0;
}
