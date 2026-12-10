#pragma once

#include "furniture_source.h"

#include <vector>

namespace native_furniture_source {

using native_capture::U;
using native_capture::read_metadata;

template<class T>
bool read(T& value, U address) {
    return address && read_metadata(&value, address, sizeof(value));
}

struct RemakeBinding {
    uint64_t digest{};
    uint32_t slot{};
    std::array<U, 2> objects{};
};

inline std::map<U, RemakeBinding> bindings;

inline void observe_texture(U material, U texture, uint32_t slot) {
    if (!enabled() || slot >= 32) return;
    U label = 0;
    uint32_t tag = 0;
    uint16_t length = 0;
    std::array<char, 16> name{};
    if (!read(tag, texture) || tag != 0x49545242 || !read(label, texture + 0x60) ||
        !read(length, label) || (length != 11 && length != 13) || !read_metadata(name.data(), label + 2, length)) return;
    const std::string_view texture_name(name.data(), length);
    if (texture_name != "mReBody_Alb" && texture_name != "mReFabric_Alb") return;
    U table = 0, image = 0;
    uint32_t bytes = 0;
    RemakeBinding binding{.slot = slot};
    if (!read(binding.objects, texture + 0x88) || !binding.objects[0] || !binding.objects[1] ||
        !read(bytes, texture + 0x50) || !bytes || bytes > (8u << 20) ||
        !read(table, texture + 0x70) || !read(image, table)) return;
    std::vector<uint8_t> data(bytes);
    if (!read_metadata(data.data(), image, data.size())) return;
    binding.digest = 14695981039346656037ull;
    for (auto byte : data) binding.digest = (binding.digest ^ byte) * 1099511628211ull;
    std::lock_guard guard(lock);
    if (bindings.size() >= 4096) bindings.clear();
    bindings.insert_or_assign(material, binding);
}

inline std::array<uint64_t, 2> active_remakes(U wrapper, U resource) {
    std::array<uint64_t, 2> result{};
    U materials = 0;
    uint16_t count = 0;
    if (!read(materials, wrapper + 0x120) || !materials || !read(count, resource + 0x6c) || count > 96)
        return result;
    std::lock_guard guard(lock);
    for (uint16_t i = 0; i < count; ++i) {
        const U material = materials + i * 0x80;
        const auto found = bindings.find(material);
        if (found == bindings.end()) continue;
        const auto& binding = found->second;
        U header = 0, label = 0, textures = 0, views = 0;
        uint32_t tag = 0;
        uint16_t length = 0;
        std::array<char, 16> name{};
        std::array<U, 2> active{};
        if (!read(header, material) || !read(tag, header) || tag != 0x54414d46 || !read(label, header + 8) ||
            !read(length, label) || length >= name.size() ||
            !read_metadata(name.data(), label + 2, length) ||
            !read(textures, material + 0x50) || !textures || !read(views, material + 0x58) || !views ||
            !read(active[0], textures + binding.slot * sizeof(U)) ||
            !read(active[1], views + binding.slot * sizeof(U)) || active != binding.objects) continue;
        const std::string_view material_name(name.data(), length);
        if (material_name == "mReBody") result[0] = binding.digest;
        if (material_name == "mReFabric") result[1] = binding.digest;
    }
    return result;
}

}  // namespace native_furniture_source
