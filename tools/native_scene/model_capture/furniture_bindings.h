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
    uint64_t epoch{};
};

inline std::map<U, RemakeBinding> bindings;

inline uint64_t texture_fingerprint(U texture) {
    U table = 0, image = 0;
    uint32_t bytes = 0;
    if (!read(bytes, texture + 0x50) || !bytes || bytes > (8u << 20) ||
        !read(table, texture + 0x70) || !read(image, table)) return 0;
    std::vector<uint8_t> data(bytes);
    if (!read_metadata(data.data(), image, data.size())) return 0;
    uint64_t digest = 14695981039346656037ull;
    for (auto byte : data) digest = (digest ^ byte) * 1099511628211ull;
    return digest;
}

inline std::array<U, 2> texture_objects(U material, size_t slot) {
    U textures = 0, views = 0;
    std::array<U, 2> active{};
    if (!read(textures, material + 0x50) || !textures || !read(views, material + 0x58) || !views ||
        !read(active[0], textures + slot * sizeof(U)) || !read(active[1], views + slot * sizeof(U))) return {};
    return active;
}

inline U active_texture(U material, size_t slot) {
    const auto active = texture_objects(material, slot);
    if (!active[1] || active[0] < 0x1a0) return 0;
    std::array<U, 2> stored{};
    // Embedded BNTX places the texture object 0x1a0 bytes into its BRTI.
    const U info = active[0] - 0x1a0;
    U directory = 0;
    uint32_t tag = 0;
    if (!read(tag, info) || tag != 0x49545242 || !read(stored, info + 0x88) || stored != active ||
        !read(directory, info + 0x68) || directory >= info ||
        !read(tag, directory) || tag != 0x2020584e) return 0;
    return info;
}

inline std::string_view room_texture_name(U address, std::array<char, 64>& buffer) {
    uint16_t length{};
    if (!read(length, address) || !length || length >= buffer.size() ||
        !read_metadata(buffer.data(), address + 2, length)) return {};
    return {buffer.data(), length};
}

inline std::optional<std::string_view> active_room_finish(U material, U header, std::array<char, 64>& name) {
    uint8_t count{};
    U names{};
    if (!read(count, header + 157) || count > 32 || !read(names, header + 48)) return {};
    for (size_t slot = 0; slot < count; ++slot) {
        U label{};
        if (!read(label, names + slot * sizeof(U))) return {};
        const auto authored = room_texture_name(label, name);
        if (!authored.starts_with("mDummy") || !authored.ends_with("_Alb")) continue;
        const U texture = active_texture(material, slot);
        if (!texture || !read(label, texture + 0x60)) return {};
        const auto bound = room_texture_name(label, name);
        if (!bound.starts_with("RoomTex") || !bound.ends_with("_Alb")) return {};
        return bound.substr(0, bound.size() - 4);
    }
    return std::string_view{};
}

struct OutfitBinding {
    std::array<U, 2> textures;
    std::array<uint64_t, 2> digests;
    uint64_t epoch;
};

inline bool texture_name(U address, std::string_view expected) {
    uint16_t length = 0;
    std::array<char, 16> name{};
    return read(length, address) && length == expected.size() && length < name.size() &&
           read_metadata(name.data(), address + 2, length) && std::string_view(name.data(), length) == expected;
}

inline std::array<U, 2> active_design(U model, U resource, uint16_t index, std::string_view material_label,
                                     std::string_view texture_label) {
    U materials{};
    uint16_t count{};
    if (!read(materials, model + 0x120) || !materials || !read(count, resource + 0x6c) || index >= count) return {};
    const U material = materials + index * 0x80;
    U header{}, material_name{}, names{};
    uint32_t tag{};
    uint8_t slots{};
    if (!read(header, material) || !read(tag, header) || tag != 0x54414d46 ||
        !read(material_name, header + 8) || !texture_name(material_name, material_label) ||
        !read(slots, header + 157) || slots > 32 || !read(names, header + 48) || !names) return {};
    for (size_t slot = 0; slot < slots; ++slot) {
        U label{};
        if (!read(label, names + slot * sizeof(U))) return {};
        if (texture_name(label, texture_label)) return texture_objects(material, slot);
    }
    return {};
}

inline std::array<U, 2> active_shirt_design(U model, U resource) {
    return active_design(model, resource, 0, "mTops", "mTops_Alb");
}

inline std::array<uint64_t, 2> active_outfit(U material, U header,
                                             const native_scene::asset_channel::OutfitMaterial& garment) {
    U names = 0;
    uint8_t count = 0;
    if (!read(count, header + 157) || count > 32 || !read(names, header + 48) || !names) return {};
    constexpr size_t absent = SIZE_MAX;
    const std::array expected{garment.albedo, garment.opacity};
    std::array<size_t, 2> slots{absent, absent};
    std::array<U, 2> textures{};
    for (size_t i = 0; i < count; ++i) {
        U label = 0;
        if (!read(label, names + i * sizeof(U))) return {};
        for (size_t target = 0; target < expected.size(); ++target) {
            if (!texture_name(label, expected[target])) continue;
            if (slots[target] != absent) return {};
            slots[target] = i;
            textures[target] = active_texture(material, i);
            if (!textures[target]) return {};
        }
    }
    if (!textures[0]) return {};
    static std::mutex outfit_lock;
    static std::map<U, OutfitBinding> outfits;
    const auto epoch = outfit_epoch.load(std::memory_order_relaxed);
    std::lock_guard guard(outfit_lock);
    const auto found = outfits.find(material);
    if (found != outfits.end() && found->second.epoch == epoch && found->second.textures == textures)
        return found->second.digests;
    std::array<uint64_t, 2> digests{};
    for (size_t target = 0; target < textures.size(); ++target) {
        if (!textures[target]) continue;
        U label = 0;
        if (!read(label, textures[target] + 0x60) || !texture_name(label, expected[target])) return {};
        digests[target] = texture_fingerprint(textures[target]);
        if (!digests[target] || textures[target] != active_texture(material, slots[target])) return {};
    }
    if (outfits.size() >= 256) outfits.clear();
    outfits.insert_or_assign(material, OutfitBinding{textures, digests, epoch});
    return digests;
}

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
    RemakeBinding binding{.slot = slot, .epoch = remake_epoch.load(std::memory_order_relaxed)};
    if (!read(binding.objects, texture + 0x88) || !binding.objects[0] || !binding.objects[1]) return;
    binding.digest = texture_fingerprint(texture);
    if (!binding.digest) return;
    std::lock_guard guard(lock);
    if (bindings.size() >= 4096) bindings.clear();
    bindings.insert_or_assign(material, binding);
}

inline std::optional<RemakeBinding> current_remake(U material, U header, std::string_view texture_name,
                                                  uint64_t epoch) {
    U names{};
    uint8_t count{};
    if (!read(count, header + 157) || count > 32 || !read(names, header + 48)) return {};
    for (uint32_t slot = 0; slot < count; ++slot) {
        U label{};
        if (!read(label, names + slot * sizeof(U)) || !native_furniture_source::texture_name(label, texture_name))
            continue;
        const U info = active_texture(material, slot);
        RemakeBinding binding{.slot = slot, .epoch = epoch};
        if (!info || !read(label, info + 0x60) || !native_furniture_source::texture_name(label, texture_name) ||
            !read(binding.objects, info + 0x88)) return {};
        binding.digest = texture_fingerprint(info);
        if (!binding.digest || info != active_texture(material, slot)) return {};
        return binding;
    }
    return {};
}

inline std::array<uint64_t, 2> active_remakes(U wrapper, U resource, uint32_t* expected = nullptr) {
    std::array<uint64_t, 2> result{};
    U materials = 0;
    uint16_t count = 0;
    if (!read(materials, wrapper + 0x120) || !materials || !read(count, resource + 0x6c) || count > 96)
        return result;
    std::lock_guard guard(lock);
    const auto epoch = remake_epoch.load(std::memory_order_relaxed);
    for (uint16_t i = 0; i < count; ++i) {
        const U material = materials + i * 0x80;
        const auto found = bindings.find(material);
        if (!expected && found == bindings.end()) continue;
        U header = 0, label = 0, textures = 0, views = 0;
        uint32_t tag = 0;
        uint16_t length = 0;
        std::array<char, 16> name{};
        std::array<U, 2> active{};
        if (!read(header, material) || !read(tag, header) || tag != 0x54414d46 || !read(label, header + 8) ||
            !read(length, label) || length >= name.size() || !read_metadata(name.data(), label + 2, length)) continue;
        const std::string_view material_name(name.data(), length);
        if (material_name != "mReBody" && material_name != "mReFabric") continue;
        const unsigned index = material_name == "mReFabric";
        if (expected) *expected |= 1u << index;
        if (found != bindings.end()) {
            const auto& binding = found->second;
            if ((!expected || binding.epoch == epoch) &&
                read(textures, material + 0x50) && textures && read(views, material + 0x58) && views &&
                read(active[0], textures + binding.slot * sizeof(U)) &&
                read(active[1], views + binding.slot * sizeof(U)) && active == binding.objects) {
                result[index] = binding.digest;
                continue;
            }
        }
        if (!expected) continue;
        const auto binding = current_remake(material, header, index ? "mReFabric_Alb" : "mReBody_Alb", epoch);
        if (!binding) continue;
        result[index] = binding->digest;
        if (bindings.size() >= 4096) bindings.clear();
        bindings.insert_or_assign(material, *binding);
    }
    return result;
}

}  // namespace native_furniture_source
