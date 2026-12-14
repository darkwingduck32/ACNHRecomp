#pragma once

#include "windows_channel.h"

#include <array>
#include <cstdint>
#include <optional>

namespace native_scene::album_capture {

struct Request {
    uint64_t frame{};
    std::array<char, 2048> path{};
};

// The title serializes writes. The viewer alone consumes requests.
class Channel {
public:
    Channel(std::wstring_view channel, bool viewer) {
        const auto name = win32_channel::prefix(channel) + L".album-capture-v1";
        win32_channel::Handle mapping(viewer
            ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Queue), name.c_str())
            : OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str()));
        mapping_.swap(mapping);
        if (mapping_.get()) queue_ = static_cast<Queue*>(MapViewOfFile(mapping_.get(), FILE_MAP_WRITE, 0, 0, sizeof(Queue)));
    }

    ~Channel() { if (queue_) UnmapViewOfFile(queue_); }

    bool publish(uint64_t frame, std::string_view path) {
        Request request{.frame = frame};
        if (!queue_ || !frame || path.empty() || path.size() >= request.path.size()) return false;
        const auto head = read(queue_->head);
        if (head - read(queue_->tail) >= capacity) return false;
        std::ranges::copy(path, request.path.begin());
        queue_->requests[head % capacity] = request;
        InterlockedExchange64(&queue_->head, LONG64(head + 1));
        return true;
    }

    std::optional<Request> take() {
        if (!queue_) return {};
        const auto tail = read(queue_->tail);
        if (tail == read(queue_->head)) return {};
        const auto request = queue_->requests[tail % capacity];
        InterlockedExchange64(&queue_->tail, LONG64(tail + 1));
        return request;
    }

private:
    static constexpr uint64_t capacity = 8;
    struct Queue {
        volatile LONG64 head;
        volatile LONG64 tail;
        std::array<Request, capacity> requests;
    };

    static uint64_t read(volatile LONG64& value) { return uint64_t(InterlockedCompareExchange64(&value, 0, 0)); }

    win32_channel::Handle mapping_;
    Queue* queue_{};
};

} // namespace native_scene::album_capture
