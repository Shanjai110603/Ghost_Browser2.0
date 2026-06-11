#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <memory>

namespace ghost {

class PixelPipe {
public:
    // Create a new shared memory region for the given dimensions.
    // Allocates 2 × stride × height bytes (double buffer).
    static std::unique_ptr<PixelPipe> Create(uint32_t tab_id, uint32_t width, uint32_t height);

    // Write BGRA pixel data into the next available slot.
    // Returns the slot index that was written (0 or 1).
    // Thread safe: only one writer (renderer thread) at a time.
    uint8_t WriteFrame(const uint8_t* bgra_pixels, uint32_t width,
                       uint32_t height, uint32_t stride);

    // Resize: create a new SHM region with new dimensions.
    // Caller must send TAB_SHM_INIT again after this returns.
    bool Resize(uint32_t new_width, uint32_t new_height);

    // Accessors for the SHM handshake message
    HANDLE GetShmHandle() const;
    uint32_t GetWidth() const;
    uint32_t GetHeight() const;
    uint32_t GetStride() const;
    uint32_t GetTotalBytes() const;

    ~PixelPipe();
    PixelPipe(const PixelPipe&) = delete;
    PixelPipe& operator=(const PixelPipe&) = delete;

private:
    PixelPipe() = default;

    HANDLE shm_handle_ = INVALID_HANDLE_VALUE;
    uint8_t* mapped_ptr_ = nullptr;    // base of mapping
    uint32_t tab_id_ = 0;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t stride_ = 0;
    uint32_t total_bytes_ = 0;
    uint8_t current_write_slot_ = 0;   // toggles between 0 and 1
};

// Read side — used in the orchestrator process
class PixelPipeReader {
public:
    // Map the renderer's SHM into this process via DuplicateHandle.
    static std::unique_ptr<PixelPipeReader> Open(
        HANDLE renderer_shm_handle,  // duplicated handle valid in this process
        uint32_t width,
        uint32_t height,
        uint32_t stride,
        uint32_t total_bytes
    );

    // Get a pointer to slot data (read-only).
    // slot must be 0 or 1.
    const uint8_t* GetSlotPtr(uint8_t slot) const;
    uint32_t GetStride() const;
    uint32_t GetWidth() const;
    uint32_t GetHeight() const;

    ~PixelPipeReader();
    PixelPipeReader(const PixelPipeReader&) = delete;
    PixelPipeReader& operator=(const PixelPipeReader&) = delete;

private:
    PixelPipeReader() = default;
    HANDLE mapped_handle_ = INVALID_HANDLE_VALUE;
    const uint8_t* mapped_ptr_ = nullptr;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t stride_ = 0;
    uint32_t total_bytes_ = 0;
};

} // namespace ghost