#pragma once

#include <cstdint>
#include <array>
#include <string>
#include <vector>
#include <optional>
#include <cstring>
#include <type_traits>
#include "../../security_constants.h"

namespace ghost {
namespace ipc {

using SessionToken = std::array<uint8_t, 32>;

enum class SecurityMode : uint8_t {
    NORMAL   = 0,
    STEALTH  = 1,
    ISOLATED = 2,
    TOR      = 3,
};

enum class ProcessType : uint8_t {
    RENDERER    = 0,
    NET_ENGINE  = 1,
    AI_WORKER   = 2,
    TOR_CTRL    = 3,
};

enum class Severity : uint8_t {
    INFO     = 0,
    LOW      = 1,
    MEDIUM   = 2,
    HIGH     = 3,
    CRITICAL = 4,
};

enum class MessageType : uint32_t {
    TAB_NAVIGATE_REQUEST      = 0x0001,
    TAB_NAVIGATE_COMPLETE     = 0x0002,
    TAB_PIXEL_FRAME           = 0x0003,
    TAB_CLOSE                 = 0x0004,
    TAB_TITLE_UPDATE          = 0x0005,
    TAB_FAVICON_UPDATE        = 0x0006,
    TAB_LOAD_PROGRESS         = 0x0007,
    SHIELD_MODE_CHANGE        = 0x0010,
    PERMISSION_DENIED         = 0x0011,
    TLS_INFO_UPDATE           = 0x0012,
    DNS_RESOLVE_REQUEST       = 0x0020,
    DNS_RESOLVE_RESPONSE      = 0x0021,
    TOR_CIRCUIT_STATUS        = 0x0030,
    TOR_NEW_IDENTITY_REQUEST  = 0x0031,
    TOR_BOOTSTRAP_PROGRESS    = 0x0032,
    AI_QUERY_REQUEST          = 0x0040,
    AI_QUERY_RESPONSE         = 0x0041,
    AI_QUERY_STREAM_CHUNK     = 0x0042,
    AI_QUERY_CANCELLED        = 0x0043,
    DOWNLOAD_INTERCEPT        = 0x0050,
    DOWNLOAD_RELEASE_APPROVE  = 0x0051,
    DOWNLOAD_DISCARD          = 0x0052,
    CLIPBOARD_WRITE           = 0x0060,
    CLIPBOARD_READ_REQUEST    = 0x0061,
    CLIPBOARD_READ_RESPONSE   = 0x0062,
    PROCESS_CRASH_REPORT      = 0x0070,
    SECURITY_EVENT            = 0x0071,
    SANDBOX_VIOLATION         = 0x0072,
    PROCESS_HELLO             = 0x0080,
    PROCESS_HELLO_ACK         = 0x0081,
    TAB_INPUT_MOUSE           = 0x0090,
    TAB_INPUT_KEYBOARD        = 0x0091,
    TAB_INPUT_SCROLL          = 0x0092,
    TAB_RESIZE                = 0x0093,
    TAB_SHM_INIT              = 0x0094,
    TAB_SHM_INIT_ACK          = 0x0095,
    TAB_EXECUTE_SCRIPT        = 0x0096,
    TAB_EXECUTE_SCRIPT_RESPONSE = 0x0097,
};

#pragma pack(push, 1)
struct IPCHeader {
    uint32_t magic;                  // Must equal ghost::security::IPC_MAGIC_BYTES
    uint32_t version;                // Must equal ghost::security::IPC_PROTOCOL_VERSION
    uint32_t message_type;           // Cast to MessageType enum
    uint32_t payload_size;           // Bytes following header. Hard max: IPC_MAX_PAYLOAD_BYTES
    uint64_t sequence_id;            // Monotonically increasing per sender, starts at 1
    std::array<uint8_t, 32> session_token; // HMAC-SHA256 session token
};
#pragma pack(pop)
static_assert(sizeof(IPCHeader) == 56, "IPCHeader must be exactly 56 bytes");

class IPCMessage {
public:
    IPCHeader header{};
    std::vector<uint8_t> payload;

    // Construct an outgoing message. Fills magic, version, type, size.
    // Caller sets sequence_id and session_token before sending.
    static IPCMessage Create(MessageType type, std::vector<uint8_t> payload = {}) {
        IPCMessage msg;
        msg.header.magic = ghost::security::IPC_MAGIC_BYTES;
        msg.header.version = ghost::security::IPC_PROTOCOL_VERSION;
        msg.header.message_type = static_cast<uint32_t>(type);
        msg.header.payload_size = static_cast<uint32_t>(payload.size());
        msg.payload = std::move(payload);
        return msg;
    }

    // Serialize to flat byte buffer for pipe write.
    // Returns header bytes + payload bytes concatenated.
    std::vector<uint8_t> Serialize() const {
        std::vector<uint8_t> buffer;
        buffer.reserve(sizeof(IPCHeader) + payload.size());
        buffer.resize(sizeof(IPCHeader));
        std::memcpy(buffer.data(), &header, sizeof(IPCHeader));
        buffer.insert(buffer.end(), payload.begin(), payload.end());
        return buffer;
    }

    // Deserialize from a flat byte buffer.
    // Returns nullopt if buffer is too small or header validation fails.
    static std::optional<IPCMessage> Deserialize(const std::vector<uint8_t>& buffer) {
        if (buffer.size() < sizeof(IPCHeader)) return std::nullopt;
        IPCMessage msg;
        std::memcpy(&msg.header, buffer.data(), sizeof(IPCHeader));
        if (msg.header.magic != ghost::security::IPC_MAGIC_BYTES ||
            msg.header.version != ghost::security::IPC_PROTOCOL_VERSION ||
            msg.header.payload_size > ghost::security::IPC_MAX_PAYLOAD_BYTES ||
            buffer.size() != sizeof(IPCHeader) + msg.header.payload_size) {
            return std::nullopt;
        }
        msg.payload.assign(buffer.begin() + sizeof(IPCHeader), buffer.end());
        return msg;
    }

    // Typed payload helpers
    template<typename T>
    bool SetPayload(const T& data) {
        static_assert(std::is_trivially_copyable_v<T>);
        payload.resize(sizeof(T));
        std::memcpy(payload.data(), &data, sizeof(T));
        header.payload_size = static_cast<uint32_t>(payload.size());
        return true;
    }

    template<typename T>
    std::optional<T> GetPayload() const {
        static_assert(std::is_trivially_copyable_v<T>);
        if (payload.size() < sizeof(T)) return std::nullopt;
        T result{};
        std::memcpy(&result, payload.data(), sizeof(T));
        return result;
    }

    template<typename T>
    bool SetPayloadWithString(const T& fixed_part, const std::string& variable) {
        static_assert(std::is_trivially_copyable_v<T>);
        payload.resize(sizeof(T) + variable.size());
        std::memcpy(payload.data(), &fixed_part, sizeof(T));
        std::memcpy(payload.data() + sizeof(T), variable.data(), variable.size());
        header.payload_size = static_cast<uint32_t>(payload.size());
        return true;
    }

    template<typename T>
    std::optional<std::pair<T, std::string>> GetPayloadWithString() const {
        static_assert(std::is_trivially_copyable_v<T>);
        if (payload.size() < sizeof(T)) return std::nullopt;
        T fixed{};
        std::memcpy(&fixed, payload.data(), sizeof(T));
        std::string variable(
            reinterpret_cast<const char*>(payload.data() + sizeof(T)),
            payload.size() - sizeof(T)
        );
        return std::make_pair(fixed, variable);
    }

    bool IsValid() const {
        return header.magic == ghost::security::IPC_MAGIC_BYTES &&
               header.version == ghost::security::IPC_PROTOCOL_VERSION &&
               header.payload_size <= ghost::security::IPC_MAX_PAYLOAD_BYTES &&
               header.payload_size == payload.size();
    }
    
    MessageType type() const {
        return static_cast<MessageType>(header.message_type);
    }
};

#pragma pack(push, 1)

struct MsgTabNavigateRequest {
    uint32_t tab_id;
    uint8_t  security_mode;   
    uint16_t url_length;
};
static_assert(sizeof(MsgTabNavigateRequest) == 7, "MsgTabNavigateRequest: 4 tab_id + 1 mode + 2 url_len");

struct MsgTabNavigateComplete {
    uint32_t tab_id;
    uint32_t http_status;
    uint8_t  tls_version;
    uint8_t  tls_grade;
    uint8_t  ech_active;
    uint8_t  doh_active;
    uint16_t final_url_length;
};
static_assert(sizeof(MsgTabNavigateComplete) == 14, "MsgTabNavigateComplete: 4 tab_id + 4 status + 4 bools + 2 url_len");

struct MsgTabPixelFrame {
    uint32_t tab_id;
    uint32_t frame_seq;        // monotonically increasing, wraps at UINT32_MAX
    uint32_t width;
    uint32_t height;
    uint32_t stride;           // bytes per row
    uint8_t  slot;             // 0 or 1 — which double-buffer slot contains this frame
};
static_assert(sizeof(MsgTabPixelFrame) == 21, "MsgTabPixelFrame: 21 bytes");

struct MsgTabClose {
    uint32_t tab_id;
    uint8_t  wipe_ramdisk;
};
static_assert(sizeof(MsgTabClose) == 5, "MsgTabClose: 4 tab_id + 1 wipe_ramdisk");

struct MsgTabTitleUpdate {
    uint32_t tab_id;
    uint16_t title_length;
};
static_assert(sizeof(MsgTabTitleUpdate) == 6, "MsgTabTitleUpdate: 4 + 2 = 6");

struct MsgTabFaviconUpdate {
    uint32_t tab_id;
    uint32_t favicon_size;
};
static_assert(sizeof(MsgTabFaviconUpdate) == 8, "MsgTabFaviconUpdate: 4 + 4 = 8");

struct MsgTabLoadProgress {
    uint32_t tab_id;
    float    progress;
};
static_assert(sizeof(MsgTabLoadProgress) == 8, "MsgTabLoadProgress: 4 + 4 = 8");

struct MsgShieldModeChange {
    uint32_t tab_id;
    uint8_t  new_mode;
    uint8_t  old_mode;
};
static_assert(sizeof(MsgShieldModeChange) == 6, "MsgShieldModeChange: 4 + 1 + 1 = 6");

struct MsgPermissionDenied {
    uint32_t tab_id;
    uint8_t  permission_type;
    uint16_t origin_length;
};
static_assert(sizeof(MsgPermissionDenied) == 7, "MsgPermissionDenied: 4 + 1 + 2 = 7");

struct MsgTlsInfoUpdate {
    uint32_t tab_id;
    uint8_t  tls_version;
    uint8_t  tls_grade;
    uint8_t  ech_active;
    uint16_t cipher_suite_length;
    uint16_t issuer_length;
};
static_assert(sizeof(MsgTlsInfoUpdate) == 11, "MsgTlsInfoUpdate: 4 + 3x1 + 2x2 = 11");

struct MsgDnsResolveRequest {
    uint64_t query_id;
    uint16_t hostname_length;
    uint8_t  query_type;
};
static_assert(sizeof(MsgDnsResolveRequest) == 11, "MsgDnsResolveRequest: 8 + 2 + 1 = 11");

struct MsgDnsResolveResponse {
    uint64_t query_id;
    uint8_t  address_count;
    uint32_t ttl_seconds;
    uint8_t  resolver_id;
};
static_assert(sizeof(MsgDnsResolveResponse) == 14, "MsgDnsResolveResponse: 8 + 1 + 4 + 1 = 14");

struct MsgTorCircuitStatus {
    uint32_t circuit_id;
    uint8_t  hop_count;
    uint8_t  status;
    uint8_t  bootstrap_pct;
    char     guard_country[3];
    char     exit_country[3];
};
static_assert(sizeof(MsgTorCircuitStatus) == 13, "MsgTorCircuitStatus: 4 + 3x1 + 3 + 3 = 13");

struct MsgTorBootstrapProgress {
    uint8_t  percent;
    uint16_t status_length;
};
static_assert(sizeof(MsgTorBootstrapProgress) == 3, "MsgTorBootstrapProgress: 1 + 2 = 3");

struct MsgAiQueryRequest {
    uint64_t query_id;
    uint8_t  mode;
    uint8_t  pii_scrub;
    uint16_t prompt_length;
    uint8_t  api_key_ref[32];
};
static_assert(sizeof(MsgAiQueryRequest) == 44, "MsgAiQueryRequest: 8 + 1 + 1 + 2 + 32 = 44");

struct MsgAiQueryStreamChunk {
    uint64_t query_id;
    uint16_t chunk_length;
    uint8_t  is_final;
};
static_assert(sizeof(MsgAiQueryStreamChunk) == 11, "MsgAiQueryStreamChunk: 8 + 2 + 1 = 11");

struct MsgDownloadIntercept {
    uint32_t tab_id;
    uint64_t download_id;
    uint8_t  security_mode;
    uint32_t expected_size;
    uint8_t  detected_mime;
    char     sha256[65];
    uint16_t filename_length;
};
static_assert(sizeof(MsgDownloadIntercept) == 85, "MsgDownloadIntercept: 4+8+1+4+1+65+2 = 85");

struct MsgDownloadReleaseApprove {
    uint64_t download_id;
    uint16_t destination_path_length;
};
static_assert(sizeof(MsgDownloadReleaseApprove) == 10, "MsgDownloadReleaseApprove: 8 + 2 = 10");

struct MsgClipboardWrite {
    uint32_t tab_id;
    uint8_t  content_type;
    uint32_t data_length;
};
static_assert(sizeof(MsgClipboardWrite) == 9, "MsgClipboardWrite: 4 + 1 + 4 = 9");

struct MsgClipboardReadResponse {
    uint32_t tab_id;
    uint8_t  content_type;
    uint32_t data_length;
};
static_assert(sizeof(MsgClipboardReadResponse) == 9, "MsgClipboardReadResponse: 4 + 1 + 4 = 9");

struct MsgProcessCrashReport {
    uint32_t pid;
    uint8_t  process_type;
    int32_t  exit_code;
    uint32_t stack_hash;
};
static_assert(sizeof(MsgProcessCrashReport) == 13, "MsgProcessCrashReport: 4 + 1 + 4 + 4 = 13");

struct MsgSecurityEvent {
    uint32_t tab_id;
    uint8_t  severity;
    uint8_t  event_type;
    uint64_t timestamp;
    uint16_t description_length;
};
static_assert(sizeof(MsgSecurityEvent) == 16, "MsgSecurityEvent: 4 + 1 + 1 + 8 + 2 = 16");

struct MsgSandboxViolation {
    uint32_t pid;
    uint32_t tab_id;
    uint8_t  violation_type;
    uint16_t detail_length;
};
static_assert(sizeof(MsgSandboxViolation) == 11, "MsgSandboxViolation: 4 + 4 + 1 + 2 = 11");

struct MsgProcessHello {
    uint8_t  process_type;
    uint32_t tab_id;
    uint32_t pid;
    SessionToken proposed_token;
};
static_assert(sizeof(MsgProcessHello) == 41, "MsgProcessHello: 1 + 4 + 4 + 32 = 41");

struct MsgProcessHelloAck {
    uint8_t  accepted;
    SessionToken authorized_token;
};
static_assert(sizeof(MsgProcessHelloAck) == 33, "MsgProcessHelloAck: 1 + 32 = 33");

struct MsgTabShmInit {
    uint32_t tab_id;
    uint32_t shm_width;        // initial width in pixels
    uint32_t shm_height;       // initial height in pixels
    uint32_t shm_stride;       // bytes per row (width * 4 for BGRA)
    uint32_t shm_total_bytes;  // total size of the mapping (2 slots × stride × height)
    // The actual HANDLE is transferred via DuplicateHandle, not inline here.
    // The renderer sends this message, then the orchestrator calls DuplicateHandle
    // to map the same region. See SHM handshake procedure below.
    uint64_t shm_handle_value; // renderer's HANDLE cast to uint64_t for transmission
                               // orchestrator calls DuplicateHandle on renderer's PID
};
static_assert(sizeof(MsgTabShmInit) == 28, "MsgTabShmInit: 28 bytes");

struct MsgTabShmInitAck {
    uint32_t tab_id;
    uint8_t  success;          // 1 = mapped successfully, 0 = failed
};
static_assert(sizeof(MsgTabShmInitAck) == 5, "MsgTabShmInitAck: 5 bytes");

struct MsgTabInputMouse {
    uint32_t tab_id;
    uint32_t event_type;       // WM_MOUSEMOVE=0x0200, WM_LBUTTONDOWN=0x0201, etc.
    int32_t  x;                // client-area coordinates in content pane
    int32_t  y;
    uint32_t flags;            // MK_LBUTTON etc.
};
static_assert(sizeof(MsgTabInputMouse) == 20, "MsgTabInputMouse: 20 bytes");

struct MsgTabInputKeyboard {
    uint32_t tab_id;
    uint32_t event_type;       // WM_KEYDOWN=0x0100, WM_KEYUP=0x0101, WM_CHAR=0x0102
    uint32_t vk_code;
    uint32_t scan_code;
    uint32_t flags;            // KF_EXTENDED, KF_REPEAT, KF_UP
};
static_assert(sizeof(MsgTabInputKeyboard) == 20, "MsgTabInputKeyboard: 20 bytes");

struct MsgTabInputScroll {
    uint32_t tab_id;
    int32_t  delta_x;          // horizontal scroll delta (WHEEL_DELTA units)
    int32_t  delta_y;          // vertical scroll delta
    int32_t  x;                // cursor position when scroll occurred
    int32_t  y;
};
static_assert(sizeof(MsgTabInputScroll) == 20, "MsgTabInputScroll: 20 bytes");

struct MsgTabResize {
    uint32_t tab_id;
    uint32_t new_width;
    uint32_t new_height;
};
static_assert(sizeof(MsgTabResize) == 12, "MsgTabResize: 12 bytes");

struct MsgTabExecuteScript {
    uint32_t tab_id;
    uint64_t request_id;
    uint32_t script_length;
};
static_assert(sizeof(MsgTabExecuteScript) == 16, "MsgTabExecuteScript: 16 bytes");

struct MsgTabExecuteScriptResponse {
    uint32_t tab_id;
    uint64_t request_id;
    uint32_t success;
    uint32_t result_length;
};
static_assert(sizeof(MsgTabExecuteScriptResponse) == 20, "MsgTabExecuteScriptResponse: 20 bytes");

#pragma pack(pop)

} // namespace ipc
} // namespace ghost
