#pragma once
#include "native_capture.h"

namespace native_face_binding_probe {
using native_capture::Row;
using native_capture::U;
using native_capture::read_metadata;

template<class T> bool read(T& value, U pointer) {
    return pointer && read_metadata(&value, pointer, sizeof(value));
}

inline bool name(std::array<char, 32>& out, U pointer) {
    uint16_t size = 0;
    return read(size, pointer) && size && size < out.size() &&
           read_metadata(out.data(), pointer + 2, size + 1) && out[size] == '\0';
}

struct Binding {
    U material = 0;
    U archive = 0;
    std::array<U, 2> objects{};
    uint64_t digest = 0;
    std::array<char, 32> name{};
};
inline std::mutex lock;
inline std::array<Binding, 32> bindings;

inline bool header_name(std::array<char, 32>& result, U material, U& header) {
    uint32_t magic = 0;
    U label = 0;
    return read(header, material) && read(magic, header) && magic == 0x54414d46 &&
           read(label, header + 8) && name(result, label);
}

inline Binding identify(U material, U texture, bool eye, bool mix) {
    Binding found;
    found.material = material;
    uint32_t magic = 0, format = 0, width = 0, height = 0, image_size = 0;
    U texture_label = 0, mip_table = 0, mip = 0;
    if (!read(magic, texture) || magic != 0x49545242 || !read(format, texture + 0x1c) ||
        !read(width, texture + 0x24) || !read(height, texture + 0x28) ||
        !read(image_size, texture + 0x50) || !read(texture_label, texture + 0x60) ||
        !name(found.name, texture_label) || !read(found.archive, texture + 0x68) || !read(mip_table, texture + 0x70) ||
        !read(mip, mip_table) || !read(found.objects, texture + 0x88) ||
        !found.objects[0] || !found.objects[1]) return {};
    const uint32_t bytes = eye ? 32768 : mix ? 16384 : 8192;
    const uint32_t expected_format = mix ? 0x2001 : eye ? 0x2006 : 0x1a06;
    const char* prefix = eye ? (mix ? "mEye_Mix." : "mEye_Alb.") : (mix ? "mMouth_Mix." : "mMouth_Alb.");
    if (height != 128 || image_size < bytes || width != (eye ? 256u : 128u) ||
        format != expected_format || std::strncmp(found.name.data(), prefix, std::strlen(prefix))) return {};
    std::array<uint8_t, 32768> pixels{};
    if (!read_metadata(pixels.data(), mip, bytes)) return {};
    found.digest = 14695981039346656037ull;
    for (uint32_t i = 0; i < bytes; ++i) found.digest = (found.digest ^ pixels[i]) * 1099511628211ull;
    return found;
}

inline Binding find_in_archive(const Binding& base, const std::array<U, 2>& active, bool eye, bool mix) {
    // The observed BRTI points to its relocated NX texture directory.
    // Material animation may select another entry without calling the base setter.
    uint32_t magic = 0, count = 0;
    U table = 0;
    std::array<U, 64> entries{};
    if (!read(magic, base.archive) || magic != 0x2020584e || !read(count, base.archive + 4) ||
        !count || count > entries.size() || !read(table, base.archive + 8) ||
        !read_metadata(entries.data(), table, count * sizeof(U))) return {};
    for (uint32_t i = 0; i < count; ++i) {
        std::array<U, 2> objects{};
        if (!entries[i] || !read(objects, entries[i] + 0x88) || objects != active) continue;
        const auto binding = identify(base.material, entries[i], eye, mix);
        if (binding.material && binding.archive == base.archive && binding.objects == active) return binding;
    }
    return {};
}

inline void observe(U material, U texture, uint32_t slot, bool live = false) {
    const auto& sink = native_capture::sink();
    if (slot || (!live && (!sink.path || !*sink.path || sink.done.load(std::memory_order_relaxed)))) return;
    std::array<char, 32> material_name{};
    U header = 0;
    if (!header_name(material_name, material, header)) return;
    const bool eye = std::strcmp(material_name.data(), "mEye") == 0;
    if (!eye && std::strcmp(material_name.data(), "mMouth") != 0) return;
    const auto found = identify(material, texture, eye, false);
    if (!found.material) return;
    std::lock_guard guard(lock);
    for (auto& entry : bindings) {
        if (!entry.material || entry.material == material) {
            entry = found;
            return;
        }
    }
}

inline Binding current(U model, uint32_t kind, bool family = false) {
    U materials = 0;
    if (kind > 1 || !read(materials, model + 0x120) || !materials) return {};
    const U material = materials + (kind + 1) * 0x80;
    U header = 0, textures = 0, views = 0;
    std::array<char, 32> label{};
    std::array<U, 2> objects{};
    if (!header_name(label, material, header) ||
        std::strcmp(label.data(), kind ? "mMouth" : "mEye") ||
        !read(textures, material + 0x50) || !read(views, material + 0x58) ||
        !read(objects[0], textures) || !read(objects[1], views) ||
        !objects[0] || !objects[1]) return {};
    Binding base;
    {
        std::lock_guard guard(lock);
        for (const auto& item : bindings) {
            if (item.material != material) continue;
            base = item;
            break;
        }
    }
    if (base.objects == objects) return base;
    return family && base.material ? find_in_archive(base, objects, kind == 0, false) : Binding{};
}

inline void publish(const Row& leaf) {
    for (uint32_t kind = 0; kind < 2; ++kind) {
        const auto item = current(leaf.c, kind);
        if (!item.material) continue;
        Row row{79, 2 + kind, leaf.frame, leaf.a, leaf.b, leaf.c, leaf.d, leaf.e, leaf.f};
        std::memcpy(row.words.data(), &item.digest, sizeof(item.digest));
        std::memcpy(row.words.data() + 4, item.name.data(), item.name.size());
        native_capture::sink().add_locked(row);
    }
}
}
