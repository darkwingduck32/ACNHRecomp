#pragma once

#include "native_face_binding_probe.h"

#include <string_view>

namespace native_face_normal_probe {
using native_capture::U;
using native_capture::read_metadata;
using native_face_binding_probe::Binding;
using native_face_binding_probe::header_name;
using native_face_binding_probe::name;
using native_face_binding_probe::read;

inline constexpr uint32_t slot = 1;

inline std::string_view suffix(std::string_view label, bool eye) {
    const std::string_view prefix = eye ? "mEye_Nrm." : "mMouth_Nrm.";
    if (!label.starts_with(prefix)) return {};
    const auto variant = label.substr(prefix.size());
    if (variant.empty() || variant.size() > 2 || (variant.size() > 1 && variant.front() == '0')) return {};
    unsigned ordinal = 0;
    for (const char digit : variant) {
        if (digit < '0' || digit > '9') return {};
        ordinal = 10 * ordinal + static_cast<unsigned>(digit - '0');
    }
    return ordinal < (eye ? 16u : 9u) ? variant : std::string_view{};
}

inline U active_slot(U model, bool eye, std::array<U, 2>& objects) {
    U materials = 0, header = 0, slots = 0, label = 0, textures = 0, views = 0;
    std::array<char, 32> material_name{}, slot_name{};
    if (!read(materials, model + 0x120) || !materials) return 0;
    const auto material = materials + (eye ? 1 : 2) * 0x80;
    if (!header_name(material_name, material, header) || std::strcmp(material_name.data(), eye ? "mEye" : "mMouth") ||
        !read(slots, header + 0x30) || !slots || !read(label, slots + sizeof(U) * slot) || !name(slot_name, label) ||
        std::strcmp(slot_name.data(), eye ? "mEye_Nrm.0" : "mMouth_Nrm.0") ||
        !read(textures, material + 0x50) || !textures || !read(views, material + 0x58) || !views ||
        !read(objects[0], textures + sizeof(U) * slot) || !read(objects[1], views + sizeof(U) * slot) ||
        !objects[0] || !objects[1]) return 0;
    return material;
}

inline Binding identify(U material, U brti, bool eye, const std::array<U, 2>& active) {
    Binding result;
    uint32_t magic = 0, format = 0, width = 0, height = 0, depth = 0, layers = 0, size = 0, components = 0;
    uint16_t tile = 0, levels = 0, samples = 0;
    U label = 0, mips = 0, mip = 0;
    const uint32_t bytes = eye ? 32768 : 16384;
    if (!read(magic, brti) || magic != 0x49545242 ||
        !read(tile, brti + 0x12) || tile || !read(levels, brti + 0x16) || levels != (eye ? 9 : 8) ||
        !read(samples, brti + 0x18) || samples != 1 || !read(format, brti + 0x1c) || format != 0x1e02 ||
        !read(width, brti + 0x24) || width != (eye ? 256u : 128u) ||
        !read(height, brti + 0x28) || height != 128 || !read(depth, brti + 0x2c) || depth != 1 ||
        !read(layers, brti + 0x30) || layers != 1 || !read(size, brti + 0x50) || size < bytes ||
        !read(components, brti + 0x58) || components != 0x01000302 ||
        !read(label, brti + 0x60) || !name(result.name, label) || suffix(result.name.data(), eye).empty() ||
        !read(result.archive, brti + 0x68) || !result.archive || !read(mips, brti + 0x70) ||
        !read(mip, mips) || !mip || !read(result.objects, brti + 0x88) || result.objects != active) return {};

    std::array<uint8_t, 32768> pixels;
    if (!read_metadata(pixels.data(), mip, bytes)) return {};
    uint64_t digest = 14695981039346656037ull;
    for (uint32_t i = 0; i < bytes; ++i) digest = (digest ^ pixels[i]) * 1099511628211ull;
    result.material = material;
    result.digest = digest;
    return result;
}

struct Observation {
    U model{};
    Binding anchor, resolved;
};

inline std::mutex lock;
inline std::array<Observation, 32> observed{};

inline void observe(U model, U material, U brti, uint32_t slot_index) {
    if (slot_index != slot) return;
    U header = 0;
    std::array<char, 32> material_name{};
    if (!header_name(material_name, material, header)) return;
    const bool eye = !std::strcmp(material_name.data(), "mEye");
    if (!eye && std::strcmp(material_name.data(), "mMouth")) return;
    std::array<U, 2> objects{};
    if (active_slot(model, eye, objects) != material) return;
    const auto binding = identify(material, brti, eye, objects);
    if (!binding.material) return;

    std::lock_guard guard(lock);
    for (auto& entry : observed) {
        if (!entry.anchor.material || entry.anchor.material == material) {
            entry = {model, binding, {}};
            return;
        }
    }
}

inline Binding find_in_archive(const Binding& anchor, bool eye, const std::array<U, 2>& active) {
    // Animated expressions can change the active objects without calling the FMAT setter again.
    uint32_t magic = 0, count = 0;
    U table = 0;
    std::array<U, 64> entries;
    if (!read(magic, anchor.archive) || magic != 0x2020584e || !read(count, anchor.archive + 4) ||
        !count || count > entries.size() || !read(table, anchor.archive + 8) || !table ||
        !read_metadata(entries.data(), table, count * sizeof(U))) return {};
    for (uint32_t i = 0; i < count; ++i) {
        if (!entries[i]) continue;
        std::array<U, 2> objects{};
        if (!read(objects, entries[i] + 0x88) || objects != active) continue;
        const auto binding = identify(anchor.material, entries[i], eye, active);
        if (binding.material && binding.archive == anchor.archive) return binding;
    }
    return {};
}

inline Binding current(U model, bool eye) {
    std::array<U, 2> objects{};
    const auto material = active_slot(model, eye, objects);
    if (!material) return {};
    Binding anchor;
    {
        std::lock_guard guard(lock);
        for (const auto& entry : observed) {
            if (entry.model != model || entry.anchor.material != material) continue;
            if (entry.anchor.objects == objects) return entry.anchor;
            if (entry.resolved.objects == objects) return entry.resolved;
            anchor = entry.anchor;
            break;
        }
    }
    if (!anchor.material) return {};
    const auto binding = find_in_archive(anchor, eye, objects);
    std::array<U, 2> now{};
    if (!binding.material || active_slot(model, eye, now) != material || now != objects) return {};
    std::lock_guard guard(lock);
    for (auto& entry : observed) {
        if (entry.model == model && entry.anchor.material == material &&
            entry.anchor.archive == anchor.archive && entry.anchor.objects == anchor.objects) {
            entry.resolved = binding;
            return binding;
        }
    }
    return {};
}
}
