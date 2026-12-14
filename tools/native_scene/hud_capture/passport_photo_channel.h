#pragma once

#include "../windows_channel.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace native_scene::passport_photo {

inline constexpr uint32_t extent = 500;
inline constexpr uint32_t tag = 0x73000000;
inline constexpr uint32_t revision_mask = 0x00ffffff;
inline constexpr size_t row_bytes = extent * 4;
inline constexpr size_t image_bytes = row_bytes * extent;

inline bool is_photo(uint32_t texture) { return (texture & ~revision_mask) == tag; }

class Channel {
public:
    explicit Channel(std::wstring_view name, bool publisher) {
        if (name.empty()) return;
        const auto object = win32_channel::prefix(name) + L".passport-photo";
        win32_channel::Handle mapping(publisher
            ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Data), object.c_str())
            : OpenFileMappingW(FILE_MAP_WRITE, false, object.c_str()));
        mapping_.swap(mapping);
        if (mapping_.get())
            data_ = static_cast<Data*>(MapViewOfFile(mapping_.get(), FILE_MAP_WRITE, 0, 0, sizeof(Data)));
    }

    ~Channel() { if (data_) UnmapViewOfFile(data_); }
    explicit operator bool() const { return data_ != nullptr; }

    uint32_t publish(const uint8_t* rgba, size_t stride) {
        if (!data_ || stride < row_bytes) return 0;
        const auto writing = InterlockedIncrement64(&data_->sequence);
        for (size_t row = 0; row < extent; ++row)
            std::memcpy(data_->rgba.data() + row * row_bytes, rgba + row * stride, row_bytes);
        InterlockedIncrement64(&data_->sequence);
        return uint32_t((writing + 1) / 2) & revision_mask;
    }

    bool read(uint32_t revision, std::vector<uint8_t>& rgba) const {
        const auto expected = LONG64(revision) * 2;
        if (!data_ || !revision || InterlockedCompareExchange64(&data_->sequence, 0, 0) != expected) return false;
        rgba.assign(data_->rgba.begin(), data_->rgba.end());
        return InterlockedCompareExchange64(&data_->sequence, 0, 0) == expected;
    }

private:
    struct Data {
        volatile LONG64 sequence;
        std::array<uint8_t, image_bytes> rgba;
    };

    win32_channel::Handle mapping_;
    Data* data_{};
};

} // namespace native_scene::passport_photo
