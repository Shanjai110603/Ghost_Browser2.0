#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <spdlog/spdlog.h>
#include <string>
#include <vector>
#include <algorithm>
#include <type_traits>
#include <filesystem>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_sinks.h>
#include "src/ipc/MessageTypes.h"
#include "src/ipc/IPCChannel.h"
#include "WebViewHost.h"
#include "JSInjector.h"

using namespace ghost;

template<typename T>
T ParseArg(int argc, char* argv[], const std::string& prefix) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind(prefix + "=", 0) == 0) {
            std::string val = arg.substr(prefix.size() + 1);
            if constexpr (std::is_same_v<T, uint32_t>) {
                try {
                    return static_cast<uint32_t>(std::stoul(val));
                } catch (...) {
                    return 0;
                }
            } else if constexpr (std::is_same_v<T, int>) {
                try {
                    return std::stoi(val);
                } catch (...) {
                    return 0;
                }
            } else if constexpr (std::is_same_v<T, std::string>) {
                return val;
            }
        }
    }
    return T{};
}

SessionToken ParseTokenArg(int argc, char* argv[], const std::string& prefix) {
    std::string token_hex = ParseArg<std::string>(argc, argv, prefix);
    SessionToken token{};
    if (token_hex.length() == 64) {
        for (size_t i = 0; i < 32; ++i) {
            std::string byteString = token_hex.substr(i * 2, 2);
            try {
                token[i] = static_cast<uint8_t>(std::stoul(byteString, nullptr, 16));
            } catch (...) {
                token[i] = 0;
            }
        }
    }
    return token;
}

std::wstring Utf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int size = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (size <= 0) return L"";
    std::wstring wstr(size - 1, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, &wstr[0], size);
    return wstr;
}

std::wstring GetTempDataFolder(uint32_t tab_id, ipc::SecurityMode mode) {
    wchar_t temp_path[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_path);
    wchar_t user_data_folder[MAX_PATH];
    swprintf_s(user_data_folder, L"%sGhostBrowser-UserData-%u-%d", temp_path, tab_id, static_cast<int>(mode));
    return user_data_folder;
}

int main(int argc, char* argv[]) {
    // 0. Set DPI Awareness to prevent WebView2 DPI mismatch errors
    SetProcessDPIAware();

    // 1. Read CLI args
    uint32_t tab_id = ParseArg<uint32_t>(argc, argv, "--tab-id");
    ipc::SecurityMode mode = static_cast<ipc::SecurityMode>(ParseArg<int>(argc, argv, "--mode"));
    std::string channel = ParseArg<std::string>(argc, argv, "--ipc-channel");
    SessionToken token = ParseTokenArg(argc, argv, "--token");

    // Initialize spdlog console sink for debugging child processes
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [Renderer-%t] %v");
    spdlog::info("ghost_renderer starting: tab_id={} mode={} channel={}", tab_id, static_cast<int>(mode), channel);

    // 2. Connect to IPC channel
    auto ipc = IPCChannel::Connect(channel, token);
    if (!ipc) {
        spdlog::critical("Renderer tab {} cannot connect to IPC channel: {}", tab_id, channel);
        return 1;
    }

    // 3. Send PROCESS_HELLO
    ipc::MsgProcessHello hello{};
    hello.process_type = 0;  // RENDERER
    hello.tab_id       = tab_id;
    hello.pid          = GetCurrentProcessId();
    std::copy(token.begin(), token.end(), hello.proposed_token.begin());

    ipc::IPCMessage hello_msg = ipc::IPCMessage::Create(ipc::MessageType::PROCESS_HELLO);
    hello_msg.SetPayload(hello);

    // Wait for PROCESS_HELLO_ACK
    auto ack = ipc->SendAndWait(hello_msg, 5000);
    if (!ack) {
        spdlog::critical("Renderer tab {} did not receive PROCESS_HELLO_ACK", tab_id);
        return 1;
    }
    auto ack_payload = ack->GetPayload<ipc::MsgProcessHelloAck>();
    if (!ack_payload || ack_payload->accepted != 1) {
        spdlog::critical("Renderer tab {} handshake rejected", tab_id);
        return 1;
    }

    // 4. Initialize COM (required for WebView2)
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // 5. Get user data folder path
    std::wstring udf = Utf8ToWide(ParseArg<std::string>(argc, argv, "--udf"));

    // CRITICAL: Do NOT call std::filesystem::remove_all on the UDF for
    // ISOLATED or TOR modes. The Orchestrator pre-created this folder and
    // set the AppContainer DACL. Deleting it destroys those permissions.
    // Only clean up for NORMAL and STEALTH modes where the renderer owns the UDF.
    if (mode != ipc::SecurityMode::ISOLATED && mode != ipc::SecurityMode::TOR) {
        if (!udf.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(udf, ec);
        }
    }

    // If UDF path was not provided on command line (fallback for non-sandboxed modes):
    if (udf.empty()) {
        udf = GetTempDataFolder(tab_id, mode);
        std::error_code ec;
        std::filesystem::remove_all(udf, ec);
    }

    // Initialize file logger inside UDF
    if (!udf.empty()) {
        try {
            std::wstring log_path = udf + L"\\ghost_renderer.log";
            int wlen = WideCharToMultiByte(CP_UTF8, 0, log_path.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string log_path_utf8(wlen - 1, 0);
            WideCharToMultiByte(CP_UTF8, 0, log_path.c_str(), -1, &log_path_utf8[0], wlen, nullptr, nullptr);

            auto file_sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(log_path_utf8, true);
            file_sink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [Renderer-%t] %v");
            
            auto console_sink = std::make_shared<spdlog::sinks::stdout_sink_mt>();
            console_sink->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] [Renderer-%t] %v");

            auto logger = std::make_shared<spdlog::logger>("multi_sink", spdlog::sinks_init_list{file_sink, console_sink});
            spdlog::set_default_logger(logger);
            spdlog::info("File logger initialized inside AppContainer UDF at: {}", log_path_utf8);
        } catch (...) {
            // Fallback to console
        }
    }

    // Parse optional parent HWND from CLI
    std::string parent_hwnd_str = ParseArg<std::string>(argc, argv, "--parent-hwnd");
    HWND parent_hwnd = nullptr;
    if (!parent_hwnd_str.empty()) {
        try {
            parent_hwnd = reinterpret_cast<HWND>(std::stoull(parent_hwnd_str, nullptr, 0));
        } catch (...) {}
    }

    // 6. Initialize WebViewHost
    auto web_host = std::make_unique<renderer::WebViewHost>(tab_id, mode, ipc.get());
    if (!web_host->Initialize(tab_id, mode, udf, parent_hwnd)) {
        spdlog::critical("WebViewHost init failed for tab {}", tab_id);
        CoUninitialize();
        return 1;
    }

    // 7. Set up IPC message handler for incoming orchestrator messages
    ipc->SetMessageCallback([&web_host](ipc::IPCMessage msg) {
        auto type = static_cast<ipc::MessageType>(msg.header.message_type);
        switch (type) {
            case ipc::MessageType::TAB_NAVIGATE_REQUEST: {
                auto payload_opt = msg.GetPayloadWithString<ipc::MsgTabNavigateRequest>();
                if (payload_opt) {
                    auto [nav, url] = *payload_opt;
                    // convert url string to wstring
                    int size = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, nullptr, 0);
                    if (size > 0) {
                        std::wstring wurl(size - 1, 0);
                        MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, &wurl[0], size);
                        web_host->Navigate(wurl);
                    }
                }
                break;
            }
            case ipc::MessageType::TAB_INPUT_MOUSE: {
                auto input = msg.GetPayload<ipc::MsgTabInputMouse>();
                if (input) web_host->HandleMouseInput(*input);
                break;
            }
            case ipc::MessageType::TAB_INPUT_KEYBOARD: {
                auto input = msg.GetPayload<ipc::MsgTabInputKeyboard>();
                if (input) web_host->HandleKeyboardInput(*input);
                break;
            }
            case ipc::MessageType::TAB_INPUT_SCROLL: {
                auto input = msg.GetPayload<ipc::MsgTabInputScroll>();
                if (input) web_host->HandleScrollInput(*input);
                break;
            }
            case ipc::MessageType::TAB_RESIZE: {
                auto resize = msg.GetPayload<ipc::MsgTabResize>();
                if (resize) web_host->HandleResize(*resize);
                break;
            }
            case ipc::MessageType::TAB_EXECUTE_SCRIPT: {
                auto exec_opt = msg.GetPayloadWithString<ipc::MsgTabExecuteScript>();
                if (exec_opt) {
                    auto [info, script] = *exec_opt;
                    int size = MultiByteToWideChar(CP_UTF8, 0, script.c_str(), -1, nullptr, 0);
                    if (size > 0) {
                        std::wstring wscript(size - 1, 0);
                        MultiByteToWideChar(CP_UTF8, 0, script.c_str(), -1, &wscript[0], size);
                        web_host->ExecuteScript(msg.header.sequence_id, wscript);
                    }
                }
                break;
            }
            case ipc::MessageType::TAB_CLOSE: {
                spdlog::info("Tab {} received close signal", web_host->GetTabId());
                PostQuitMessage(0);
                break;
            }
            default: break;
        }
    });

    // 8. Run Windows message pump
    MSG win_msg{};
    while (GetMessageW(&win_msg, nullptr, 0, 0)) {
        TranslateMessage(&win_msg);
        DispatchMessageW(&win_msg);
    }

    CoUninitialize();
    return 0;
}