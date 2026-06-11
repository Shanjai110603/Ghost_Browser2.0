#pragma once
#include <windows.h>

namespace wil {

template<typename T>
struct unique_hlocal_ptr {
    T* ptr = nullptr;
    unique_hlocal_ptr() = default;
    ~unique_hlocal_ptr() { if (ptr) LocalFree(ptr); }
    void reset(T* p = nullptr) { if (ptr) LocalFree(ptr); ptr = p; }
    T* get() const { return ptr; }
    T* operator->() const { return ptr; }
    operator bool() const { return ptr != nullptr; }
};

using unique_hlocal_security_descriptor = unique_hlocal_ptr<void>; // actually PSECURITY_DESCRIPTOR is void*
using unique_hlocal_acl = unique_hlocal_ptr<ACL>;

struct unique_handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    unique_handle() = default;
    explicit unique_handle(HANDLE handle) : h(handle) {}
    ~unique_handle() { if (h != INVALID_HANDLE_VALUE && h != nullptr) CloseHandle(h); }
    void reset(HANDLE p = INVALID_HANDLE_VALUE) { if (h != INVALID_HANDLE_VALUE && h != nullptr) CloseHandle(h); h = p; }
    HANDLE get() const { return h; }
    HANDLE* operator&() { return &h; }
    operator bool() const { return h != INVALID_HANDLE_VALUE && h != nullptr; }
};

} // namespace wil
