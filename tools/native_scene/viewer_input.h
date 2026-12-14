#pragma once

#include "windows_channel.h"
#include "viewer_keyboard.h"

#include <cstdint>
#include <optional>

namespace native_scene::viewer_input {

// Bits 0–15 match nn::hid NpadButton. The remaining bits represent keyboard stick directions.
constexpr uint32_t buttons = 0xffff;
enum Direction : uint32_t {
    left_x = 16, left_y = 18, right_x = 20, right_y = 22,
};

inline int axis(uint32_t state, Direction direction) {
    return int((state >> (direction + 1)) & 1) - int((state >> direction) & 1);
}

constexpr uint32_t key_bit(WPARAM key) {
    switch (key) {
    case VK_SPACE: return 1u << 0;
    case VK_SHIFT: return 1u << 1;
    case 'X': return 1u << 2;
    case 'F': return 1u << 3;
    case 'Q': return 1u << 6;
    case 'E': return 1u << 7;
    case 'Z': return 1u << 8;
    case 'C': return 1u << 9;
    case VK_RETURN: return 1u << 10;
    case VK_BACK: return 1u << 11;
    case VK_LEFT: return 1u << 12;
    case VK_UP: return 1u << 13;
    case VK_RIGHT: return 1u << 14;
    case VK_DOWN: return 1u << 15;
    case 'A': return 1u << left_x;
    case 'D': return 1u << (left_x + 1);
    case 'S': return 1u << left_y;
    case 'W': return 1u << (left_y + 1);
    case 'J': return 1u << right_x;
    case 'L': return 1u << (right_x + 1);
    case 'K': return 1u << right_y;
    case 'I': return 1u << (right_y + 1);
    default: return 0;
    }
}

// One aligned, atomically updated word holds the viewer PID and complete held-key state.
inline DWORD owner(LONG64 value) { return DWORD(uint64_t(value) >> 32); }

class Writer {
public:
    explicit Writer(std::wstring_view name) : box_(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr,
        PAGE_READWRITE, 0, sizeof(LONG64), (win32_channel::prefix(name) + L".input").c_str())),
        keyboard_(name, true) {
        if (!box_ || !keyboard_) throw std::runtime_error("cannot create native viewer input channel");
        const LONG64 previous = box_.read();
        if (const DWORD pid = owner(previous)) {
            const win32_channel::Handle process(OpenProcess(SYNCHRONIZE, FALSE, pid));
            if (process.get() ? WaitForSingleObject(process.get(), 0) != WAIT_OBJECT_0 : GetLastError() != ERROR_INVALID_PARAMETER)
                throw std::runtime_error("native viewer input channel is already in use");
        }
        if (!box_.replace(previous, identity_)) throw std::runtime_error("native viewer input channel is already in use");
        keyboard_.publish(hid_);
    }
    ~Writer() {
        keyboard_.publish({});
        box_.write(0);
    }

    bool key(WPARAM key, bool down, LPARAM physical = 0) {
        if (hid_.editing) {
            const auto usage = viewer_keyboard::usb_usage(key, physical);
            if (!usage) return false;
            auto& row = hid_.keys[usage / 8];
            const unsigned mask = 1u << (usage % 8);
            const auto next = uint8_t(down ? row | mask : row & ~mask);
            if (next == row) return true;
            row = next;
            const auto modifiers = hid_.keys[0xe0 / 8];
            hid_.modifiers = ((modifiers & 0x11) ? 1u : 0u) | ((modifiers & 0x22) ? 2u : 0u) |
                ((modifiers & 0x04) ? 4u : 0u) | ((modifiers & 0x40) ? 8u : 0u) |
                ((modifiers & 0x88) ? 16u : 0u);
            keyboard_.publish(hid_);
            return true;
        }
        const uint32_t bit = key_bit(key);
        if (!bit) return false;
        const auto next = down ? state_ | bit : state_ & ~bit;
        if (next != state_) {
            state_ = next;
            box_.write(identity_ | state_);
        }
        return true;
    }

    void clear() {
        state_ = 0;
        box_.write(identity_);
        hid_.keys.fill(0);
        hid_.modifiers = 0;
        keyboard_.publish(hid_);
    }

    bool editing() const { return hid_.editing; }

    void editing(bool active) {
        if (hid_.editing == active) return;
        hid_.editing = active;
        clear();
    }

private:
    win32_channel::AtomicMailbox box_;
    viewer_keyboard::Mailbox keyboard_;
    viewer_keyboard::State hid_{.owner = GetCurrentProcessId()};
    const LONG64 identity_ = LONG64(uint64_t(GetCurrentProcessId()) << 32);
    uint32_t state_{};
};

class Reader {
public:
    explicit Reader(std::wstring_view name) : name_(win32_channel::prefix(name) + L".input") {}

    uint32_t sample() {
        if (!box_) {
            const auto now = GetTickCount64();
            if (now < retry_) return 0;
            box_.emplace(OpenFileMappingW(FILE_MAP_WRITE, FALSE, name_.c_str()));
            if (!*box_) {
                box_.reset();
                retry_ = now + 100;
                return 0;
            }
        }
        const LONG64 value = box_->read();
        const DWORD pid = owner(value);
        if (pid != pid_) {
            win32_channel::Handle process(pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr);
            process_.swap(process);
            pid_ = pid;
        }
        if (process_.get() && WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT) return uint32_t(value);
        process_.reset();
        pid_ = 0;
        box_.reset();
        return 0;
    }

private:
    std::wstring name_;
    std::optional<win32_channel::AtomicMailbox> box_;
    win32_channel::Handle process_;
    DWORD pid_{};
    ULONGLONG retry_{};
};

}  // namespace native_scene::viewer_input
