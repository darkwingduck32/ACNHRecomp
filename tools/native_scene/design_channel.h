#pragma once

#include "windows_channel.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>

namespace native_scene::design_channel {

inline constexpr size_t side = 32;
inline constexpr size_t retained_designs = 512;
using Pixels = std::array<uint8_t, side * side * 4>;

inline uint64_t hash(const Pixels& pixels) {
    uint64_t result = 14695981039346656037ull;
    for (const auto byte : pixels) result = (result ^ byte) * 1099511628211ull;
    return result;
}

inline std::wstring mapping_key(std::wstring_view channel, uint64_t digest) {
    return win32_channel::prefix(channel) + L".design-v1-" + std::to_wstring(digest);
}

inline std::optional<Pixels> read(std::wstring_view channel, uint64_t digest) {
    const auto name = mapping_key(channel, digest);
    const win32_channel::Handle mapping(OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str()));
    if (!mapping.get()) return {};
    const auto* data = static_cast<const Pixels*>(MapViewOfFile(mapping.get(), FILE_MAP_READ, 0, 0, sizeof(Pixels)));
    if (!data) return {};
    const Pixels pixels = *data;
    UnmapViewOfFile(data);
    if (hash(pixels) != digest) return {};
    return pixels;
}

class Publisher {
public:
    explicit Publisher(std::wstring_view channel) : channel_(channel) {}

    // Called by the scene publisher under its registry lock, before enrolling the asset.
    uint64_t publish(const Pixels& pixels) {
        const auto digest = hash(pixels);
        if (!digest) return 0;
        if (mappings_.contains(digest)) {
            const auto existing = read(channel_, digest);
            return existing && *existing == pixels ? digest : 0;
        }
        if (mappings_.size() >= retained_designs) return 0;
        const auto name = mapping_key(channel_, digest);
        win32_channel::Handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                                       0, sizeof(Pixels), name.c_str()));
        if (!mapping.get() || GetLastError() == ERROR_ALREADY_EXISTS) return 0;
        auto* data = static_cast<Pixels*>(MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof(Pixels)));
        if (!data) return 0;
        *data = pixels;
        UnmapViewOfFile(data);
        mappings_[digest].swap(mapping);
        return digest;
    }

private:
    std::wstring channel_;
    std::map<uint64_t, win32_channel::Handle> mappings_;
};

}  // namespace native_scene::design_channel
