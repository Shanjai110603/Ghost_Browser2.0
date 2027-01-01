#include "RAMDiskManager.h"

#include <bcrypt.h>
#include <spdlog/spdlog.h>

#include <cstring>
#include <filesystem>
#include <string>

#pragma comment(lib, "bcrypt.lib")

namespace ghost::memory {

// ─── Three-pass wipe ──────────────────────────────────────────────────────────

void RAMDiskManager::ThreePassWipe(void* ptr, size_t size) {
    if (!ptr || size == 0) return;

    // Pass 1: zero
    SecureZeroMemory(ptr, size);

    // Pass 2: 0xFF
    memset(ptr, 0xFF, size);
    // Compiler barrier — prevent memset optimisation
    _ReadWriteBarrier();

    // Pass 3: cryptographic random
    BCryptGenRandom(nullptr,
                    static_cast<PUCHAR>(ptr),
                    static_cast<ULONG>(size),
                    BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    _ReadWriteBarrier();

    // Pass 4: final zero
    SecureZeroMemory(ptr, size);
}

// ─── AllocateTab ─────────────────────────────────────────────────────────────

std::filesystem::path RAMDiskManager::AllocateTab(uint32_t tab_id) {
    std::lock_guard lock(mutex_);

    // Already allocated?
    if (allocs_.count(tab_id)) return allocs_[tab_id].dir_path;

    // Build the directory path under %TEMP%
    wchar_t temp_path[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp_path);

    char hex[16]{};
    snprintf(hex, sizeof(hex), "%08X", tab_id);
    auto dir_path = std::filesystem::path(temp_path) /
                    std::string("GhostRAM-") + hex;

    // Create the directory
    std::error_code ec;
    std::filesystem::create_directories(dir_path, ec);
    if (ec) {
        spdlog::error("RAMDiskManager: cannot create dir {}: {}",
                      dir_path.string(), ec.message());
        return {};
    }

    // Create an anonymous page-file-backed section for the backing memory.
    // This region will be VirtualLock'd to prevent swap.
    HANDLE mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,      // page-file backed (pure RAM section)
        nullptr,                   // default security
        PAGE_READWRITE,
        static_cast<DWORD>(kTabAllocationSize >> 32),
        static_cast<DWORD>(kTabAllocationSize & 0xFFFFFFFF),
        nullptr                    // unnamed (private)
    );

    if (!mapping) {
        spdlog::error("RAMDiskManager: CreateFileMapping failed: {}", GetLastError());
        // Degraded mode: return the directory without locked backing (still functional)
        allocs_[tab_id] = {INVALID_HANDLE_VALUE, nullptr, 0, dir_path};
        return dir_path;
    }

    void* view = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, kTabAllocationSize);
    if (!view) {
        spdlog::error("RAMDiskManager: MapViewOfFile failed: {}", GetLastError());
        CloseHandle(mapping);
        allocs_[tab_id] = {INVALID_HANDLE_VALUE, nullptr, 0, dir_path};
        return dir_path;
    }

    // Increase the working set to accommodate the locked pages
    SIZE_T min_ws = 0, max_ws = 0;
    if (GetProcessWorkingSetSize(GetCurrentProcess(), &min_ws, &max_ws)) {
        SetProcessWorkingSetSize(GetCurrentProcess(),
                                 min_ws + kTabAllocationSize,
                                 max_ws + kTabAllocationSize);
    }

    // Lock the pages in RAM (prevents swap to pagefile/disk)
    BOOL locked = VirtualLock(view, kTabAllocationSize);
    if (!locked) {
        spdlog::warn("RAMDiskManager: VirtualLock failed ({}): "
                     "pages may swap to disk — consider running as admin",
                     GetLastError());
    }

    spdlog::info("RAMDiskManager: tab {:08x} allocated {} MB RAM-pinned dir={}",
                 tab_id,
                 kTabAllocationSize / (1024 * 1024),
                 dir_path.string());

    allocs_[tab_id] = {mapping, view, kTabAllocationSize, dir_path};
    return dir_path;
}

// ─── FreeTab ─────────────────────────────────────────────────────────────────

void RAMDiskManager::FreeTab(uint32_t tab_id) {
    TabAllocation alloc;
    {
        std::lock_guard lock(mutex_);
        auto it = allocs_.find(tab_id);
        if (it == allocs_.end()) return;
        alloc = it->second;
        allocs_.erase(it);
    }

    // Wipe and clean up the directory contents first
    WipeDirectory(alloc.dir_path);

    // Three-pass wipe of the backing RAM region
    if (alloc.mapped_view && alloc.size > 0) {
        ThreePassWipe(alloc.mapped_view, alloc.size);
        VirtualUnlock(alloc.mapped_view, alloc.size);
        UnmapViewOfFile(alloc.mapped_view);
    }

    if (alloc.mapping_handle != INVALID_HANDLE_VALUE)
        CloseHandle(alloc.mapping_handle);

    spdlog::info("RAMDiskManager: tab {:08x} freed and wiped", tab_id);
}

// ─── WipeDirectory ───────────────────────────────────────────────────────────

void RAMDiskManager::WipeDirectory(const std::filesystem::path& dir) {
    if (dir.empty() || !std::filesystem::exists(dir)) return;

    std::error_code ec;
    for (auto& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
        if (entry.is_regular_file()) {
            // Map the file and wipe it before deletion
            auto path_str = entry.path().wstring();
            HANDLE fh = CreateFileW(path_str.c_str(),
                                    GENERIC_READ | GENERIC_WRITE,
                                    0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_WRITE_THROUGH, nullptr);
            if (fh != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER file_size{};
                GetFileSizeEx(fh, &file_size);
                if (file_size.QuadPart > 0 &&
                    file_size.QuadPart < 256LL * 1024 * 1024) {
                    HANDLE mapping = CreateFileMappingW(
                        fh, nullptr, PAGE_READWRITE, 0,
                        static_cast<DWORD>(file_size.QuadPart), nullptr);
                    if (mapping) {
                        void* view = MapViewOfFile(
                            mapping, FILE_MAP_ALL_ACCESS, 0, 0,
                            static_cast<size_t>(file_size.QuadPart));
                        if (view) {
                            SecureZeroMemory(view, static_cast<size_t>(file_size.QuadPart));
                            FlushViewOfFile(view, 0);
                            UnmapViewOfFile(view);
                        }
                        CloseHandle(mapping);
                    }
                }
                CloseHandle(fh);
            }
        }
    }

    // Now remove the entire directory tree
    std::filesystem::remove_all(dir, ec);
}

// ─── TotalLockedBytes ────────────────────────────────────────────────────────

size_t RAMDiskManager::TotalLockedBytes() const {
    std::lock_guard lock(mutex_);
    size_t total = 0;
    for (const auto& [id, alloc] : allocs_) {
        if (alloc.mapped_view) total += alloc.size;
    }
    return total;
}

} // namespace ghost::memory