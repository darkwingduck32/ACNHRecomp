#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace native_scene::win32_channel {

class Handle {
public:
    explicit Handle(HANDLE value = nullptr) : value_(value) {}
    ~Handle() { if (value_) CloseHandle(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void swap(Handle& other) noexcept { std::swap(value_, other.value_); }
    void reset() noexcept { Handle empty; swap(empty); }
    HANDLE get() const noexcept { return value_; }

private:
    HANDLE value_;
};

class AtomicMailbox {
public:
    explicit AtomicMailbox(HANDLE mapping) : mapping_(mapping),
        value_(mapping ? static_cast<volatile LONG64*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(LONG64))) : nullptr) {}
    ~AtomicMailbox() { if (value_) UnmapViewOfFile(const_cast<LONG64*>(value_)); }
    explicit operator bool() const { return value_ != nullptr; }
    LONG64 read() const { return InterlockedCompareExchange64(value_, 0, 0); }
    bool replace(LONG64 expected, LONG64 next) { return InterlockedCompareExchange64(value_, next, expected) == expected; }
    void write(LONG64 value) { InterlockedExchange64(value_, value); }

private:
    Handle mapping_;
    volatile LONG64* value_;
};

inline std::wstring prefix(std::wstring_view name) {
    if (name.empty() || name.size() > 64 || !std::ranges::all_of(name, [](wchar_t c) {
            return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                   (c >= L'0' && c <= L'9') || c == L'-' || c == L'_';
        }))
        throw std::invalid_argument("typed scene channel name must use 1 to 64 ASCII letters, digits, hyphens or underscores");
    return L"Local\\ACNH.NativeScene.v1." + std::wstring(name);
}

}  // namespace native_scene::win32_channel
