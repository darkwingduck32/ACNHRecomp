#pragma once

#include "windows_channel.h"

#include <array>
#include <cstdint>
#include <optional>

namespace native_scene::viewer_keyboard {

struct State {
    DWORD owner{};
    bool editing{};
    uint32_t modifiers{};
    std::array<uint8_t, 32> keys{};
};

inline unsigned usb_usage(WPARAM key, LPARAM physical) {
    if (key >= 'A' && key <= 'Z') return unsigned(key - 'A') + 0x04;
    if (key >= '1' && key <= '9') return unsigned(key - '1') + 0x1e;
    if (key >= VK_NUMPAD1 && key <= VK_NUMPAD9) return unsigned(key - VK_NUMPAD1) + 0x59;
    const bool extended = (physical & (1 << 24)) != 0;
    switch (key) {
    case '0': return 0x27;
    case VK_RETURN: return extended ? 0x58 : 0x28;
    case VK_ESCAPE: return 0x29;
    case VK_BACK: return 0x2a;
    case VK_TAB: return 0x2b;
    case VK_SPACE: return 0x2c;
    case VK_OEM_MINUS: return 0x2d;
    case VK_OEM_PLUS: return 0x2e;
    case VK_OEM_4: return 0x2f;
    case VK_OEM_6: return 0x30;
    case VK_OEM_5: return 0x31;
    case VK_OEM_1: return 0x33;
    case VK_OEM_7: return 0x34;
    case VK_OEM_3: return 0x35;
    case VK_OEM_COMMA: return 0x36;
    case VK_OEM_PERIOD: return 0x37;
    case VK_OEM_2: return 0x38;
    case VK_CAPITAL: return 0x39;
    case VK_HOME: return 0x4a;
    case VK_PRIOR: return 0x4b;
    case VK_DELETE: return 0x4c;
    case VK_END: return 0x4d;
    case VK_NEXT: return 0x4e;
    case VK_RIGHT: return 0x4f;
    case VK_LEFT: return 0x50;
    case VK_DOWN: return 0x51;
    case VK_UP: return 0x52;
    case VK_NUMPAD0: return 0x62;
    case VK_DECIMAL: return 0x63;
    case VK_CONTROL: return extended ? 0xe4 : 0xe0;
    case VK_SHIFT: return ((physical >> 16) & 0xff) == 0x36 ? 0xe5 : 0xe1;
    case VK_MENU: return extended ? 0xe6 : 0xe2;
    case VK_LWIN: return 0xe3;
    case VK_RWIN: return 0xe7;
    default: return 0;
    }
}

class Mailbox {
public:
    explicit Mailbox(std::wstring_view name, bool writer) : writer_(writer) {
        const auto path = win32_channel::prefix(name) + L".usbkeys.v1";
        win32_channel::Handle handle(writer
            ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Data), path.c_str())
            : OpenFileMappingW(FILE_MAP_WRITE, FALSE, path.c_str()));
        handle_.swap(handle);
        if (handle_.get())
            data_ = static_cast<Data*>(MapViewOfFile(handle_.get(), FILE_MAP_WRITE, 0, 0, sizeof(Data)));
    }
    ~Mailbox() { if (data_) UnmapViewOfFile(data_); }
    explicit operator bool() const { return data_ != nullptr; }

    void publish(const State& state) const {
        if (!data_ || !writer_) return;
        const auto version = InterlockedCompareExchange64(&data_->sequence, 0, 0) & ~LONG64(1);
        InterlockedExchange64(&data_->sequence, version + 1);
        data_->state = state;
        InterlockedExchange64(&data_->sequence, version + 2);
    }
    std::optional<State> sample() const {
        if (!data_) return {};
        const auto version = InterlockedCompareExchange64(&data_->sequence, 0, 0);
        if (version & 1) return {};
        const auto state = data_->state;
        return InterlockedCompareExchange64(&data_->sequence, 0, 0) == version ? std::optional{state} : std::nullopt;
    }

private:
    struct Data { volatile LONG64 sequence; State state; };
    bool writer_;
    win32_channel::Handle handle_;
    Data* data_{};
};

class Reader {
public:
    explicit Reader(std::wstring_view name) : name_(name) {}

    State sample() {
        if (!box_) {
            const auto now = GetTickCount64();
            if (now < retry_) return {};
            box_.emplace(name_, false);
            if (!*box_) {
                box_.reset();
                retry_ = now + 100;
                return {};
            }
        }
        if (const auto state = box_->sample()) last_ = *state;
        if (last_.owner != pid_) {
            win32_channel::Handle process(last_.owner ? OpenProcess(SYNCHRONIZE, FALSE, last_.owner) : nullptr);
            process_.swap(process);
            pid_ = last_.owner;
        }
        if (process_.get() && WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT) return last_;
        process_.reset();
        pid_ = 0;
        last_ = {};
        box_.reset();
        return {};
    }

private:
    std::wstring name_;
    std::optional<Mailbox> box_;
    win32_channel::Handle process_;
    State last_{};
    DWORD pid_{};
    ULONGLONG retry_{};
};

} // namespace native_scene::viewer_keyboard
