#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <unordered_map>
#include <mutex>
#include <string>

namespace ghost::memory {

class RAMDiskManager {
public:
    RAMDiskManager()  = default;
    ~RAMDiskManager() = default;

    // Allocate a per-tab directory backed by VirtualLock-pinned memory.
    // The directory is created under %TEMP%\GhostRAM-{tab_id_hex}\.
    // Backing pages are locked in RAM — they will not be written to the pagefile.
    // Returns the directory path on success, or empty path on failure (fallback mode).
    std::filesystem::path AllocateTab(uint32_t tab_id);

    // Three-pass wipe of the backing region, then unmap and close handles.
    // Also removes the temporary directory.
    void FreeTab(uint32_t tab_id);

    // Static helper: securely wipe all files in a directory tree, then remove it.
    // Uses SecureZeroMemory on each file's mapped view before deletion.
    static void WipeDirectory(const std::filesystem::path& dir);

    // How much RAM is currently pinned (bytes).
    size_t TotalLockedBytes() const;

    RAMDiskManager(const RAMDiskManager&)            = delete;
    RAMDiskManager& operator=(const RAMDiskManager&) = delete;

private:
    struct TabAllocation {
        HANDLE                mapping_handle = INVALID_HANDLE_VALUE;
        void*                 mapped_view    = nullptr;
        size_t                size           = 0;
        std::filesystem::path dir_path;
    };

    static void ThreePassWipe(void* ptr, size_t size);

    mutable std::mutex              mutex_;
    std::unordered_map<uint32_t, TabAllocation> allocs_;

    // 256 MB per tab backing region (holds WebView2 UDF data in RAM)
    static constexpr size_t kTabAllocationSize = 256ULL * 1024 * 1024;
};

} // namespace ghost::memory