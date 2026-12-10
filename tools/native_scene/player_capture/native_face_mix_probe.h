#pragma once
#include "native_face_binding_probe.h"

namespace native_face_mix_probe {
using native_face_binding_probe::read;
using native_face_binding_probe::name;
using native_face_binding_probe::header_name;
using native_face_binding_probe::Binding;
using native_capture::Row;
using native_capture::U;

struct Observation {
    U model = 0;
    Binding texture;
};

inline std::mutex lock;
inline std::array<Observation, 32> bindings{};

inline bool mix_slots(U material, unsigned kind, std::array<U, 2>& objects) {
    U header = 0, slots = 0, label = 0, textures = 0, views = 0;
    std::array<char, 32> material_name{}, slot_name{};
    return header_name(material_name, material, header) &&
           !std::strcmp(material_name.data(), kind ? "mMouth" : "mEye") &&
           read(slots, header + 0x30) && slots && read(label, slots + 16) &&
           name(slot_name, label) && !std::strcmp(slot_name.data(), kind ? "mMouth_Mix.0" : "mEye_Mix.0") &&
           read(textures, material + 0x50) && read(views, material + 0x58) &&
           textures && views && read(objects[0], textures + 16) && read(objects[1], views + 16) &&
           objects[0] && objects[1];
}

inline void observe(U model, U material, U brti, uint32_t slot, bool live = false) {
    const auto& sink = native_capture::sink();
    if (slot != 2 || (!live && (!sink.path || !*sink.path || sink.done.load(std::memory_order_relaxed))))
        return;
    U header = 0;
    std::array<char, 32> material_name{};
    if (!header_name(material_name, material, header)) return;
    const unsigned kind = !std::strcmp(material_name.data(), "mMouth");
    if (!kind && std::strcmp(material_name.data(), "mEye")) return;
    U materials = 0;
    if (!read(materials, model + 0x120) || !materials || material != materials + (kind + 1) * 0x80) return;
    std::array<U, 2> active{};
    if (!mix_slots(material, kind, active)) return;
    const auto texture = native_face_binding_probe::identify(material, brti, kind == 0, true);
    if (!texture.material || texture.objects != active) return;
    std::lock_guard guard(lock);
    for (auto& candidate : bindings) {
        if (!candidate.texture.material || candidate.texture.material == material) {
            candidate = {model, texture};
            return;
        }
    }
}

inline Binding current(U model, unsigned kind, bool family = false) {
    U materials = 0;
    if (kind > 1 || !read(materials, model + 0x120) || !materials) return {};
    const U material = materials + (kind + 1) * 0x80;
    std::array<U, 2> objects{};
    if (!mix_slots(material, kind, objects)) return {};
    Binding base;
    {
        std::lock_guard guard(lock);
        for (const auto& candidate : bindings) {
            if (candidate.model != model || candidate.texture.material != material) continue;
            base = candidate.texture;
            break;
        }
    }
    if (base.objects == objects) return base;
    return family && base.material ? native_face_binding_probe::find_in_archive(base, objects, kind == 0, true) : Binding{};
}

inline void publish(const Row& leaf) {
    for (unsigned kind = 0; kind < 2; ++kind) {
        const auto observed = current(leaf.c, kind);
        if (!observed.material) continue;
        Row row{79, 5 + kind, leaf.frame, leaf.a, leaf.b, leaf.c, leaf.d, leaf.e, leaf.f};
        std::memcpy(row.words.data(), &observed.digest, sizeof(observed.digest));
        std::memcpy(row.words.data() + 4, observed.name.data(), observed.name.size());
        native_capture::sink().add_locked(row);
    }
}
}
