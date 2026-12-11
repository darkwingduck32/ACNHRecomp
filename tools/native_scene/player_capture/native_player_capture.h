#pragma once
#include "native_capture.h"
#include <algorithm>

namespace native_player_capture {
using native_capture::U;
using native_capture::Row;

// These are the native active handle records in 224ad28 and 2249920.
inline constexpr U equipment_slots[] = {0xbdd0, 0xbde0, 0xbde8, 0xbdf0, 0x1480, 0xbe10};

inline uint32_t equipment_handle(U component, U offset) {
    const U slot = nx::ld<U>(component + offset);
    if (!slot) return 0;
    const auto current = nx::ld<uint32_t>(slot + 0x10) & 1;
    return nx::ld<uint32_t>(slot + (offset == 0xbe10 ? 0x1c + 0x14 * current : 0x28 + 0x20 * current));
}

inline bool owns_equipment(U component, uint32_t handle) {
    for (const U offset : equipment_slots)
        if (equipment_handle(component, offset) == handle) return true;
    return false;
}

inline U live_actor(U table, uint32_t handle) {
    const U actor = handle ? nx::ld<U>(table + 8 * (handle >> 20)) : 0;
    if (!actor || nx::ld<uint32_t>(actor + 0x230) != handle ||
        (nx::ld<uint32_t>(actor + 0x248) & 2)) return 0;
    return actor;
}

struct Resident {
    U table = 0;
    U actor = 0;
    uint32_t handle = 0;
};

inline U actor_table(U base) {
    const U global = nx::ld<U>(base + 0x4ab27c0);
    const U registry = global ? nx::ld<U>(global) : 0;
    const U records = registry ? nx::ld<U>(registry + 0x1c0) : 0;
    return records ? nx::ld<U>(records + 8) : 0;
}

inline Resident resident_zero(U base) {
    // This isolated copied-save fixture targets resident slot zero.
    const U manager_global = nx::ld<U>(base + 0x4ab4718);
    const U manager = manager_global ? nx::ld<U>(manager_global) : 0;
    if (!manager) return {};
    const auto handle = nx::ld<uint32_t>(manager + 0xde8);
    if (!handle) return {};
    const U table = actor_table(base);
    if (!table) return {};
    const U resident = live_actor(table, handle);
    if (!resident || nx::ld<U>(resident) != base + 0x497f520) return {};
    return {table, resident, handle};
}

struct CheekSelection {
    U actor = 0;
    uint32_t handle = 0;
    uint8_t selector = 0;
    std::array<U, 2> binding{};
    std::array<char, 64> texture{};
};

inline std::mutex cheek_lock;
inline CheekSelection cheek_selection;

template<class T>
inline bool face_read(T& out, U pointer) {
    return native_capture::read_metadata(&out, pointer, sizeof(T));
}

inline bool face_name(std::array<char, 64>& out, U pointer) {
    uint16_t size = 0;
    return face_read(size, pointer) && size > 0 && size < out.size() &&
           native_capture::read_metadata(out.data(), pointer + 2, size + 1) &&
           !out[size] && std::strlen(out.data()) == size;
}

inline void cheek_resolved(U component, U texture, U base) {
    const auto& sink = native_capture::sink();
    if (!sink.path || !*sink.path || sink.done.load(std::memory_order_relaxed)) return;
    const auto [table, actor, handle] = resident_zero(base);
    if (!actor || nx::ld<U>(actor + 0x60) != component) return;

    CheekSelection result;
    result.actor = actor;
    result.handle = handle;
    uint32_t signature = 0;
    U name = 0;
    if (!face_read(signature, texture) || signature != 0x49545242u ||
        !face_read(name, texture + 0x60) || !face_name(result.texture, name) ||
        !face_read(result.selector, component + 0xc1ae) ||
        !face_read(result.binding, texture + 0x88) || !result.binding[0]) return;

    std::lock_guard guard(cheek_lock);
    cheek_selection = result;
}

inline void publish_skin(const Row& leaf, U component) {
    // 224b3c8 stores the ordinal consumed by CharaMakeSkinColorParam.
    uint8_t selector = 0;
    if (!face_read(selector, component + 0xc1b0)) return;
    Row row{79, 1, leaf.frame, leaf.a, leaf.b, leaf.c, leaf.d, leaf.e, leaf.f};
    row.words[0] = selector;
    native_capture::sink().add_locked(row);
}

inline void publish_cheek(const Row& leaf, U component) {
    // Material and texture indices are verified against the named PlayerBody FMDL.
    U material = 0, header = 0, name = 0, slots = 0;
    std::array<char, 64> label{};
    uint32_t signature = 0;
    if (!face_read(material, leaf.c + 0x120) || !material ||
        !face_read(header, material) || !face_read(signature, header) ||
        signature != 0x54414d46u || !face_read(name, header + 8) ||
        !face_name(label, name) || std::strcmp(label.data(), "mCheek") ||
        !face_read(slots, header + 0x30) || !slots ||
        !face_read(name, slots) || !face_name(label, name) ||
        std::strcmp(label.data(), "mCheek_Alb.0")) return;

    U textures = 0, views = 0;
    uint8_t selector = 0;
    std::array<U, 2> live{};
    if (!face_read(textures, material + 0x50) || !face_read(views, material + 0x58) ||
        !face_read(live[0], textures) || !face_read(live[1], views) ||
        !face_read(selector, component + 0xc1ae)) return;
    std::lock_guard guard(cheek_lock);
    const auto& observed = cheek_selection;
    if (observed.actor != leaf.a || observed.handle != leaf.f ||
        selector != observed.selector || live != observed.binding) return;
    Row row{79, 0, leaf.frame, leaf.a, leaf.b, leaf.c, leaf.d, leaf.e, leaf.f};
    row.words[0] = selector;
    std::memcpy(row.words.data() + 4, observed.texture.data(), observed.texture.size());
    native_capture::sink().add_locked(row);
}

inline void publish(U component, U body, U assembly, U base, U site = 0x63c208, U updated_model = 0) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame) || !component || !body || !assembly) return;
    const U actor = nx::ld<U>(component + 0x48);
    if (!actor || nx::ld<U>(actor + 0x60) != component || nx::ld<U>(actor + 0x68) != body) return;
    const U type = nx::ld<U>(actor) - base;
    const bool equipment = type == 0x4984ad8 || type == 0x4985068 || type == 0x4974ca0 ||
                           type == 0x49849c8 || type == 0x4984be8;
    if (type != 0x497f520 && !equipment) return;
    const auto [table, resident, handle] = resident_zero(base);
    if (!resident) return;
    uint32_t actor_handle = handle;
    if (equipment) {
        actor_handle = nx::ld<uint32_t>(actor + 0x230);
        const U resident_component = nx::ld<U>(resident + 0x60);
        if (!resident_component || !actor_handle || live_actor(table, actor_handle) != actor ||
            !owns_equipment(resident_component, actor_handle)) return;
    } else if (resident != actor) return;

    std::lock_guard guard(sink.lock);
    static std::array<std::array<unsigned, 3>, 2> publishers{};
    auto& published = publishers[equipment][frame + 1 - sink.start];
    if (published > 16) return;
    if (published++ == 16) {
        sink.add_locked({equipment ? 77u : 73u, 0, frame, actor});
        return;
    }
    const auto count = nx::ld<int32_t>(assembly + 0x30);
    const U entries = nx::ld<U>(assembly + 0x38);
    Row owner{equipment ? 74u : 70u, 0, frame, actor, body, assembly, actor_handle, site, component};
    native_capture::copy(owner.words.data(), assembly + 0x238, 48);
    owner.words[12] = static_cast<uint32_t>(count);
    if (equipment) {
        owner.words[13] = handle;
        owner.words[14] = static_cast<uint32_t>(type);
        const U item = nx::ld<U>(actor + 0x228);
        if (item && native_capture::read_metadata(owner.words.data() + 15, item, 8))
            owner.words[17] = 1;
    }
    sink.add_locked(owner);
    if (!equipment) {
        for (uint32_t slot = 0; slot < std::size(equipment_slots); ++slot) {
            const uint32_t item_handle = equipment_handle(component, equipment_slots[slot]);
            const U item_actor = live_actor(table, item_handle);
            if (!item_actor) continue;
            const U item_type = nx::ld<U>(item_actor) - base;
            sink.add_locked({78, slot, frame, actor, handle, item_actor, item_handle,
                             item_type, equipment_slots[slot]});
        }
    }
    if (!entries || count < 1 || count > 32) return;
    for (int i = 0; i < count; ++i) {
        const U entry = nx::ld<U>(entries + 8 * i);
        if (!entry) continue;
        const U model = nx::ld<U>(entry);
        if (!model || (updated_model && model != updated_model)) continue;
        // The exact named FMDL is the first member of ModelObj at wrapper+d8.
        const U resource = nx::ld<U>(model + 0xd8);
        uint32_t signature = 0;
        if (!native_capture::read_metadata(&signature, resource, 4) || signature != 0x4c444d46u) continue;
        const U name = nx::ld<U>(resource + 8);
        uint16_t length = 0;
        if (!native_capture::read_metadata(&length, name, 2) || !length || length > 63) continue;
        const U skeleton = nx::ld<U>(model + 0x110);
        const auto bone_count = skeleton ? nx::ld<uint16_t>(skeleton + 0x50) : 0;
        Row leaf{equipment ? 75u : 71u, static_cast<uint32_t>(i), frame, actor, assembly, model,
                 resource, skeleton, actor_handle};
        leaf.words[0] = bone_count;
        leaf.words[1] = nx::ld<uint16_t>(entry + 0x18);
        leaf.words[2] = nx::ld<uint16_t>(entry + 0x1a);
        leaf.words[3] = nx::ld<uint8_t>(entry + 0x1e);
        if (!native_capture::read_metadata(leaf.words.data() + 4, name + 2, length + 1)) continue;
        const char* label = reinterpret_cast<const char*>(leaf.words.data() + 4);
        if (label[length]) continue;
        sink.add_locked(leaf);
        if (!equipment && !std::strcmp(label, "PlayerBody")) {
            publish_skin(leaf, component);
            publish_cheek(leaf, component);
        }
        if (!equipment && std::strncmp(label, "Cap", 3) && std::strcmp(label, "PlayerBody")) continue;
        const U matrices = skeleton ? nx::ld<U>(skeleton + 0x20) : 0;
        if (!matrices || !bone_count || bone_count > 64) continue;
        for (uint32_t bone = 0; bone < bone_count; ++bone) {
            Row matrix{equipment ? 76u : 72u, bone, frame, actor, assembly, model,
                       resource, skeleton, actor_handle};
            native_capture::copy(matrix.words.data(), matrices + 64 * bone, 64);
            sink.add_locked(matrix);
        }
    }
}

inline void equipment_palette(U model, U base) {
    if (!native_capture::sink().range(native_capture::frame())) return;
    const U fres = nx::ld<U>(model + 0xd8);
    uint32_t signature = 0;
    if (!native_capture::read_metadata(&signature, fres, 4) || signature != 0x4c444d46u) return;
    const U name = nx::ld<U>(fres + 8);
    uint16_t length = 0;
    char prefix[13]{};
    if (!native_capture::read_metadata(&length, name, 2) || length < 10 ||
        !native_capture::read_metadata(prefix, name + 2, std::min<size_t>(length, sizeof prefix))) return;
    U slot = 0;
    U type = 0;
    if (!std::memcmp(prefix, "PlayerTops", 10)) {
        slot = 0xbde8;
        type = 0x4985068;
    } else if (!std::memcmp(prefix, "PlayerBottoms", 13)) {
        slot = 0xbdf0;
        type = 0x49849c8;
    } else if (!std::memcmp(prefix, "PlayerHair", 10)) {
        slot = 0xbe10;
        type = 0x4984be8;
    } else return;
    const auto [table, resident, handle] = resident_zero(base);
    if (!resident) return;
    const U player = nx::ld<U>(resident + 0x60);
    if (!player) return;
    const U actor = live_actor(table, equipment_handle(player, slot));
    if (!actor || nx::ld<U>(actor) != base + type) return;
    const U component = nx::ld<U>(actor + 0x60);
    if (!component) return;
    const U assembly = nx::ld<U>(component + 0x1150);
    if (!assembly) return;
    const auto count = nx::ld<int32_t>(assembly + 0x30);
    const U entries = nx::ld<U>(assembly + 0x38);
    if (!entries || count < 1 || count > 32) return;
    for (int i = 0; i < count; ++i) {
        const U entry = nx::ld<U>(entries + 8 * i);
        if (entry && nx::ld<U>(entry) == model) {
            publish(component, nx::ld<U>(actor + 0x68), assembly, base, 0x38d6dac, model);
            return;
        }
    }
}
}
