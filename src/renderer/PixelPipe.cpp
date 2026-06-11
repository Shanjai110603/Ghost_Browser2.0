#include "PixelPipe.h"
#include <windows.h>
#include <aclapi.h>
#include <vector>
#include <atomic>
#include <cstring>
#include <cstdio>
#include "src/ipc/SecurityUtils.h"

namespace ghost {

// BuildShmSecurityAttributes was removed in favor of ghost::security::BuildTwoAceDACL

std::unique_ptr<PixelPipe> PixelPipe::Create(uint32_t tab_id, uint32_t width, uint32_t height) {
    auto pipe = std::unique_ptr<PixelPipe>(new PixelPipe());
    pipe->tab_id_ = tab_id;
    if (!pipe->Resize(width, height)) {
        return nullptr;
    }
    return pipe;
}

PixelPipe::~PixelPipe() {
    if (mapped_ptr_) {
        UnmapViewOfFile(mapped_ptr_);
    }
    if (shm_handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(shm_handle_);
    }
}

bool PixelPipe::Resize(uint32_t new_width, uint32_t new_height) {
    if (mapped_ptr_) {
        UnmapViewOfFile(mapped_ptr_);
        mapped_ptr_ = nullptr;
    }
    if (shm_handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(shm_handle_);
        shm_handle_ = INVALID_HANDLE_VALUE;
    }

    width_ = new_width;
    height_ = new_height;
    stride_ = width_ * 4;
    total_bytes_ = 2 * stride_ * height_;

    wchar_t mapping_name[128];
    swprintf_s(mapping_name, L"Local\\GhostBrowser-SHM-%u", tab_id_);

    auto managed_sa = ghost::security::BuildTwoAceDACL(GENERIC_ALL, GENERIC_READ | GENERIC_WRITE);
    SECURITY_ATTRIBUTES* pSa = managed_sa ? &managed_sa->sa : nullptr;
    if (pSa) {
        pSa->bInheritHandle = FALSE;
    }

    shm_handle_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        pSa,
        PAGE_READWRITE,
        0,
        total_bytes_,
        mapping_name
    );

    if (shm_handle_ == NULL || shm_handle_ == INVALID_HANDLE_VALUE) {
        shm_handle_ = INVALID_HANDLE_VALUE;
        return false;
    }

    mapped_ptr_ = static_cast<uint8_t*>(MapViewOfFile(shm_handle_, FILE_MAP_WRITE, 0, 0, total_bytes_));
    if (!mapped_ptr_) {
        CloseHandle(shm_handle_);
        shm_handle_ = INVALID_HANDLE_VALUE;
        return false;
    }

    std::memset(mapped_ptr_, 0, total_bytes_);
    current_write_slot_ = 0;
    return true;
}

uint8_t PixelPipe::WriteFrame(const uint8_t* bgra_pixels, uint32_t width,
                              uint32_t height, uint32_t stride) {
    if (!mapped_ptr_) return 0;

    // Write to the inactive slot
    uint8_t inactive_slot = current_write_slot_ ^ 1;
    uint8_t* dest_ptr = mapped_ptr_ + (inactive_slot * stride_ * height_);

    uint32_t min_height = (height < height_) ? height : height_;
    uint32_t copy_stride = (stride < stride_) ? stride : stride_;

    if (stride == stride_ && height == height_) {
        std::memcpy(dest_ptr, bgra_pixels, stride_ * height_);
    } else {
        std::memset(dest_ptr, 0, stride_ * height_);
        for (uint32_t y = 0; y < min_height; ++y) {
            std::memcpy(dest_ptr + (y * stride_), bgra_pixels + (y * stride), copy_stride);
        }
    }

    // Memory fence to ensure data is written before slot toggle is visible to other threads/processes
    std::atomic_thread_fence(std::memory_order_release);

    current_write_slot_ = inactive_slot;
    return current_write_slot_;
}

HANDLE PixelPipe::GetShmHandle() const { return shm_handle_; }
uint32_t PixelPipe::GetWidth() const { return width_; }
uint32_t PixelPipe::GetHeight() const { return height_; }
uint32_t PixelPipe::GetStride() const { return stride_; }
uint32_t PixelPipe::GetTotalBytes() const { return total_bytes_; }

// Reader Side
std::unique_ptr<PixelPipeReader> PixelPipeReader::Open(
    HANDLE renderer_shm_handle,
    uint32_t width,
    uint32_t height,
    uint32_t stride,
    uint32_t total_bytes
) {
    auto reader = std::unique_ptr<PixelPipeReader>(new PixelPipeReader());
    reader->mapped_handle_ = renderer_shm_handle;
    reader->width_ = width;
    reader->height_ = height;
    reader->stride_ = stride;
    reader->total_bytes_ = total_bytes;

    reader->mapped_ptr_ = static_cast<const uint8_t*>(
        MapViewOfFile(renderer_shm_handle, FILE_MAP_READ, 0, 0, total_bytes));
    if (!reader->mapped_ptr_) {
        CloseHandle(renderer_shm_handle);
        return nullptr;
    }

    return reader;
}

const uint8_t* PixelPipeReader::GetSlotPtr(uint8_t slot) const {
    if (!mapped_ptr_ || slot > 1) return nullptr;
    return mapped_ptr_ + (slot * stride_ * height_);
}

uint32_t PixelPipeReader::GetStride() const { return stride_; }
uint32_t PixelPipeReader::GetWidth() const { return width_; }
uint32_t PixelPipeReader::GetHeight() const { return height_; }

PixelPipeReader::~PixelPipeReader() {
    if (mapped_ptr_) {
        UnmapViewOfFile(mapped_ptr_);
    }
    if (mapped_handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(mapped_handle_);
    }
}

} // namespace ghost