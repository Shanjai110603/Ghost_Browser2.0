#pragma once
// Minimal COM helpers, so the code builds with MSVC and MinGW alike.
#include <windows.h>
#include <objbase.h>

#include <atomic>
#include <string>
#include <type_traits>
#include <utility>

namespace ghost::app {

template <class T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(std::nullptr_t) {}
    ComPtr(T* p) : p_(p) { if (p_) p_->AddRef(); }
    ComPtr(const ComPtr& o) : ComPtr(o.p_) {}
    ComPtr(ComPtr&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
    ComPtr& operator=(ComPtr o) noexcept { std::swap(p_, o.p_); return *this; }
    ~ComPtr() { if (p_) p_->Release(); }

    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    void reset() { *this = nullptr; }
    // For out parameters. Releases the current object first.
    T** put() { reset(); return &p_; }

private:
    T* p_ = nullptr;
};

template <class To, class From>
ComPtr<To> QueryAs(From* from, REFIID iid) {
    ComPtr<To> out;
    if (from) from->QueryInterface(iid, reinterpret_cast<void**>(out.put()));
    return out;
}
#define GHOST_QUERY(Interface, ptr) ::ghost::app::QueryAs<Interface>((ptr), IID_##Interface)

// A string allocated by COM.
class CoString {
public:
    CoString() = default;
    CoString(const CoString&) = delete;
    CoString& operator=(const CoString&) = delete;
    ~CoString() { CoTaskMemFree(p_); }
    LPWSTR* put() { CoTaskMemFree(p_); p_ = nullptr; return &p_; }
    std::wstring str() const { return p_ ? p_ : L""; }

private:
    LPWSTR p_ = nullptr;
};

namespace detail {
template <class I, class F, class Method>
class CallbackImpl;

template <class I, class F, class... Args>
class CallbackImpl<I, F, HRESULT (STDMETHODCALLTYPE I::*)(Args...)> final : public I {
public:
    CallbackImpl(REFIID iid, F fn) : iid_(iid), fn_(std::move(fn)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        if (IsEqualIID(iid, iid_) || IsEqualIID(iid, IID_IUnknown)) {
            *out = static_cast<I*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs_;
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override {
        fn_(args...);
        return S_OK;
    }

private:
    ~CallbackImpl() = default;
    std::atomic<ULONG> refs_{1};
    const IID iid_;
    F fn_;
};
}  // namespace detail

template <class I, class F>
ComPtr<I> MakeCallback(REFIID iid, F fn) {
    ComPtr<I> out;
    *out.put() = new detail::CallbackImpl<I, F, decltype(&I::Invoke)>(iid, std::move(fn));
    return out;
}
// Wraps a lambda as a WebView2 event or completion handler.
#define GHOST_CALLBACK(Interface, ...) ::ghost::app::MakeCallback<Interface>(IID_##Interface, __VA_ARGS__).get()

}  // namespace ghost::app
