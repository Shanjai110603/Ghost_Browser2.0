#include "IPCChannel.h"
#include <stdexcept>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <unordered_map>
#include <future>
#include <spdlog/spdlog.h>
#include "../../security_constants.h"

#ifdef _WIN32
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <wil/resource.h>
#include <wil/win32_helpers.h>
#include "SecurityUtils.h"
#endif

namespace ghost {

struct IPCChannel::Impl {
    HANDLE pipe_handle = INVALID_HANDLE_VALUE;
    bool is_server = false;
    SessionToken our_token{};
    SessionToken expected_token{};
    std::atomic<bool> connected{false};
    std::atomic<uint64_t> sequence_id{1};
    std::atomic<uint64_t> messages_sent{0};
    std::atomic<uint64_t> messages_received{0};
    std::atomic<uint64_t> messages_rejected{0};
    std::atomic<uint64_t> consecutive_rejections{0};
    std::thread recv_thread;
    std::mutex send_mutex;
    MessageCallback on_message;
    DisconnectCallback on_disconnect;
    // Pending SendAndWait slots:
    std::mutex pending_mutex;
    std::unordered_map<uint64_t, std::promise<ipc::IPCMessage>> pending_responses;

    HANDLE stop_event = INVALID_HANDLE_VALUE;

    static void RecvLoop(Impl* impl, const std::string& channel_name);
};

#ifdef _WIN32

static std::wstring ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int size = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), nullptr, 0);
    std::wstring result(size, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), &result[0], size);
    return result;
}

static std::wstring BuildPipeName(const std::string& channel_name) {
    for (char c : channel_name) {
        if (!isalnum(c) && c != '-') {
            throw std::invalid_argument("channel_name contains invalid characters");
        }
    }
    return L"\\\\.\\pipe\\GhostBrowser\\" + ToWide(channel_name);
}
// BuildSecurityAttributes was removed in favor of ghost::security::BuildTwoAceDACL


enum class ValidationResult {
    VALID,
    BAD_MAGIC,
    BAD_VERSION,
    PAYLOAD_TOO_LARGE,
    TOKEN_MISMATCH,
};

static ValidationResult ValidateHeader(const ipc::IPCHeader& header, const SessionToken& expected_token) {
    if (header.magic != security::IPC_MAGIC_BYTES)
        return ValidationResult::BAD_MAGIC;
    if (header.version != security::IPC_PROTOCOL_VERSION)
        return ValidationResult::BAD_VERSION;
    if (header.payload_size > security::IPC_MAX_PAYLOAD_BYTES)
        return ValidationResult::PAYLOAD_TOO_LARGE;
    if (header.session_token != expected_token)
        return ValidationResult::TOKEN_MISMATCH;
    return ValidationResult::VALID;
}

static bool OverlappedIoWait(HANDLE handle, OVERLAPPED* ov, HANDLE stop_event, DWORD& bytes_transferred) {
    HANDLE wait_handles[] = { ov->hEvent, stop_event };
    DWORD wait_res = WaitForMultipleObjects(2, wait_handles, FALSE, INFINITE);
    if (wait_res == WAIT_OBJECT_0 + 1) { // stop_event signaled
        CancelIoEx(handle, ov);
        return false;
    }
    if (wait_res == WAIT_OBJECT_0) {
        BOOL ok = GetOverlappedResult(handle, ov, &bytes_transferred, FALSE);
        if (!ok && GetLastError() == ERROR_MORE_DATA) {
            return true;
        }
        return ok != 0;
    }
    return false;
}

void IPCChannel::Impl::RecvLoop(Impl* impl, const std::string& channel_name) {
    wil::unique_handle ov_event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    OVERLAPPED ov{};
    ov.hEvent = ov_event.get();

    if (impl->is_server) {
        spdlog::debug("Server RecvLoop waiting for client on {}", channel_name);
        BOOL connected = ConnectNamedPipe(impl->pipe_handle, &ov);
        if (!connected) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                DWORD bytes = 0;
                if (!OverlappedIoWait(impl->pipe_handle, &ov, impl->stop_event, bytes)) {
                    return; // Stopped or error
                }
            } else if (err == ERROR_PIPE_CONNECTED) {
                connected = TRUE;
                SetEvent(ov.hEvent);
            } else if (err != ERROR_IO_PENDING) {
                printf("ConnectNamedPipe failed: %lu\n", err);
                spdlog::error("ConnectNamedPipe failed: {}", err);
                return;
            }
        }

        // Server Handshake
        // 1. Write Magic Bytes
        DWORD bytes_written = 0;
        if (!WriteFile(impl->pipe_handle, &security::IPC_MAGIC_BYTES, 4, &bytes_written, &ov)) {
            if (GetLastError() == ERROR_IO_PENDING) {
                if (!OverlappedIoWait(impl->pipe_handle, &ov, impl->stop_event, bytes_written)) return;
            } else return;
        }

        // 2. Read Session Token
        SessionToken client_token{};
        DWORD bytes_read = 0;
        ResetEvent(ov.hEvent);
        if (!ReadFile(impl->pipe_handle, client_token.data(), 32, &bytes_read, &ov)) {
            if (GetLastError() == ERROR_IO_PENDING) {
                if (!OverlappedIoWait(impl->pipe_handle, &ov, impl->stop_event, bytes_read)) return;
            } else return;
        }

        if (client_token != impl->expected_token) {
            spdlog::error("IPC Server rejected connection due to token mismatch");
            return;
        }
    }
    impl->connected = true;
    spdlog::debug("IPCChannel {} connected.", channel_name);

    while (true) {
        bool has_more_data = false;
        ipc::IPCHeader header{};
        DWORD bytes_read = 0;
        ResetEvent(ov.hEvent);
        BOOL ok = ReadFile(impl->pipe_handle, &header, sizeof(header), &bytes_read, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                if (!OverlappedIoWait(impl->pipe_handle, &ov, impl->stop_event, bytes_read)) {
                    break;
                }
                if (GetLastError() == ERROR_MORE_DATA) {
                    has_more_data = true;
                    bytes_read = sizeof(header);
                }
            } else if (err == ERROR_MORE_DATA) {
                has_more_data = true;
                bytes_read = sizeof(header);
            } else {
                if (err != ERROR_BROKEN_PIPE) spdlog::error("ReadFile header failed: {}", err);
                break;
            }
        }

        if (bytes_read != sizeof(header)) {
            break;
        }

        ValidationResult vr = ValidateHeader(header, impl->expected_token);
        if (vr != ValidationResult::VALID) {
            impl->messages_rejected++;
            impl->consecutive_rejections++;

            if (vr == ValidationResult::BAD_MAGIC) spdlog::warn("IPC BAD_MAGIC on {}", channel_name);
            else if (vr == ValidationResult::BAD_VERSION) spdlog::warn("IPC BAD_VERSION on {}", channel_name);
            else if (vr == ValidationResult::PAYLOAD_TOO_LARGE) spdlog::warn("IPC PAYLOAD_TOO_LARGE on {}", channel_name);
            else if (vr == ValidationResult::TOKEN_MISMATCH) spdlog::error("IPC TOKEN_MISMATCH on {}", channel_name);

            // In PIPE_READMODE_MESSAGE mode, if we read only sizeof(IPCHeader) bytes but
            // the message is larger (ERROR_MORE_DATA), the remaining bytes of this message
            // are still in the pipe buffer and will corrupt the next read. Drain them here.
            if (has_more_data) {
                constexpr DWORD kDrainMax = 4096;
                std::vector<uint8_t> drain_buf(kDrainMax);
                while (true) {
                    DWORD drained = 0;
                    ResetEvent(ov.hEvent);
                    BOOL d_ok = ReadFile(impl->pipe_handle, drain_buf.data(), kDrainMax, &drained, &ov);
                    if (!d_ok) {
                        DWORD err = GetLastError();
                        if (err == ERROR_IO_PENDING) {
                            if (!OverlappedIoWait(impl->pipe_handle, &ov, impl->stop_event, drained)) {
                                break;
                            }
                            if (GetLastError() != ERROR_MORE_DATA) {
                                break; // Message fully read
                            }
                        } else if (err == ERROR_MORE_DATA) {
                            continue; // Still more data
                        } else {
                            break; // Error/disconnect
                        }
                    } else {
                        break; // ReadFile returned TRUE, message fully read
                    }
                }
            }

            if (impl->consecutive_rejections >= security::IPC_MAX_REJECT_BEFORE_KILL) {
                spdlog::critical("IPCChannel {} hit max rejections. Terminating connection.", channel_name);
                break;
            }
            continue;
        }


        impl->consecutive_rejections = 0;

        std::vector<uint8_t> payload(header.payload_size);
        if (header.payload_size > 0) {
            ResetEvent(ov.hEvent);
            DWORD payload_read = 0;
            BOOL p_ok = ReadFile(impl->pipe_handle, payload.data(), header.payload_size, &payload_read, &ov);
            if (!p_ok) {
                DWORD err = GetLastError();
                if (err == ERROR_IO_PENDING) {
                    if (!OverlappedIoWait(impl->pipe_handle, &ov, impl->stop_event, payload_read)) {
                        break;
                    }
                } else if (err == ERROR_MORE_DATA) {
                    payload_read = header.payload_size;
                } else {
                    if (err != ERROR_BROKEN_PIPE) spdlog::error("ReadFile payload failed: {}", err);
                    break;
                }
            }
            if (payload_read != header.payload_size) break;
        }

        impl->messages_received++;
        ipc::IPCMessage msg;
        msg.header = header;
        msg.payload = std::move(payload);

        // Check if it's a response to SendAndWait
        bool handled_as_response = false;
        {
            std::lock_guard<std::mutex> lock(impl->pending_mutex);
            auto it = impl->pending_responses.find(msg.header.sequence_id);
            if (it != impl->pending_responses.end()) {
                it->second.set_value(msg);
                impl->pending_responses.erase(it);
                handled_as_response = true;
            }
        }

        if (!handled_as_response && impl->on_message) {
            impl->on_message(std::move(msg));
        }
    }

    impl->connected = false;
    spdlog::debug("IPCChannel {} disconnected.", channel_name);
    
    // Fulfill any pending promises with disconnect error (std::promise broken promise exception if not set)
    {
        std::lock_guard<std::mutex> lock(impl->pending_mutex);
        for (auto& [seq, prom] : impl->pending_responses) {
            // We set an empty/invalid message to signal timeout/disconnect
            prom.set_value(ipc::IPCMessage{}); 
        }
        impl->pending_responses.clear();
    }

    if (impl->on_disconnect) {
        impl->on_disconnect();
    }
}

IPCChannel::IPCChannel() : impl_(std::make_unique<Impl>()) {
    impl_->stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

IPCChannel::~IPCChannel() {
    // Signal the recv thread to stop and wait for it to finish.
    // This must happen BEFORE closing stop_event (recv thread uses it for I/O wait).
    Disconnect();
    if (impl_->recv_thread.joinable()) {
        impl_->recv_thread.join();
    }
    if (impl_->stop_event != INVALID_HANDLE_VALUE) {
        CloseHandle(impl_->stop_event);
        impl_->stop_event = INVALID_HANDLE_VALUE;
    }
}

std::unique_ptr<IPCChannel> IPCChannel::Listen(
    const std::string& channel_name,
    const SessionToken& expected_token,
    MessageCallback on_message,
    DisconnectCallback on_disconnect
) {
    auto channel = std::unique_ptr<IPCChannel>(new IPCChannel());
    channel->impl_->is_server = true;
    channel->impl_->expected_token = expected_token;
    channel->impl_->our_token = expected_token; // Server uses same token to reply
    channel->impl_->on_message = std::move(on_message);
    channel->impl_->on_disconnect = std::move(on_disconnect);

    std::wstring pipe_name = BuildPipeName(channel_name);

    auto managed_sa = ghost::security::BuildTwoAceDACL(GENERIC_ALL, GENERIC_READ | GENERIC_WRITE);
    if (!managed_sa) {
        spdlog::error("Failed to build security attributes for {}", channel_name);
        return nullptr;
    }

    HANDLE pipe = CreateNamedPipeW(
        pipe_name.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
        1,
        65536,
        65536,
        0,
        &managed_sa->sa
    );

    if (pipe == INVALID_HANDLE_VALUE) {
        printf("CreateNamedPipeW failed: %lu\n", GetLastError());
        spdlog::error("CreateNamedPipeW failed: {}", GetLastError());
        return nullptr;
    }

    channel->impl_->pipe_handle = pipe;
    channel->impl_->recv_thread = std::thread(IPCChannel::Impl::RecvLoop, channel->impl_.get(), channel_name);
    return channel;
}

std::unique_ptr<IPCChannel> IPCChannel::Connect(
    const std::string& channel_name,
    const SessionToken& session_token
) {
    auto channel = std::unique_ptr<IPCChannel>(new IPCChannel());
    channel->impl_->is_server = false;
    channel->impl_->our_token = session_token;
    channel->impl_->expected_token = session_token;

    std::wstring pipe_name = BuildPipeName(channel_name);

    HANDLE pipe = INVALID_HANDLE_VALUE;
    int retries = 0;
    while (true) {
        pipe = CreateFileW(
            pipe_name.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr
        );

        if (pipe != INVALID_HANDLE_VALUE) {
            break;
        }

        if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            Sleep(10);
            retries++;
            if (retries > 100) {
                printf("CreateFileW timed out for %ws\n", pipe_name.c_str());
                return nullptr;
            }
            continue;
        }

        if (GetLastError() != ERROR_PIPE_BUSY) {
            printf("CreateFileW failed: %lu\n", GetLastError());
            spdlog::error("CreateFileW failed: {}", GetLastError());
            return nullptr;
        }

        if (!WaitNamedPipeW(pipe_name.c_str(), 5000)) {
            if (GetLastError() == ERROR_FILE_NOT_FOUND) {
                Sleep(10);
                continue;
            }
            printf("WaitNamedPipeW failed: %lu\n", GetLastError());
            spdlog::error("WaitNamedPipeW failed: {}", GetLastError());
            return nullptr;
        }
    }

    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

    OVERLAPPED ov = {0};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) {
        CloseHandle(pipe);
        return nullptr;
    }

    // Check magic
    char magic[4] = {0};
    DWORD bytes = 0;
    if (!ReadFile(pipe, magic, 4, &bytes, &ov)) {
        if (GetLastError() == ERROR_IO_PENDING) {
            if (!GetOverlappedResult(pipe, &ov, &bytes, TRUE)) {
                spdlog::error("Failed to read magic bytes (async)");
                CloseHandle(ov.hEvent);
                CloseHandle(pipe);
                return nullptr;
            }
        } else {
            spdlog::error("Failed to read magic bytes");
            CloseHandle(ov.hEvent);
            CloseHandle(pipe);
            return nullptr;
        }
    }

    if (memcmp(magic, &security::IPC_MAGIC_BYTES, 4) != 0) {
        spdlog::error("Invalid IPC magic bytes");
        CloseHandle(ov.hEvent);
        CloseHandle(pipe);
        return nullptr;
    }

    // Write session token
    ResetEvent(ov.hEvent);
    if (!WriteFile(pipe, (PVOID)session_token.data(), 32, &bytes, &ov)) {
        if (GetLastError() == ERROR_IO_PENDING) {
            if (!GetOverlappedResult(pipe, &ov, &bytes, TRUE)) {
                spdlog::error("Failed to write session token (async)");
                CloseHandle(ov.hEvent);
                CloseHandle(pipe);
                return nullptr;
            }
        } else {
            spdlog::error("Failed to write session token");
            CloseHandle(ov.hEvent);
            CloseHandle(pipe);
            return nullptr;
        }
    }
    
    CloseHandle(ov.hEvent);

    channel->impl_->pipe_handle = pipe;
    channel->impl_->recv_thread = std::thread(IPCChannel::Impl::RecvLoop, channel->impl_.get(), channel_name);
    
    // Wait for RecvLoop to set connected
    // For client, as soon as CreateFileW succeeds we are connected.
    channel->impl_->connected = true;
    return channel;
}

bool IPCChannel::Send(ipc::IPCMessage msg) {
    if (!impl_->connected || impl_->pipe_handle == INVALID_HANDLE_VALUE) return false;

    if (msg.header.sequence_id == 0) {
        msg.header.sequence_id = impl_->sequence_id.fetch_add(1);
    }
    msg.header.session_token = impl_->our_token;

    std::vector<uint8_t> buffer = msg.Serialize();

    std::lock_guard<std::mutex> lock(impl_->send_mutex);
    
    wil::unique_handle ov_event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    OVERLAPPED ov{};
    ov.hEvent = ov_event.get();

    DWORD bytes_written = 0;
    BOOL ok = WriteFile(impl_->pipe_handle, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_written, &ov);
    if (!ok) {
        DWORD err = GetLastError();
        if (err == ERROR_IO_PENDING) {
            if (!OverlappedIoWait(impl_->pipe_handle, &ov, impl_->stop_event, bytes_written)) {
                return false;
            }
        } else {
            spdlog::error("WriteFile failed: {}", err);
            return false;
        }
    }
    if (bytes_written != buffer.size()) {
        spdlog::error("WriteFile incomplete write: {} of {}", bytes_written, buffer.size());
        return false;
    }

    impl_->messages_sent++;
    spdlog::trace("Sent message type={:#x} seq={} size={}", msg.header.message_type, msg.header.sequence_id, buffer.size());
    return true;
}

std::optional<ipc::IPCMessage> IPCChannel::SendAndWait(ipc::IPCMessage request, uint32_t timeout_ms) {
    std::future<ipc::IPCMessage> fut;
    uint64_t seq;
    {
        // Pre-allocate the sequence ID so we can register the promise BEFORE sending.
        // This avoids the race where Send() increments the counter and fires the response
        // before we register the promise.
        seq = impl_->sequence_id.fetch_add(1);
        request.header.sequence_id = seq; // Pin the sequence_id on the outgoing message

        std::lock_guard<std::mutex> lock(impl_->pending_mutex);
        fut = impl_->pending_responses[seq].get_future();
    }

    if (!Send(std::move(request))) {
        std::lock_guard<std::mutex> lock(impl_->pending_mutex);
        impl_->pending_responses.erase(seq);
        return std::nullopt;
    }

    if (fut.wait_for(std::chrono::milliseconds(timeout_ms)) == std::future_status::ready) {
        ipc::IPCMessage resp = fut.get();
        if (resp.header.magic == 0) return std::nullopt; // Empty msg indicates disconnect
        return resp;
    }

    // Timeout
    {
        std::lock_guard<std::mutex> lock(impl_->pending_mutex);
        impl_->pending_responses.erase(seq);
    }
    return std::nullopt;
}

void IPCChannel::Disconnect() {
    impl_->connected.store(false);
    // Always signal stop event to unblock the recv thread,
    // even if already disconnected (remote end may have closed connection first).
    if (impl_->stop_event != INVALID_HANDLE_VALUE) {
        SetEvent(impl_->stop_event);
    }
    if (impl_->pipe_handle != INVALID_HANDLE_VALUE) {
        CancelIoEx(impl_->pipe_handle, nullptr);
    }
}

bool IPCChannel::IsConnected() const {
    return impl_->connected.load();
}

void IPCChannel::SetMessageCallback(MessageCallback callback) {
    impl_->on_message = std::move(callback);
}

void IPCChannel::SetDisconnectCallback(DisconnectCallback callback) {
    impl_->on_disconnect = std::move(callback);
}

uint64_t IPCChannel::MessagesSent() const { return impl_->messages_sent.load(); }
uint64_t IPCChannel::MessagesReceived() const { return impl_->messages_received.load(); }
uint64_t IPCChannel::MessagesRejected() const { return impl_->messages_rejected.load(); }
uint64_t IPCChannel::ConsecutiveRejections() const { return impl_->consecutive_rejections.load(); }

#else // !_WIN32
// Linux/macOS stubs remain as-is or unimplemented
IPCChannel::IPCChannel() : impl_(std::make_unique<Impl>()) {}
IPCChannel::~IPCChannel() {}
std::unique_ptr<IPCChannel> IPCChannel::Listen(const std::string&, const SessionToken&, MessageCallback, DisconnectCallback) { return nullptr; }
std::unique_ptr<IPCChannel> IPCChannel::Connect(const std::string&, const SessionToken&) { return nullptr; }
void IPCChannel::SetMessageCallback(MessageCallback) {}
void IPCChannel::SetDisconnectCallback(DisconnectCallback) {}
bool IPCChannel::Send(ipc::IPCMessage) { return false; }
std::optional<ipc::IPCMessage> IPCChannel::SendAndWait(ipc::IPCMessage, uint32_t) { return std::nullopt; }
void IPCChannel::Disconnect() {}
bool IPCChannel::IsConnected() const { return false; }
uint64_t IPCChannel::MessagesSent() const { return 0; }
uint64_t IPCChannel::MessagesReceived() const { return 0; }
uint64_t IPCChannel::MessagesRejected() const { return 0; }
uint64_t IPCChannel::ConsecutiveRejections() const { return 0; }
#endif

} // namespace ghost
