#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_player_capture.h"
#include "native_face_binding_probe.h"
#include "native_face_normal_probe.h"
#include "../museum_rooms.h"
#include "../held_item_family.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string_view>

namespace native_player_live {
using native_capture::U;
using native_capture::read_metadata;
using native_player_capture::equipment_handle;
using native_player_capture::live_actor;
using native_player_capture::resident_zero;
using Matrix = std::array<float, 12>;

struct Bind {
    uint32_t bone;
    Matrix inverse;
};

struct PartSpec {
    std::string_view name;
    U type;
    U slot;
    uint32_t item_id;
    uint32_t bone_count;
    std::span<const Bind> bind;
    int32_t evaluated_rigid_bone = -1;
    uint16_t held_variant = 0;
};

struct FaceVariant {
    uint64_t albedo, mix;
    uint32_t mesh;
};

#include "live_player_catalog.h"

#ifdef NX_PLAYER_CATALOG_EXPRESSION_FAMILIES
inline std::optional<uint32_t> expression_mesh(U model, unsigned kind, std::span<const FaceVariant> variants,
                                               uint64_t frame_id) {
    const auto albedo = native_face_binding_probe::current(model, kind, true);
    const auto mix = native_face_mix_probe::current(model, kind, true);
    std::optional<uint32_t> mesh;
    if (albedo.material && albedo.material == mix.material) {
        for (const auto& variant : variants) {
            if (variant.albedo != albedo.digest || variant.mix != mix.digest) continue;
            mesh = variant.mesh;
            break;
        }
    }
    static const bool trace = std::getenv("NX_NATIVE_SCENE_FACE_TRACE") != nullptr;
    if (trace)
        std::fprintf(stderr, "native resident face %llu %u %s %016llx %s %016llx %u\n",
                     static_cast<unsigned long long>(frame_id), kind,
                     albedo.material ? albedo.name.data() : "-", static_cast<unsigned long long>(albedo.digest),
                     mix.material ? mix.name.data() : "-", static_cast<unsigned long long>(mix.digest),
                     mesh.value_or(UINT32_MAX));
    return mesh;
}
#endif

inline constexpr uint32_t part_count = std::size(actor_parts);
static_assert(part_count > 0 && part_count <= 32);
inline constexpr size_t palette_count = [] {
    size_t total = 0;
    for (const auto& part : actor_parts) total += part.bind.size();
    return total;
}();
inline constexpr uint32_t rigid = UINT32_MAX;
inline constexpr U held_tool_slot = 0x1480;
inline constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

inline bool enabled() {
    static const bool value = [] {
        const auto* requested = std::getenv("NX_NATIVE_SCENE_LIVE_PLAYER");
        return requested && std::string_view(requested) == "1";
    }();
    return value;
}

template<class T>
inline T value_at(U base, U offset = 0) {
    T value{};
    return base && read_metadata(&value, base + offset, sizeof(value)) ? value : T{};
}

inline uint32_t snapshot_equipment_handle(U component, U offset) {
    const auto slot = value_at<U>(component, offset);
    const auto selection = value_at<uint32_t>(slot, 0x10) & 1u;
    const auto field = offset == 0xbe10 ? 0x1c + 0x14 * selection : 0x28 + 0x20 * selection;
    return value_at<uint32_t>(slot, field);
}

inline U snapshot_actor(U table, uint32_t handle) {
    const U actor = handle ? value_at<U>(table, 8ull * (handle >> 20)) : 0;
    return actor && value_at<uint32_t>(actor, 0x230) == handle && !(value_at<uint32_t>(actor, 0x248) & 2u) ?
        actor : 0;
}

struct Owner {
    U resident{}, actor{}, component{}, body{}, assembly{};
    uint32_t resident_handle{}, actor_handle{};
    bool operator==(const Owner&) const = default;
};

inline Owner owner_for(U base, const PartSpec& spec) {
    const auto [table, resident, handle] = resident_zero(base);
    if (!resident) return {};
    const U component = value_at<U>(resident, 0x60);
    if (!component) return {};
    const uint32_t actor_handle = spec.slot ? equipment_handle(component, spec.slot) : handle;
    const U actor = spec.slot ? live_actor(table, actor_handle) : resident;
    // The held slot identifies the live tool actor. The item and named leaf select its mesh.
    if (!actor || (spec.type ? value_at<U>(actor) != base + spec.type : spec.slot != held_tool_slot)) return {};
    if (spec.slot) {
        std::array<uint32_t, 2> words{};
        if (!read_metadata(words.data(), value_at<U>(actor, 0x228), sizeof(words)) || words[0] != spec.item_id)
            return {};
        // Held items store the model variant and durability use count in separate halfwords.
        const uint32_t variant = spec.slot == held_tool_slot ? words[1] & 0xffffu : words[1];
#ifdef NX_LIVE_EQUIPMENT_ASSETS
        // A custom garment's design variant comes from the live texture binding.
        if (variant != spec.held_variant && spec.name != native_scene::asset_channel::custom_shirt) return {};
#else
        if (variant != spec.held_variant) return {};
#endif
    }

    const U actor_component = value_at<U>(actor, 0x60);
    const U body = value_at<U>(actor, 0x68);
    const U assembly = value_at<U>(actor_component, 0x1150);
    if (!actor_component || value_at<U>(actor_component, 0x48) != actor || !body || !assembly) return {};
    return {resident, actor, actor_component, body, assembly, handle, actor_handle};
}

struct ModelName {
    std::array<char, 64> text{};
    uint16_t size = 0;
    std::string_view view() const { return {text.data(), size}; }
};

inline ModelName model_name(U model) {
    const U resource = value_at<U>(model, 0xd8);
    if (value_at<uint32_t>(resource) != 0x4c444d46u) return {};  // FMDL.
    const U address = value_at<U>(resource, 8);
    ModelName name;
    name.size = value_at<uint16_t>(address);
    if (!name.size || name.size >= name.text.size() ||
        !read_metadata(name.text.data(), address + 2, name.size + 1) || name.text[name.size]) return {};
    return name;
}

inline U select_model(U assembly, std::string_view name, U observed = 0) {
    const int32_t count = value_at<int32_t>(assembly, 0x30);
    const U entries = value_at<U>(assembly, 0x38);
    if (count < 1 || count > 32 || !entries) return 0;
    U result = 0;
    for (int32_t i = 0; i < count; ++i) {
        const U model = value_at<U>(value_at<U>(entries, 8 * i));
        if (model && (!observed || observed == model) && model_name(model).view() == name) {
            if (result) return 0;
            result = model;
        }
    }
    return result;
}

inline bool finite(const Matrix& matrix) {
    return std::all_of(matrix.begin(), matrix.end(), [](float value) { return std::isfinite(value); });
}

inline Matrix multiply(const Matrix& world, const Matrix& inverse) {
    Matrix result{};
    for (uint32_t row = 0; row < 3; ++row) {
        for (uint32_t column = 0; column < 4; ++column) {
            double value = 0;
            for (uint32_t k = 0; k < 3; ++k)
                value += double(world[4 * row + k]) * inverse[4 * k + column];
            if (column == 3)
                value += world[4 * row + 3];
            result[4 * row + column] = static_cast<float>(value);
        }
    }
    return result;
}

struct Pose {
    Owner owner{};
    U model{};
    Matrix rigid_root{};
    std::array<Matrix, 30> palette{};
#ifdef NX_PLAYER_CATALOG_STREAM_FACES
    Matrix face_transform{};
#endif
    bool operator==(const Pose&) const = default;
};

inline bool copy_pose(Pose& dst, const Owner& owner, U model, const PartSpec& spec) {
    const U skeleton = value_at<U>(model, 0x110);
    const auto count = value_at<uint16_t>(skeleton, 0x50);
    const U address = value_at<U>(skeleton, 0x20);
    std::array<std::array<float, 16>, 46> source{};
    if (count != spec.bone_count || count > source.size() ||
        !read_metadata(source.data(), address, count * sizeof(source.front())))
        return false;

    const auto convert = [&](uint32_t bone, Matrix& matrix) {
        const auto& source_matrix = source[bone];
        if (source_matrix[3] != 0 || source_matrix[7] != 0 || source_matrix[11] != 0 ||
            (source_matrix[15] != 0 && source_matrix[15] != 1)) return false;
        for (uint32_t row = 0; row < 3; ++row)
            for (uint32_t column = 0; column < 4; ++column)
                matrix[row * 4 + column] = source_matrix[column * 4 + row];
        return finite(matrix);
    };
    dst.owner = owner;
    dst.model = model;
    if (spec.bind.empty()) {
        if (spec.evaluated_rigid_bone >= 0) {
            const auto bone = static_cast<uint32_t>(spec.evaluated_rigid_bone);
            return bone < count && convert(bone, dst.rigid_root);
        }
        Matrix root{};
        return read_metadata(root.data(), owner.assembly + 0x238, sizeof(root)) &&
               convert(0, dst.rigid_root) && root == dst.rigid_root;
    }
    if (spec.bind.size() > dst.palette.size()) return false;
    for (size_t i = 0; i < spec.bind.size(); ++i) {
        const auto& bind = spec.bind[i];
        Matrix world{};
        if (bind.bone >= count || !convert(bind.bone, world)) return false;
        dst.palette[i] = multiply(world, bind.inverse);
        if (!finite(dst.palette[i])) return false;
    }
#ifdef NX_PLAYER_CATALOG_STREAM_FACES
    // PlayerBody's one rigid matrix is Head. The separate ear and nose shape
    // bones control visibility, while the vertices all index the rigid matrix.
    if (spec.name == "PlayerBody" && (count <= 31 || !convert(31, dst.face_transform))) return false;
#endif
    return true;
}

struct FramePoses {
    U frame = UINT64_MAX;
    uint32_t observed = 0;
    uint32_t reevaluated = 0;
    uint32_t conflicting = 0;
    std::array<Pose, part_count> parts{};
};

inline std::mutex poses_lock;
inline std::array<FramePoses, 3> poses;

inline constexpr U menu_preview_actor_type = 0x4806828;
struct PreviewOwner {
    U frame{};
    Owner owner{};
    bool conflicting{};
};
inline std::array<PreviewOwner, 3> preview_owners;

inline void observe_preview_owner(U frame, U actor, U component, U body, U assembly) {
    const auto handle = value_at<uint32_t>(actor, 0x230);
    if (!handle || value_at<U>(actor, 0x60) != component || value_at<U>(actor, 0x68) != body ||
        value_at<U>(component, 0x1150) != assembly) return;
    const Owner owner{actor, actor, component, body, assembly, handle, handle};
    std::lock_guard guard(poses_lock);
    auto& lane = preview_owners[frame % preview_owners.size()];
    if (lane.frame > frame) return;
    if (lane.frame == frame) {
        lane.conflicting |= lane.owner != owner;
        return;
    }
    lane = {frame, owner};
}

inline void observe(U frame, uint32_t part, const Owner& owner, U model, U base) {
    Pose fresh;
    const auto& spec = actor_parts[part];
    if (!copy_pose(fresh, owner, model, spec) || native_capture::frame() != frame ||
        owner_for(base, spec) != owner || select_model(owner.assembly, spec.name) != model) return;
    std::lock_guard lock(poses_lock);
    auto& slot = poses[frame % poses.size()];
    if (slot.frame != frame) {
        if (slot.frame != UINT64_MAX && slot.frame > frame) return;
        slot = FramePoses{frame};
    }
    const uint32_t mask = 1u << part;
    if (slot.observed & mask) {
        const auto& previous = slot.parts[part];
        if (previous.owner != fresh.owner || previous.model != fresh.model)
            slot.conflicting |= mask;
        else if (previous != fresh)
            slot.reevaluated |= mask;
        return;
    }
    slot.parts[part] = fresh;
    slot.observed |= mask;
}

#ifdef NX_LIVE_EQUIPMENT_ASSETS
inline void observe_clothing_root(U frame, U assembly, U base, U type);
inline void observe_hair_root(U frame, U component, U body, U assembly, U base);
inline constexpr U hair_slot = 0xbe10, hair_type = 0x4984be8;
#endif

inline void observe_root(U component, U body, U assembly, U base) {
    if (!enabled() || !component || !body || !assembly) return;
    const U frame = native_capture::frame();
    if (!native_capture::live::frame_window().contains(frame)) return;
    const U actor = value_at<U>(component, 0x48);
    const U type = value_at<U>(actor) - base;
    if (type == menu_preview_actor_type) {
        observe_preview_owner(frame, actor, component, body, assembly);
        return;
    }
#ifdef NX_LIVE_EQUIPMENT_ASSETS
    observe_clothing_root(frame, assembly, base, type);
    if (type == hair_type) observe_hair_root(frame, component, body, assembly, base);
#endif
    for (uint32_t part = 0; part < part_count; ++part) {
        const auto& spec = actor_parts[part];
        if (type != spec.type || spec.evaluated_rigid_bone >= 0 || (spec.slot && !spec.bind.empty())) continue;
        const auto owner = owner_for(base, spec);
        if (owner.component != component || owner.body != body || owner.assembly != assembly) continue;
        const U model = select_model(assembly, spec.name);
        if (model) observe(frame, part, owner, model, base);
    }
}

#ifdef NX_LIVE_EQUIPMENT_ASSETS
using AssetKind = native_scene::asset_channel::Kind;

struct EquippedSlot {
    U offset;
    std::string_view category, model_prefix;
    AssetKind kind;
    U primary_type{}, secondary_type{};
    bool rigid_root{};
};

inline constexpr std::array equipped_slots{
    EquippedSlot{held_tool_slot, "Tool", "Tool", AssetKind::held_tool},
    EquippedSlot{0xbdd0, "cap", "Cap", AssetKind::clothing, 0x4984ad8, 0, true},
    EquippedSlot{0xbdd8, "accessory", "Accessory", AssetKind::clothing, 0x4984698, 0, true},
    EquippedSlot{0xbde0, "accessory", "Accessory", AssetKind::clothing, 0x49847a8, 0, true},
    EquippedSlot{0xbde8, "tops", "PlayerTops", AssetKind::clothing, 0x4985068, 0x4974ca0},
    EquippedSlot{0xbdf0, "bottoms", "PlayerBottoms", AssetKind::clothing, 0x49849c8},
    EquippedSlot{0xbe00, "shoes", "Shoes", AssetKind::clothing, 0x4984cf8},
    EquippedSlot{0xbe08, "bag", "Bag", AssetKind::clothing, 0x49848b8},
};

inline U evaluated_actor(U model, U component, U assembly) {
    if (!component || !assembly || value_at<U>(component, 0x1150) != assembly ||
        select_model(assembly, model_name(model).view(), model) != model) return 0;
    const U actor = value_at<U>(component, 0x48);
    return actor && value_at<U>(actor, 0x60) == component ? actor : 0;
}

inline U actor_scene_heap(U actor, U base) {
    // Actors have individual heaps under the scene heap. Check the allocation type and both parent links.
    const U heap = value_at<U>(actor, 0x240);
    if (value_at<U>(heap) != base + 0x4a64448) return 0;
    const U parent = value_at<U>(heap, 8);
    return parent && parent == value_at<U>(heap, 0x40) ? parent : 0;
}

inline U evaluated_scene_heap(U model, U component, U assembly, U base) {
    const U actor = evaluated_actor(model, component, assembly);
    if (!actor) return 0;
    const U table = native_player_capture::actor_table(base);
    const auto handle = value_at<uint32_t>(actor, 0x230);
    if (!table || live_actor(table, handle) != actor) return 0;

    const U actor_type = value_at<U>(actor);
    constexpr U indoor_parts_type = 0x48c2b60;
    // IndoorActorIdrParts mode 2 applies the fossil manager's visibility to the entire model component.
    if (actor_type == base + indoor_parts_type && value_at<uint32_t>(actor, 0x274) == 2 &&
        !(value_at<uint32_t>(component, 0x11a0) & 1u) &&
        native_scene::museum_rooms::fossil_display(model_name(model).view())) return 0;

    constexpr U npc_cap_type = 0x4974a80;
    if (actor_type == base + npc_cap_type) {
        // NPC caps can be allocated outside the wearer's scene. The live actor
        // binding connects the cap's owner handle to the wearer's cap slot.
        const U wearer = live_actor(table, value_at<uint32_t>(actor, 0x234));
        const U wearer_component = value_at<U>(wearer, 0x60);
        if (wearer != actor && wearer_component && value_at<U>(wearer_component, 0x48) == wearer &&
            value_at<uint32_t>(wearer_component, 0x6c50) == handle)
            return actor_scene_heap(wearer, base);
    }
    return actor_scene_heap(actor, base);
}

inline bool field_attachment(U model, U component, U assembly, U base) {
    const U actor = evaluated_actor(model, component, assembly);
    if (!actor) return false;
    const auto resident = resident_zero(base);
    const U table = resident.table ? resident.table : native_player_capture::actor_table(base);
    const auto actor_handle = value_at<uint32_t>(actor, 0x230);
    if (!table || actor == resident.actor || live_actor(table, actor_handle) != actor)
        return false;
    // Intro scenes can have live NPC equipment before the resident is instantiated.
    if (!resident.actor) return true;
    const U resident_component = value_at<U>(resident.actor, 0x60);
    if (!resident_component) return false;
    // Both records belong to the resident during a held-tool switch.
    const U held = value_at<U>(resident_component, held_tool_slot);
    if (held && (value_at<uint32_t>(held, 0x28) == actor_handle || value_at<uint32_t>(held, 0x48) == actor_handle))
        return false;
    return std::ranges::none_of(equipped_slots, [&](const auto& slot) {
        return equipment_handle(resident_component, slot.offset) == actor_handle;
    });
}

inline bool clothing_enabled() {
    static const bool clothing = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_CLOTHING");
        return value && std::string_view(value) == "1";
    }();
    return clothing && native_furniture_source::enabled();
}

inline bool streamed(const EquippedSlot& slot) {
    static const bool tools = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_HELD_TOOLS");
        return value && std::string_view(value) == "1";
    }();
    return slot.kind == AssetKind::held_tool ? tools && native_furniture_source::enabled() : clothing_enabled();
}

inline bool matches(std::string_view name, const EquippedSlot& slot) {
    return name.starts_with(slot.model_prefix) ||
           (slot.kind == AssetKind::held_tool && (name == "Main" || native_scene::authored_umbrella(name)));
}

struct EquipmentPose {
    U frame{};
    U model{}, type{};
    uint32_t item{};
    uint16_t count{};
    uint16_t held_variant{};
    Owner owner;
    std::array<Matrix, 46> world;
    bool operator==(const EquipmentPose&) const = default;
};

struct EquipmentLane {
    U conflict = UINT64_MAX;
    EquipmentPose pose{};
};

inline std::array<std::array<EquipmentLane, equipped_slots.size()>, 3> equipped_poses;

inline bool read_equipment_bones(EquipmentPose& pose, U model) {
    const U skeleton = value_at<U>(model, 0x110);
    pose.count = value_at<uint16_t>(skeleton, 0x50);
    if (!pose.count || pose.count > pose.world.size()) return false;
    std::array<std::array<float, 16>, 46> columns{};
    if (!read_metadata(columns.data(), value_at<U>(skeleton, 0x20), pose.count * sizeof(columns.front()))) return false;
    for (uint16_t bone = 0; bone < pose.count; ++bone) {
        const auto& source = columns[bone];
        if (source[3] != 0 || source[7] != 0 || source[11] != 0 || (source[15] != 0 && source[15] != 1)) return false;
        auto& matrix = pose.world[bone];
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 4; ++col)
                matrix[4 * row + col] = source[4 * col + row];
        if (!finite(matrix)) return false;
    }
    return true;
}

struct EquippedItem {
    U type;
    uint32_t id;
    uint16_t held_variant;
};

inline EquippedItem equipped_item(U base, const EquippedSlot& slot) {
    const auto [table, resident, handle] = resident_zero(base);
    const U component = value_at<U>(resident, 0x60);
    if (!component) return {};
    const U actor = live_actor(table, equipment_handle(component, slot.offset));
    std::array<uint32_t, 2> words{};
    if (!read_metadata(words.data(), value_at<U>(actor, 0x228), sizeof(words)) || !words[0] || words[0] > 0xffffu)
        return {};
    if (slot.kind == AssetKind::held_tool) return {0, words[0], static_cast<uint16_t>(words[1])};
    const U type = value_at<U>(actor) - base;
    return type == slot.primary_type || (slot.secondary_type && type == slot.secondary_type) ?
        EquippedItem{type, words[0], 0} : EquippedItem{};
}

inline void observe_streamed_equipment(U frame, U model, U base, std::string_view name, size_t index) {
    const auto& slot = equipped_slots[index];
    if (!streamed(slot) || !matches(name, slot)) return;
    const auto [type, item, held_variant] = equipped_item(base, slot);
    if (!item) return;
    const PartSpec spec{.name = name, .type = type, .slot = slot.offset, .item_id = item,
                        .held_variant = held_variant};
    const auto owner = owner_for(base, spec);
    EquipmentPose fresh{};
    fresh.frame = frame;
    fresh.model = model;
    fresh.type = type;
    fresh.item = item;
    fresh.held_variant = held_variant;
    fresh.owner = owner;
    if (!owner.assembly || select_model(owner.assembly, name, model) != model ||
        !read_equipment_bones(fresh, model)) return;
    if (native_capture::frame() != frame || owner_for(base, spec) != owner) return;
    std::lock_guard guard(poses_lock);
    auto& lane = equipped_poses[frame % equipped_poses.size()][index];
    if (lane.pose.frame > frame) return;
    if (lane.pose.frame == frame && lane.pose != fresh) {
        lane.conflict = frame;
        return;
    }
    lane.pose = fresh;
}

inline constexpr U paired_tool_type = 0x48bfea8, bobber_type = 0x48c1040, pellet_type = 0x48c1bf0;

struct ToolSubPose {
    EquipmentPose pose;
    U actor{};
    uint32_t handle{};
    bool operator==(const ToolSubPose&) const = default;
};

struct ToolSubLane {
    U conflict = UINT64_MAX;
    ToolSubPose object{};
};

inline std::array<std::array<ToolSubLane, 3>, 3> held_tool_subs;

inline PartSpec held_tool_spec(std::string_view name, uint32_t item, uint16_t variant) {
    return {.name = name, .slot = held_tool_slot, .item_id = item, .held_variant = variant};
}

inline std::optional<size_t> tool_sub_slot(const Owner& owner, const PartSpec& spec, U actor, U type,
                                         uint32_t handle, U base) {
    if (type == paired_tool_type) {
        // The other hand's tool belongs to the resident and carries the same item as Main.
        std::array<uint32_t, 2> words{};
        if (actor == owner.actor || value_at<U>(owner.actor) != base + type ||
            value_at<uint32_t>(actor, 0x234) != owner.resident_handle ||
            !read_metadata(words.data(), value_at<U>(actor, 0x228), sizeof(words)) ||
            words[0] != spec.item_id || static_cast<uint16_t>(words[1]) != spec.held_variant) return {};
        return 0;
    }
    if (value_at<uint32_t>(actor, 0x234) != owner.actor_handle) return {};
    // The rod owns one bobber. The slingshot owns a pool of three pellets.
    std::array<uint32_t, 3> children{};
    const size_t child_count = type == pellet_type ? children.size() : 1;
    if (!read_metadata(children.data(), owner.actor + 0x3a4, child_count * sizeof(children.front()))) return {};
    const auto list = std::span(children).first(child_count);
    const auto slot = std::ranges::find(list, handle);
    if (slot == list.end()) return {};
    return static_cast<size_t>(slot - list.begin());
}

inline void observe_tool_sub(U frame, U model, U component, U assembly, U base) {
    if (!streamed(equipped_slots.front())) return;
    const U child = evaluated_actor(model, component, assembly);
    const U type = value_at<U>(child) - base;
    if (type != paired_tool_type && type != bobber_type && type != pellet_type) return;
    const auto held = equipped_item(base, equipped_slots.front());
    if (!held.id) return;
    const auto spec = held_tool_spec("Main", held.id, held.held_variant);
    const auto owner = owner_for(base, spec);
    if (!owner.actor) return;
    const U table = native_player_capture::actor_table(base);
    const auto handle = value_at<uint32_t>(child, 0x230);
    if (!table || live_actor(table, handle) != child) return;
    const U main = select_model(owner.assembly, "Main");
    const U main_resource = value_at<U>(main, 0xd8);
    // These archives place the Main and Sub FMDL records next to each other.
    if (!main_resource || value_at<U>(model, 0xd8) != main_resource + 0x78) return;
    const auto slot = tool_sub_slot(owner, spec, child, type, handle, base);
    if (!slot) return;

    ToolSubPose fresh{};
    fresh.actor = child;
    fresh.handle = handle;
    fresh.pose.frame = frame;
    fresh.pose.model = model;
    fresh.pose.type = type;
    fresh.pose.item = held.id;
    fresh.pose.held_variant = held.held_variant;
    fresh.pose.owner = owner;
    if (!read_equipment_bones(fresh.pose, model) || native_capture::frame() != frame || owner_for(base, spec) != owner)
        return;
    std::lock_guard guard(poses_lock);
    auto& lane = held_tool_subs[frame % held_tool_subs.size()][*slot];
    if (lane.object.pose.frame > frame) return;
    if (lane.object.pose.frame == frame && lane.object != fresh) {
        lane.conflict = frame;
        return;
    }
    lane.object = fresh;
}

inline void observe_clothing_root(U frame, U assembly, U base, U type) {
    for (size_t index = 1; index < equipped_slots.size(); ++index) {
        const auto& slot = equipped_slots[index];
        if (!slot.rigid_root || !streamed(slot) || type != slot.primary_type) continue;
        const auto count = value_at<int32_t>(assembly, 0x30);
        const auto entries = value_at<U>(assembly, 0x38);
        if (!entries || count < 1 || count > 32) return;
        for (int32_t part = 0; part < count; ++part) {
            const U model = value_at<U>(value_at<U>(entries, 8 * part));
            const auto name = model_name(model);
            if (matches(name.view(), slot)) observe_streamed_equipment(frame, model, base, name.view(), index);
        }
    }
}

inline bool material_vector(U material, U header, U index, std::array<float, 4>& value) {
    const U parameter = value_at<U>(header, 0x50) + index * 32;
    if (value_at<uint8_t>(parameter, 16) != 0x0f || value_at<uint8_t>(parameter, 17) != sizeof(value)) return false;
    const U data = value_at<U>(material, 0x48);
    return data && read_metadata(value.data(), data + value_at<uint16_t>(parameter, 18), sizeof(value));
}

inline std::optional<std::array<float, 4>> named_material_vector(U material, U header, std::string_view parameter) {
    const U dictionary = value_at<U>(header, 0x58);
    const auto parameters = value_at<uint32_t>(dictionary, 4);
    if (!parameters || parameters > 256) return {};
    for (uint32_t index = 0; index < parameters; ++index) {
        std::array<char, 32> label{};
        if (!native_face_binding_probe::name(label, value_at<U>(dictionary, 32 + 16 * index)) ||
            std::string_view(label.data()) != parameter) continue;
        std::array<float, 4> value{};
        if (!material_vector(material, header, index, value)) return {};
        return value;
    }
    return {};
}

inline std::optional<std::array<float, 4>> headwear_color(U model) {
    const U materials = value_at<U>(model, 0x120);
    const auto count = value_at<uint16_t>(value_at<U>(model, 0xd8), 108);
    if (!materials || count > 32) return {};
    std::optional<std::array<float, 4>> result;
    for (uint16_t i = 0; i < count; ++i) {
        const U material = materials + 0x80 * i;
        U header = 0;
        std::array<char, 32> label{};
        if (!native_face_binding_probe::header_name(label, material, header)) continue;
        const std::string_view name(label.data());
        if (name != "mCapHair" && name != "mCap1") continue;
        const auto color = named_material_vector(material, header, "const_color0");
        if (!color || (*color)[3] != 1 || (result && *result != *color) ||
            !std::ranges::all_of(*color, [](float value) { return value >= 0 && value <= 1; })) return {};
        result = *color;
    }
    return result;
}

inline std::optional<uint32_t> held_tool_reference(const EquipmentPose& pose, std::string_view name,
                                                   bool* visible = nullptr) {
    const U resource = value_at<U>(pose.model, 0xd8);
    const auto shapes = value_at<uint16_t>(resource, 106);
    if (!shapes || shapes > 16) return {};
    const auto visibility = native_models::read_visibility(pose.model, resource, shapes);
    if (!visibility) return {};
    auto mask = static_cast<uint16_t>(visibility->shapes.front());
    if (visible) {
        *visible = mask != 0;
        // Single-section secondary models can be loaded while hidden.
        if (!mask && shapes == 1) mask = 1;
    }
    if (!mask) return {};
    uint32_t expected = 0;
    const auto remakes = native_furniture_source::active_remakes(pose.model, resource, &expected);
    if (((expected & 1) && !remakes[0]) || ((expected & 2) && !remakes[1])) return {};
    return native_furniture_source::held_tool_reference(name, pose.item, pose.count, mask, remakes);
}

inline bool append_equipment_instance(const EquipmentPose& pose, uint32_t mesh,
                                      std::vector<NativeSceneLiveInstance>& instances,
                                      std::vector<uint32_t>& palette_offsets, std::vector<NativeSceneLiveBone>& bones) {
    if (instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES || pose.count > UINT32_MAX - bones.size()) return false;
    NativeSceneLiveInstance instance{mesh, {1, 1, 1, 1}, {}};
    std::ranges::copy(identity, instance.model);
    instances.push_back(instance);
    palette_offsets.push_back(static_cast<uint32_t>(bones.size()));
    for (size_t i = 0; i < pose.count; ++i)
        std::ranges::copy(pose.world[i], bones.emplace_back().model);
    return true;
}

inline void append_tool_subs(U frame, U base, const std::array<ToolSubLane, 3>& lanes,
                             std::vector<NativeSceneLiveInstance>& instances, std::vector<uint32_t>& palette_offsets,
                             std::vector<NativeSceneLiveBone>& bones) {
    const U table = native_player_capture::actor_table(base);
    if (!table) return;
    for (size_t slot = 0; slot < lanes.size(); ++slot) {
        const auto& [conflict, object] = lanes[slot];
        const auto& [pose, actor, handle] = object;
        if (pose.frame != frame || conflict == frame || !pose.item) continue;
        const auto spec = held_tool_spec("Main", pose.item, pose.held_variant);
        if (owner_for(base, spec) != pose.owner || live_actor(table, handle) != actor ||
            value_at<U>(actor) != base + pose.type || tool_sub_slot(pose.owner, spec, actor, pose.type, handle, base) != slot)
            continue;
        // Register the second hand's tool and pooled projectiles before they become visible.
        bool visible = false;
        const auto reference = held_tool_reference(pose, "Sub", &visible);
        if (!reference || !visible || (pose.type == pellet_type && value_at<uint8_t>(actor, 0x28c) != 1)) continue;
        append_equipment_instance(pose, *reference, instances, palette_offsets, bones);
    }
}

inline void append_equipment(U frame, U base, std::vector<NativeSceneLiveInstance>& instances,
                             std::vector<uint32_t>& palette_offsets, std::vector<NativeSceneLiveBone>& bones) {
    std::array<EquipmentLane, equipped_slots.size()> lanes;
    std::array<ToolSubLane, 3> sub_lanes;
    {
        std::lock_guard guard(poses_lock);
        lanes = equipped_poses[frame % equipped_poses.size()];
        sub_lanes = held_tool_subs[frame % held_tool_subs.size()];
    }
    for (size_t index = 0; index < equipped_slots.size(); ++index) {
        const auto& slot = equipped_slots[index];
        const auto& [conflict, pose] = lanes[index];
        if (pose.frame != frame || conflict == frame || !streamed(slot) ||
            instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) continue;
        const auto name = model_name(pose.model);
        const PartSpec spec{.name = name.view(), .type = pose.type, .slot = slot.offset, .item_id = pose.item,
                            .held_variant = pose.held_variant};
        if (owner_for(base, spec) != pose.owner || select_model(pose.owner.assembly, name.view(), pose.model) != pose.model)
            continue;
        const auto color = slot.category == "cap" ? headwear_color(pose.model) : std::nullopt;
        std::optional<uint32_t> reference;
        if (name.view() == native_scene::asset_channel::custom_shirt) {
            const auto active = native_furniture_source::active_shirt_design(pose.model, value_at<U>(pose.model, 0xd8));
            reference = native_design_source::shirt_reference(active, pose.item, pose.count);
        } else if (slot.kind == AssetKind::held_tool) {
            reference = held_tool_reference(pose, name.view());
        } else {
            reference = native_furniture_source::equipped_reference(slot.kind, slot.category, name.view(), pose.item, pose.count, color);
        }
        if (!reference || !append_equipment_instance(pose, *reference, instances, palette_offsets, bones)) continue;
        static const bool trace = std::getenv("NX_NATIVE_SCENE_TOOL_STREAM_TRACE") != nullptr;
        if (trace && slot.kind == AssetKind::held_tool) {
            const auto& root = pose.world[0];
            const auto& tip = pose.world[pose.count - 1];
            std::fprintf(stderr, "live tool pose %llu %u %u %.4f %.4f %.4f %.4f %.4f %.4f\n",
                         static_cast<unsigned long long>(frame), pose.item, pose.count,
                         root[3], root[7], root[11], tip[3], tip[7], tip[11]);
        }
    }
    append_tool_subs(frame, base, sub_lanes, instances, palette_offsets, bones);
}

inline void append_socks(U frame, U base, const Pose& body, uint8_t skin,
                         const NativeSceneLiveInstance& instance, uint32_t palette,
                         std::vector<NativeSceneLiveInstance>& instances, std::vector<uint32_t>& offsets,
                         const native_player_capture::Resident* subject = nullptr) {
    constexpr U slot = 0xbdf8, actor_type = 0x4984f58;
    if (!clothing_enabled() || palette == rigid || instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES ||
        !value_at<U>(body.owner.component, slot)) return;
    const auto [table, resident, handle] = subject ? *subject : resident_zero(base);
    if (resident != body.owner.resident || handle != body.owner.resident_handle) return;
    const auto equipped_handle = [&] {
        return subject ? snapshot_equipment_handle(body.owner.component, slot) : equipment_handle(body.owner.component, slot);
    };
    const uint32_t equipped = equipped_handle();
    uint32_t item = 0;
    if (equipped) {
        const U actor = subject ? snapshot_actor(table, equipped) : live_actor(table, equipped);
        if (!actor || value_at<U>(actor) != base + actor_type ||
            !read_metadata(&item, value_at<U>(actor, 0x228), sizeof(item)) || item > 0xffffu) return;
        if (item == 0xfffeu) item = 0;
        if (item >= 0xfffdu) return;
    }
    if (equipped_handle() != equipped || native_capture::frame() != frame) return;
    const auto reference = native_furniture_source::socks_reference(static_cast<uint16_t>(item), skin);
    if (!reference) return;
    auto part = instance;
    part.mesh = *reference;
    instances.push_back(part);
    offsets.push_back(palette);
}

struct HairPose {
    EquipmentPose equipment;
    std::array<float, 4> color{};
    std::optional<std::array<std::array<float, 4>, 2>> scalp_colors;
    uint32_t coverage{};
    bool operator==(const HairPose&) const = default;
};

struct HairFrame {
    U conflict = UINT64_MAX;
    HairPose pose{};
};

inline std::array<HairFrame, 3> hair_frames;

inline bool hair_parameter(U model, U selector, std::string_view material_name, std::string_view expected,
                           std::array<float, 4>& result) {
    using native_face_binding_probe::header_name;
    using native_face_binding_probe::name;
    const auto material_index = uint16_t(selector >> 16), parameter_index = uint16_t(selector >> 32);
    if (material_index >= value_at<uint16_t>(value_at<U>(model, 0xd8), 108)) return false;
    const U material = value_at<U>(model, 0x120) + U(material_index) * 0x80;
    U header = 0;
    std::array<char, 32> label{};
    if (!header_name(label, material, header) || std::string_view(label.data()) != material_name) return false;
    const U dictionary = value_at<U>(header, 0x58);
    if (parameter_index >= value_at<uint32_t>(dictionary, 4) ||
        !name(label, value_at<U>(dictionary, 32 + U(parameter_index) * 16)) ||
        std::string_view(label.data()) != expected) return false;
    return material_vector(material, header, parameter_index, result);
}

inline bool valid_hair_color(const std::array<float, 4>& color) {
    return color[3] == 1 && std::ranges::all_of(color, [](float value) { return value >= 0 && value <= 1; });
}

inline std::optional<uint32_t> hair_coverage(U model, U selector, std::string_view material) {
    std::array<float, 4> mask{};
    if (!hair_parameter(model, selector, material, "material_normal_scale_mask", mask)) return {};
    uint32_t bits = 0;
    for (size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] != 0 && mask[i] != 1) return {};
        if (mask[i] == 1) bits |= 1u << i;
    }
    return bits;
}

inline std::optional<HairPose> read_hair_pose(U frame, const Owner& owner) {
    const auto component = owner.component;
    const auto assembly = owner.assembly;
    const U slots = value_at<U>(component, 0x1180);
    if (!slots) return {};
    const U color = value_at<U>(slots), scalp = value_at<U>(slots, 2 * sizeof(U));
    const auto hair_leaf = static_cast<uint16_t>(color), scalp_leaf = static_cast<uint16_t>(scalp);
    const auto count = value_at<int32_t>(assembly, 0x30);
    const auto leaf = hair_leaf < count ? hair_leaf : scalp_leaf;
    if (count <= leaf || count > 32) return {};
    const U model = value_at<U>(value_at<U>(value_at<U>(assembly, 0x38), U(leaf) * sizeof(U)));
    const auto model_label = model_name(model);
    if (!model_label.view().starts_with("PlayerHair")) return {};
    HairPose fresh;
    fresh.equipment.frame = frame;
    fresh.equipment.model = model;
    fresh.equipment.owner = owner;
    if (hair_leaf == leaf && hair_parameter(model, color, "mHair", "const_color0", fresh.color)) {
        const U selector = value_at<U>(slots, 5 * sizeof(U));
        const auto coverage = hair_coverage(model, selector, "mHair");
        if (static_cast<uint16_t>(selector) != leaf || !valid_hair_color(fresh.color) || !coverage) return {};
        fresh.coverage = *coverage;
    }
    std::array<std::array<float, 4>, 2> scalp_colors{};
    if (scalp_leaf == leaf && hair_parameter(model, scalp, "mHairSkin", "const_color0", scalp_colors[0])) {
        const U secondary = value_at<U>(slots, 4 * sizeof(U)), selector = value_at<U>(slots, 6 * sizeof(U));
        const auto coverage = hair_coverage(model, selector, "mHairSkin");
        if (static_cast<uint16_t>(secondary) != leaf || static_cast<uint16_t>(selector) != leaf || !coverage ||
            !hair_parameter(model, secondary, "mHairSkin", "const_color2", scalp_colors[1]) ||
            !std::ranges::all_of(scalp_colors, valid_hair_color)) return {};
        fresh.scalp_colors = scalp_colors;
        fresh.coverage |= *coverage << 4;
    }
    if (!fresh.coverage || !read_equipment_bones(fresh.equipment, model)) return {};
    return fresh;
}

inline void observe_hair_root(U frame, U component, U body, U assembly, U base) {
    if (!clothing_enabled()) return;
    const auto [table, resident, handle] = resident_zero(base);
    const U player = value_at<U>(resident, 0x60);
    if (!player) return;
    const auto equipped = equipment_handle(player, hair_slot);
    const U actor = live_actor(table, equipped);
    if (!actor || value_at<U>(actor, 0x60) != component || value_at<U>(actor, 0x68) != body ||
        value_at<U>(component, 0x1150) != assembly) return;
    const auto fresh = read_hair_pose(frame, {resident, actor, component, body, assembly, handle, equipped});
    if (!fresh || native_capture::frame() != frame || equipment_handle(player, hair_slot) != equipped) return;
    std::lock_guard guard(poses_lock);
    auto& lane = hair_frames[frame % hair_frames.size()];
    if (lane.pose.equipment.frame > frame) return;
    if (lane.pose.equipment.frame == frame && lane.pose != *fresh) {
        lane.conflict = frame;
        return;
    }
    lane.pose = *fresh;
}

inline void append_hair(U frame, U base, const Owner& resident, std::vector<NativeSceneLiveInstance>& instances,
                        std::vector<uint32_t>& offsets, std::vector<NativeSceneLiveBone>& bones) {
    if (!clothing_enabled() || instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) return;
    HairFrame lane;
    {
        std::lock_guard guard(poses_lock);
        lane = hair_frames[frame % hair_frames.size()];
    }
    const auto& [pose, color, scalp_colors, coverage] = lane.pose;
    if (pose.frame != frame || lane.conflict == frame || !coverage || pose.count > UINT32_MAX - bones.size() ||
        pose.owner.resident != resident.resident || pose.owner.resident_handle != resident.resident_handle) return;
    const auto [table, current, handle] = resident_zero(base);
    if (current != resident.resident || handle != resident.resident_handle ||
        equipment_handle(resident.component, hair_slot) != pose.owner.actor_handle ||
        live_actor(table, pose.owner.actor_handle) != pose.owner.actor) return;
    const auto name = model_name(pose.model);
    if (select_model(pose.owner.assembly, name.view()) != pose.model) return;
    const auto reference = native_furniture_source::hair_reference(name.view(), pose.count, coverage, color, scalp_colors);
    if (!reference) return;
    NativeSceneLiveInstance instance{*reference, {1, 1, 1, 1}, {}};
    std::ranges::copy(identity, instance.model);
    instances.push_back(instance);
    offsets.push_back(static_cast<uint32_t>(bones.size()));
    for (size_t bone = 0; bone < pose.count; ++bone)
        std::ranges::copy(pose.world[bone], bones.emplace_back().model);
}
#endif

inline void observe_equipment(U model, U base, U component = 0, U assembly = 0) {
    if (!enabled() || !model) return;
    const U frame = native_capture::frame();
    if (!native_capture::live::frame_window().contains(frame)) return;
    const auto name = model_name(model);
    if (!name.size) return;
#ifdef NX_LIVE_EQUIPMENT_ASSETS
    if (name.view() == "Sub") observe_tool_sub(frame, model, component, assembly, base);
    for (size_t index = 0; index < equipped_slots.size(); ++index)
        if (!equipped_slots[index].rigid_root)
            observe_streamed_equipment(frame, model, base, name.view(), index);
#endif
    for (uint32_t part = 1; part < part_count; ++part) {
        const auto& spec = actor_parts[part];
        if ((spec.bind.empty() && spec.evaluated_rigid_bone < 0) || name.view() != spec.name) continue;
        const auto owner = owner_for(base, spec);
        if (owner.assembly && select_model(owner.assembly, spec.name, model) == model) {
            observe(frame, part, owner, model, base);
            return;
        }
    }
}

#if defined(NX_LIVE_EQUIPMENT_ASSETS) && defined(NX_PLAYER_CATALOG_STREAM_FACES)
inline std::optional<std::array<float, 4>> face_color(U model, uint32_t index, std::string_view expected,
                                                       std::string_view parameter = "const_color0") {
    const U table = value_at<U>(model, 0x120);
    if (!table) return {};
    const U material = table + 0x80 * index;
    U header = 0;
    std::array<char, 32> label{};
    if (!native_face_binding_probe::header_name(label, material, header) || label.data() != expected) return {};
    const auto color = named_material_vector(material, header, parameter);
    return color && valid_hair_color(*color) ? color : std::nullopt;
}

inline void append_face_details(const Pose& body, uint32_t palette,
                                std::vector<NativeSceneLiveInstance>& instances, std::vector<uint32_t>& offsets) {
    const U resource = value_at<U>(body.model, 0xd8);
    const auto visible = native_models::read_visibility(body.model, resource, 11);
    if (!visible || palette == rigid) return;
    const auto append = [&](uint32_t reference, const Matrix& matrix, uint32_t offset) {
        if (instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) return;
        NativeSceneLiveInstance instance{reference, {1, 1, 1, 1}, {}};
        std::ranges::copy(matrix, instance.model);
        instances.push_back(instance);
        offsets.push_back(offset);
    };
    if (visible->visible(5)) {
        const auto texture = native_furniture_source::active_design(body.model, resource, 4, "mPaint", "mPaint_Alb");
        if (const auto reference = native_design_source::face_paint_reference(texture))
            append(*reference, body.face_transform, rigid);
    }
    if (visible->visible(0)) {
        uint8_t selector{};
        const auto skin = face_color(body.model, 0, "mCheek");
        const auto cheek = face_color(body.model, 0, "mCheek", "const_color2");
        // The game's cheek setter stores the row used by CharaMakeCheekTypeParam.
        if (skin && cheek && read_metadata(&selector, body.owner.component + 0xc1ae, 1) && selector <= 2) {
            if (const auto reference = native_furniture_source::resident_detail_reference(
                    "Body__mCheek", *skin, &*cheek, selector))
                append(*reference, identity, palette);
        }
    }
    constexpr std::array<std::string_view, 5> shapes{
        "EarL__mSkin", "EarR__mSkin", "Nose00__mNose", "Nose01__mNose", "Nose02__mNose"};
    const auto skin = face_color(body.model, 5, "mSkin");
    const auto nose = face_color(body.model, 3, "mNose");
    for (uint16_t i = 0; i < shapes.size(); ++i) {
        if (!visible->visible(6 + i)) continue;
        const auto& color = i < 2 ? skin : nose;
        if (!color) continue;
        if (const auto reference = native_furniture_source::resident_detail_reference(shapes[i], *color))
            append(*reference, body.face_transform, rigid);
    }
}

inline void append_faces(const Pose& body, uint8_t skin, const NativeSceneLiveInstance& instance, uint32_t palette,
                         std::vector<NativeSceneLiveInstance>& instances, std::vector<uint32_t>& offsets,
                         std::optional<uint8_t> iris_selector = {}) {
    if (!native_furniture_source::enabled() || palette == rigid) return;
    if (!iris_selector) {
        const auto iris = native_iris_probe::current(body.owner.actor, body.owner.actor_handle, body.owner.component);
        if (iris.actor) iris_selector = iris.selector;
    }
    for (unsigned kind = 0; kind < 2 && instances.size() < NATIVE_SCENE_LIVE_MAX_INSTANCES; ++kind) {
        if (kind == 0 && !iris_selector) continue;
        const auto albedo = native_face_binding_probe::current(body.model, kind, true);
        const auto mix = native_face_mix_probe::current(body.model, kind, true);
        if (!albedo.material || albedo.material != mix.material) continue;
        const std::string_view material = kind ? "mMouth" : "mEye";
        const std::string_view color_label(albedo.name.data()), mix_label(mix.name.data());
        const auto color_prefix = std::string(material) + "_Alb.";
        const auto mix_prefix = std::string(material) + "_Mix.";
        if (!color_label.starts_with(color_prefix) || !mix_label.starts_with(mix_prefix)) continue;
        const auto suffix = color_label.substr(color_prefix.size());
        if (suffix.empty() || suffix.size() > 2 || suffix != mix_label.substr(mix_prefix.size()) ||
            !std::ranges::all_of(suffix, [](char n) { return n >= '0' && n <= '9'; })) continue;
        const auto normal = native_face_normal_probe::current(body.model, kind == 0);
        const uint64_t normal_digest = normal.material == albedo.material &&
            native_face_normal_probe::suffix(normal.name.data(), kind == 0) == suffix ? normal.digest : 0;
        const auto expression = std::string(material) + "_" + std::string(suffix);
        const auto selectors = static_cast<uint32_t>(skin) | ((kind ? 0u : iris_selector.value_or(0)) << 8);
        const auto reference = native_furniture_source::face_reference(expression, selectors, albedo.digest,
                                                                      mix.digest, normal_digest);
        if (!reference) continue;
        auto part = instance;
        part.mesh = *reference;
        instances.push_back(part);
        offsets.push_back(palette);
    }
    append_face_details(body, palette, instances, offsets);
}
#endif

inline bool append(U frame_id, U base, uint32_t first_actor_mesh,
                   std::vector<NativeSceneLiveInstance>& instances,
                   std::vector<uint32_t>& palette_offsets,
                   std::vector<NativeSceneLiveBone>& bones) {
    if (!enabled() || first_actor_mesh != actor_mesh_start || palette_offsets.size() != instances.size() ||
        instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES - part_count ||
        bones.size() > UINT32_MAX - palette_count) return false;
    FramePoses copied;
    {
        std::lock_guard lock(poses_lock);
        copied = poses[frame_id % poses.size()];
    }
    if (copied.frame != frame_id || !(copied.observed & 1u))
        return false;

    std::array<NativeSceneLiveInstance, part_count> prepared{};
    std::array<uint32_t, part_count> offsets{};
    std::array<NativeSceneLiveBone, palette_count> palette{};
    size_t count = 0, next = 0;
    for (uint32_t i = 0; i < part_count; ++i) {
        auto& pose = copied.parts[i];
        const auto& spec = actor_parts[i];
#ifdef NX_LIVE_EQUIPMENT_ASSETS
        if (std::ranges::any_of(equipped_slots, [&](const auto& slot) {
                return slot.offset == spec.slot && streamed(slot);
            })) continue;
#endif
        const auto owner = owner_for(base, spec);
        const U model = owner.assembly ? select_model(owner.assembly, spec.name) : 0;
        const uint32_t mask = 1u << i;
        // Catch presentations can evaluate the same owned model twice. Read its
        // final palette at publication when both evaluations belong to this model.
        const bool current = (copied.observed & mask) && !(copied.conflicting & mask) &&
                             owner == pose.owner && model == pose.model &&
                             (!(copied.reevaluated & mask) || copy_pose(pose, owner, model, spec));
        // Equipment changes can replace a catalogued part while the body stays live.
        if (spec.slot && !model) continue;
        if (spec.slot == held_tool_slot && !current) continue;
        if (!current || owner.resident != copied.parts[0].owner.resident ||
            owner.resident_handle != copied.parts[0].owner.resident_handle ||
            spec.bind.size() > palette.size() - next) return false;
        auto& instance = prepared[count];
        instance.mesh = first_actor_mesh + i;
        std::fill(std::begin(instance.rgba), std::end(instance.rgba), 1.f);
        const auto& transform = spec.bind.empty() ? pose.rigid_root : identity;
        std::copy(transform.begin(), transform.end(), instance.model);
        offsets[count++] = spec.bind.empty() ? rigid : static_cast<uint32_t>(bones.size() + next);
        for (size_t b = 0; b < spec.bind.size(); ++b, ++next)
            std::copy(pose.palette[b].begin(), pose.palette[b].end(), palette[next].model);
    }
#if defined(NX_PLAYER_CATALOG_SKIN_SELECTOR) || defined(NX_LIVE_EQUIPMENT_ASSETS)
    const auto resident = owner_for(base, actor_parts[0]);
    uint8_t selector = 0;
    const bool skin_current = resident == copied.parts[0].owner &&
                              read_metadata(&selector, resident.component + 0xc1b0, sizeof(selector));
#endif
#ifdef NX_PLAYER_CATALOG_SKIN_SELECTOR
    if (!skin_current || selector != NX_PLAYER_CATALOG_SKIN_SELECTOR) return false;
#endif
    if (native_capture::frame() != frame_id) return false;
    size_t first = 0;
#ifdef NX_PLAYER_CATALOG_STREAM_SKIN
    first = 1;
#ifdef NX_LIVE_EQUIPMENT_ASSETS
    if (skin_current) {
        if (const auto mesh = native_furniture_source::resident_skin_reference(selector)) {
            prepared[0].mesh = *mesh;
            first = 0;
        }
    }
#endif
#endif
    instances.reserve(instances.size() + count);
    palette_offsets.reserve(palette_offsets.size() + count);
    bones.reserve(bones.size() + next);
    instances.insert(instances.end(), prepared.begin() + first, prepared.begin() + count);
    palette_offsets.insert(palette_offsets.end(), offsets.begin() + first, offsets.begin() + count);
    bones.insert(bones.end(), palette.begin(), palette.begin() + next);
#ifdef NX_LIVE_EQUIPMENT_ASSETS
    append_equipment(frame_id, base, instances, palette_offsets, bones);
    if (skin_current)
        append_socks(frame_id, base, copied.parts[0], selector, prepared[0], offsets[0], instances, palette_offsets);
    append_hair(frame_id, base, copied.parts[0].owner, instances, palette_offsets, bones);
#ifdef NX_PLAYER_CATALOG_STREAM_FACES
    if (skin_current)
        append_faces(copied.parts[0], selector, prepared[0], offsets[0], instances, palette_offsets);
#endif
#endif
#ifdef NX_PLAYER_CATALOG_MOUTH_MESH
    const auto& body_pose = copied.parts[0];
#ifdef NX_PLAYER_CATALOG_EXPRESSION_FAMILIES
    const auto mouth_mesh = expression_mesh(body_pose.model, 1, mouth_variants, frame_id);
#else
    const auto mouth = native_face_binding_probe::current(body_pose.model, 1);
    const auto mouth_mesh = mouth.material && mouth.digest == NX_PLAYER_CATALOG_MOUTH_FINGERPRINT ?
        std::optional<uint32_t>{NX_PLAYER_CATALOG_MOUTH_MESH} : std::nullopt;
#endif
    uint8_t mouth_skin = 0;
    if (instances.size() < NATIVE_SCENE_LIVE_MAX_INSTANCES &&
        mouth_mesh &&
        read_metadata(&mouth_skin, body_pose.owner.component + 0xc1b0, sizeof(mouth_skin)) &&
        mouth_skin == NX_PLAYER_CATALOG_MOUTH_SKIN_SELECTOR &&
        native_capture::frame() == frame_id &&
        owner_for(base, actor_parts[0]) == body_pose.owner) {
        auto instance = prepared[0];
        instance.mesh = *mouth_mesh;
        instances.push_back(instance);
        palette_offsets.push_back(offsets[0]);
    }
#endif
#ifdef NX_PLAYER_CATALOG_EYE_MESH
    const auto& eye_pose = copied.parts[0];
#ifdef NX_PLAYER_CATALOG_EXPRESSION_FAMILIES
    const auto eye_mesh = expression_mesh(eye_pose.model, 0, eye_variants, frame_id);
#else
    const auto eye = native_face_binding_probe::current(eye_pose.model, 0);
    const auto eye_mix = native_face_mix_probe::current(eye_pose.model, 0);
    const auto eye_mesh = eye.material && eye.digest == NX_PLAYER_CATALOG_EYE_FINGERPRINT &&
                          eye_mix.material == eye.material && eye_mix.digest == NX_PLAYER_CATALOG_EYE_MIX_FINGERPRINT ?
        std::optional<uint32_t>{NX_PLAYER_CATALOG_EYE_MESH} : std::nullopt;
#endif
    const auto iris = native_iris_probe::current(eye_pose.owner.actor, eye_pose.owner.actor_handle,
                                               eye_pose.owner.component);
    constexpr std::array<float, 4> iris_rgba NX_PLAYER_CATALOG_EYE_IRIS_RGBA;
    uint8_t eye_skin = 0;
    if (instances.size() < NATIVE_SCENE_LIVE_MAX_INSTANCES &&
        eye_mesh &&
        iris.actor && iris.selector == NX_PLAYER_CATALOG_EYE_IRIS_SELECTOR && iris.rgba == iris_rgba &&
        read_metadata(&eye_skin, eye_pose.owner.component + 0xc1b0, sizeof(eye_skin)) &&
        eye_skin == NX_PLAYER_CATALOG_EYE_SKIN_SELECTOR && native_capture::frame() == frame_id &&
        owner_for(base, actor_parts[0]) == eye_pose.owner) {
        auto instance = prepared[0];
        instance.mesh = *eye_mesh;
        instances.push_back(instance);
        palette_offsets.push_back(offsets[0]);
    }
#endif
    return true;
}
}
