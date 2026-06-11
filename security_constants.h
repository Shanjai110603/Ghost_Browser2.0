// ============================================
// Ghost Browser — Compile-Time Security Constants
// Review on every release. Changes require security audit.
// ============================================
#pragma once

#include <cstdint>
#include <cstddef>

namespace ghost {
namespace security {

// ─── IPC Authentication ─────────────────────────────────────────
constexpr uint32_t IPC_MAGIC_BYTES           = 0x47483542; // "GH5B"
constexpr uint32_t IPC_PROTOCOL_VERSION      = 1;
constexpr size_t   IPC_MAX_PAYLOAD_BYTES     = 10 * 1024 * 1024; // 10MB hard limit
constexpr int      IPC_MAX_REJECT_BEFORE_KILL = 5; // Kill after N consecutive rejects
constexpr uint32_t IPC_HANDSHAKE_TIMEOUT_MS  = 5000;

// ─── Cryptography ───────────────────────────────────────────────
constexpr const char* KDF_ALGORITHM          = "Argon2id";
constexpr int         KDF_MEMORY_COST_KB     = 65536;   // 64MB
constexpr int         KDF_TIME_COST          = 3;
constexpr int         KDF_PARALLELISM        = 4;
constexpr int         SESSION_TOKEN_BYTES    = 32;

// ─── Fingerprint Noise ──────────────────────────────────────────
constexpr int         CANVAS_NOISE_PERIOD    = 200;     // 1 in N pixels
constexpr int         CANVAS_NOISE_AMPLITUDE = 1;       // ±1 per channel
constexpr uint64_t    PERF_NOW_RESOLUTION_MS = 100;     // Round to 100ms in ISOLATED/TOR

// ─── Tor ────────────────────────────────────────────────────────
constexpr uint16_t    TOR_SOCKS5_PORT        = 9050;
constexpr uint16_t    TOR_CONTROL_PORT       = 9051;
constexpr int         TOR_MAX_VERSION_LAG    = 2;       // Warn if N major versions behind
constexpr int         TOR_NEWNYM_WAIT_MS     = 250;     // Rate limit on SIGNAL NEWNYM

// ─── Memory Security ────────────────────────────────────────────
constexpr size_t      RAMDISK_DEFAULT_SIZE   = 512 * 1024 * 1024; // 512MB per isolated tab
constexpr int         SECURE_WIPE_PASSES     = 3;       // DoD 5220.22-M three-pass

// ─── Downloads ──────────────────────────────────────────────────
constexpr size_t      MAGIC_BYTE_SCAN_LENGTH = 512;     // Bytes for MIME type detection

// ─── AI ─────────────────────────────────────────────────────────
constexpr int         LLAMA_IDLE_TIMEOUT_SEC = 300;     // 5 minutes
constexpr int         LLAMA_MAX_TOKENS       = 512;
constexpr uint16_t    LLAMA_SERVER_PORT      = 8765;
constexpr size_t      PII_WARN_THRESHOLD     = 5;       // Items before warning

// ─── Tab Management ─────────────────────────────────────────────
constexpr int         MAX_TABS_PER_PROFILE   = 50;
constexpr int         TAB_CLOSE_TIMEOUT_MS   = 2000;    // Wait before force kill
constexpr int         PROCESS_SHUTDOWN_TIMEOUT_MS = 3000;

// ─── Windows Version Check ──────────────────────────────────────
constexpr uint32_t    MIN_WINDOWS_BUILD      = 19044;   // Windows 10 21H2

// ─── Shield Mode Colors (used in UI rendering) ──────────────────
// Stored as 0xAARRGGBB for Direct2D
constexpr uint32_t    COLOR_SHIELD_NORMAL    = 0xFF6B7280; // Gray
constexpr uint32_t    COLOR_SHIELD_STEALTH   = 0xFF10B981; // Emerald green
constexpr uint32_t    COLOR_SHIELD_ISOLATED  = 0xFF8B5CF6; // Violet purple
constexpr uint32_t    COLOR_SHIELD_TOR       = 0xFFF59E0B; // Amber yellow

} // namespace security
} // namespace ghost
