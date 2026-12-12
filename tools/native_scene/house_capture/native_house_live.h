#pragma once
#include "live_render.h"
#include "live_window.h"
#include "native_capture.h"
#include "surface_emission_motion.h"
#ifdef NX_LIVE_HOUSE_ASSETS
#include "native_models.h"
#endif

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <string_view>
#include <vector>

namespace native_house_live {
using native_capture::U;
using native_capture::read_metadata;
using Affine = std::array<float, 12>;
#include "live_house_catalog.h"
inline constexpr uint32_t door_bone_count = house_mesh_count > 2 ? house_mesh_count - 1 : 0;
static_assert(door_bone_count == 0 || door_bone_count == 2 || door_bone_count == 3);

inline constexpr U wall_type = 0x49a0bb8, roof_type = 0x49a0838, door_type = 0x499e4d0;

inline bool enabled() {
    static const bool value = [] {
        const auto* request = std::getenv("NX_NATIVE_SCENE_LIVE_HOUSE");
        return request && std::string_view(request) == "1";
    }();
    return value;
}

inline bool stream_house() {
#ifdef NX_LIVE_HOUSE_ASSETS
    static const bool requested = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_STREAM_HOUSE");
        return value && std::string_view(value) == "1" && native_furniture_source::enabled();
    }();
    return requested;
#else
    return false;
#endif
}

inline bool observing(U frame) {
    return enabled() && native_capture::live::frame_window().contains(frame);
}

template<class T>
inline T load(U source, U offset = 0) {
    T value{};
    return source && read_metadata(&value, source + offset, sizeof(value)) ? value : T{};
}

struct Owner {
    U actor = 0, component = 0, body = 0, assembly = 0;
    uint32_t handle = 0;
    bool operator==(const Owner&) const = default;
};

inline Owner current(U actor, U type, U base) {
    const auto handle = load<uint32_t>(actor, 0x230);
    const U registry = load<U>(load<U>(base, 0x4ab27c0));
    const U records = load<U>(registry, 0x1c0);
    const U table = load<U>(records, 8);
    if (!actor || !handle || !table || load<U>(table, 8 * (handle >> 20)) != actor ||
        load<U>(actor) != base + type) return {};
    uint32_t state = 0;
    if (!read_metadata(&state, actor + 0x248, sizeof(state)) || (state & 2)) return {};
    const U component = load<U>(actor, 0x60);
    const U body = load<U>(actor, 0x68);
    const U assembly = load<U>(component, 0x1150);
    if (!component || !body || !assembly || load<U>(component, 0x48) != actor ||
        load<U>(body, 0x48) != actor) return {};
    return {actor, component, body, assembly, handle};
}

inline std::optional<uint32_t> house_key(const Owner& owner) {
    uint32_t key{};
    if (!owner.actor || !read_metadata(&key, owner.actor + 0x280, sizeof(key)) || key == UINT32_MAX) return {};
    return key;
}

inline bool primary(const Owner& owner, U base) {
    const auto key = house_key(owner);
    uint32_t first{};
    return key && read_metadata(&first, base + 0x5536e10, sizeof(first)) && *key == first;
}

struct LeafName {
    std::array<char, 64> text{};
    uint16_t length{};
    std::string_view view() const { return {text.data(), length}; }
};

inline std::optional<LeafName> read_name(U address) {
    const auto length = load<uint16_t>(address);
    LeafName name{.length = length};
    if (!length || length >= name.text.size() ||
        !read_metadata(name.text.data(), address + 2, length + 1) || name.text[length]) return {};
    return name;
}

inline std::optional<LeafName> leaf_name(U model) {
    const U resource = load<U>(model, 0xd8);
    if (load<uint32_t>(resource) != 0x4c444d46u) return {};
    return read_name(load<U>(resource, 8));
}

inline U named_leaf(U assembly, std::string_view name, bool prefix = false) {
    const int32_t count = load<int32_t>(assembly, 0x30);
    const U entries = load<U>(assembly, 0x38);
    if (!entries || name.empty() || name.size() >= 63 || count < 1 || count > 32) return 0;
    U found = 0;
    for (int32_t i = 0; i < count; ++i) {
        const U model = load<U>(load<U>(entries, 8*i));
        const auto current = leaf_name(model);
        if (!current || !(prefix ? current->view().starts_with(name) : current->view() == name)) continue;
        if (found) return 0;
        found = model;
    }
    return found;
}

inline bool finite(const Affine& m) {
    return std::all_of(m.begin(), m.end(), [](float x) { return std::isfinite(x); });
}

inline Affine multiply(const Affine& parent, const Affine& child) {
    Affine result{};
    for (size_t row = 0; row < 3; ++row)
        for (size_t col = 0; col < 4; ++col) {
            double value = 0;
            for (size_t k = 0; k < 3; ++k)
                value += double(parent[4*row+k]) * child[4*k+col];
            result[4*row+col] = static_cast<float>(value + (col == 3 ? parent[4*row+3] : 0));
        }
    return result;
}

inline constexpr float tolerance = 0.00025f;
inline bool matches(const Affine& a, const Affine& b) {
    return std::equal(a.begin(), a.end(), b.begin(),
                      [](float x, float y) { return std::abs(x-y) <= tolerance; });
}

inline bool rigid_basis(const Affine& matrix) {
    const auto dot = [&](size_t a, size_t b) {
        return matrix[a] * matrix[b] + matrix[4+a] * matrix[4+b] + matrix[8+a] * matrix[8+b];
    };
    for (size_t col = 0; col < 3; ++col) {
        if (std::abs(dot(col, col) - 1) > tolerance) return false;
        for (size_t adjacent = 0; adjacent < col; ++adjacent)
            if (std::abs(dot(col, adjacent)) > tolerance) return false;
    }
    const float determinant = matrix[0] * (matrix[5] * matrix[10] - matrix[6] * matrix[9])
                            - matrix[1] * (matrix[4] * matrix[10] - matrix[6] * matrix[8])
                            + matrix[2] * (matrix[4] * matrix[9] - matrix[5] * matrix[8]);
    return std::abs(determinant - 1) <= tolerance;
}

struct Shell {
    Owner owner{};
    U leaf = 0;
    Affine world{};
    bool operator==(const Shell&) const = default;
};

struct Door {
    Owner owner{};
    U leaf = 0, skeleton = 0;
    std::array<Affine, 3> bones{};
    uint32_t bone_count{};
    bool operator==(const Door&) const = default;
};

inline constexpr size_t max_houses = 18;  // Eight player homes and ten villager homes.

struct HouseShell {
    uint32_t key{};
    Shell wall{}, roof{};
    bool conflict{};
    std::optional<std::array<float, 3>> door_socket;
};

struct Frame {
    U id = UINT64_MAX;
    Shell wall{}, roof{};
    Door door{};
    std::vector<HouseShell> observed_shells;
    std::vector<Door> observed_doors;
    bool shell_conflict = false, door_conflict = false;
};

inline std::mutex lock;
inline std::array<Frame, 3> frames;

inline Frame* slot_for(U id) {
    auto& slot = frames[id % frames.size()];
    if (slot.id != id) {
        if (slot.id != UINT64_MAX && slot.id > id) return nullptr;
        slot = Frame{id};
    }
    return &slot;
}

inline void observe_shell(U id, const Owner& owner, U base, U matrix, bool roof) {
    const bool streamed = stream_house();
    const auto key = house_key(owner);
    if (!key || (!streamed && !primary(owner, base))) return;
    const auto match = streamed ? (roof ? "HouseRoof" : "HouseWall") : (roof ? roof_name : wall_name);
    const auto leaf = named_leaf(owner.assembly, match, streamed);
    if (!leaf || !matrix) return;
    Shell observation{owner, leaf};
    if (!read_metadata(observation.world.data(), matrix, sizeof(Affine)) ||
        !finite(observation.world) || native_capture::frame() != id ||
        current(owner.actor, roof ? roof_type : wall_type, base) != owner) return;
    if (!streamed && !roof && (observation.world[3] != wall_x || observation.world[11] != wall_z)) return;
    std::lock_guard guard(lock);
    auto* slot = slot_for(id);
    if (!slot) return;
    if (streamed) {
        auto shell = std::ranges::find(slot->observed_shells, *key, &HouseShell::key);
        if (shell == slot->observed_shells.end()) {
            if (slot->observed_shells.size() >= max_houses) return;
            shell = slot->observed_shells.insert(shell, HouseShell{*key});
        }
        auto& previous = roof ? shell->roof : shell->wall;
        if (!previous.owner.actor) previous = observation;
        else shell->conflict |= previous != observation;
        return;
    }
    auto& previous = roof ? slot->roof : slot->wall;
    if (!previous.owner.actor) previous = observation;
    else slot->shell_conflict |= previous != observation;
}

inline void observe_wall(U body, U result, U base) {
    const U frame = native_capture::frame();
    if (!observing(frame) || !body) return;
    const U actor = load<U>(body, 0x48);
    if (!actor || load<U>(actor) != base + wall_type) return;
    const auto owner = current(actor, wall_type, base);
    if (owner.body == body) observe_shell(frame, owner, base, result, false);
}

inline void observe_roof(U component, U body, U assembly, U base) {
    const U frame = native_capture::frame();
    if (!observing(frame) || !component || !body || !assembly) return;
    const U actor = load<U>(component, 0x48);
    if (!actor || load<U>(actor) != base + roof_type) return;
    const auto owner = current(actor, roof_type, base);
    if (owner.component == component && owner.body == body && owner.assembly == assembly)
        observe_shell(frame, owner, base, assembly + 0x238, true);
}

struct DoorScopeState {
    Owner owner{};
    U base = 0, frame = 0;
};
inline thread_local DoorScopeState active_door;
struct DoorScope {
    DoorScopeState previous = active_door;
    DoorScope(U component, U body, U base) {
        active_door = {};
        const U frame = native_capture::frame();
        if (!observing(frame) || (!stream_house() && door_name.empty()) || !component || !body) return;
        const U actor = load<U>(component, 0x48);
        if (!actor || load<U>(actor) != base + door_type) return;
        const auto owner = current(actor, door_type, base);
        if (owner.component == component && owner.body == body)
            active_door = {owner, base, frame};
    }
    ~DoorScope() { active_door = previous; }
};

inline void observe_door(U model) {
    const auto [owner, base, id] = active_door;
    const bool streamed = stream_house();
    if ((!streamed && !door_bone_count) || !owner.actor || !model || native_capture::frame() != id ||
        named_leaf(owner.assembly, streamed ? "HouseDoor" : door_name, streamed) != model) return;
    const U skeleton = load<U>(model, 0x110);
    const U address = load<U>(skeleton, 0x20);
    const uint32_t count = load<uint16_t>(skeleton, 0x50);
    std::array<std::array<float, 16>, 3> source{};
    if ((streamed ? count < 2 || count > 3 : count != door_bone_count) ||
        !read_metadata(source.data(), address, count * sizeof(source[0]))) return;
    Door observation{owner, model, skeleton, {}, count};
    for (size_t i = 0; i < count; ++i) {
        const auto& m = source[i];
        if (m[3] != 0 || m[7] != 0 || m[11] != 0 || (m[15] != 0 && m[15] != 1)) return;
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 4; ++col)
                observation.bones[i][4*row+col] = m[4*col+row];
        if (!finite(observation.bones[i])) return;
    }
    const auto& root = observation.bones[0];
    if ((!streamed && (std::abs(root[3] - (wall_x + closed_socket[3])) > tolerance ||
                       std::abs(root[11] - (wall_z + closed_socket[11])) > tolerance)) ||
        native_capture::frame() != id || current(owner.actor, door_type, base) != owner) return;
    std::lock_guard guard(lock);
    auto* slot = slot_for(id);
    if (!slot) return;
    if (streamed) {
        if (slot->observed_doors.size() < max_houses &&
            std::ranges::find(slot->observed_doors, observation) == slot->observed_doors.end())
            slot->observed_doors.push_back(observation);
        return;
    }
    if (!slot->door.owner.actor) slot->door = observation;
    else slot->door_conflict |= slot->door != observation;
}

inline bool valid_shell(const Shell& shell, bool roof, U base, bool streamed) {
    const auto match = streamed ? (roof ? "HouseRoof" : "HouseWall") : (roof ? roof_name : wall_name);
    return shell.owner.actor && current(shell.owner.actor, roof ? roof_type : wall_type, base) == shell.owner &&
           (streamed || primary(shell.owner, base)) && named_leaf(shell.owner.assembly, match, streamed) == shell.leaf;
}

enum class PublishedHouse { none, shell, closed, articulated, streamed };

inline PublishedHouse door_pose(const Frame& frame, U base) {
    const auto& door = frame.door;
    if (!door_bone_count || frame.door_conflict || !door.owner.actor ||
        current(door.owner.actor, door_type, base) != door.owner ||
        named_leaf(door.owner.assembly, door_name) != door.leaf ||
        load<U>(door.leaf, 0x110) != door.skeleton) return PublishedHouse::shell;
    const auto root = multiply(frame.wall.world, closed_socket);
    if (!matches(door.bones[0], root) || !rigid_basis(door.bones[1]) ||
        (door_bone_count == 3 && !rigid_basis(door.bones[2])))
        return PublishedHouse::shell;
    const auto hinge = multiply(root, closed_door);
    if (matches(door.bones[1], hinge) &&
        (door_bone_count == 2 || matches(door.bones[2], multiply(hinge, closed_knob))))
        return PublishedHouse::closed;
    return PublishedHouse::articulated;
}

#ifdef NX_LIVE_HOUSE_ASSETS
struct HouseEmission {
    uint32_t material;
    float intensity;
};

inline std::optional<HouseEmission> read_material_emission(U model, std::string_view material_name) {
    const U resource = load<U>(model, 0xd8);
    const U materials = load<U>(model, 0x120);
    const auto count = load<uint16_t>(resource, 108);
    if (!materials || !count || count > 96) return {};
    for (uint32_t i = 0; i < count; ++i) {
        const U instance = materials + 0x80 * i;
        const U material = load<U>(instance);
        if (load<uint32_t>(material) != 0x54414d46u) continue;  // FMAT.
        const auto name = read_name(load<U>(material, 8));
        if (!name || name->view() != material_name) continue;
        const U records = load<U>(material, 0x50);
        const U values = load<U>(instance, 0x48);
        if (!records || !values || load<uint16_t>(material, 158) <= 13) return {};
        const U parameter = records + 13 * 32;
        const auto member = read_name(load<U>(parameter, 8));
        const auto offset = load<uint16_t>(parameter, 18);
        float gain{};
        if (!member || member->view() != "material_emission_intensity" || load<uint8_t>(parameter, 16) != 12 ||
            load<uint8_t>(parameter, 17) != sizeof(gain) || offset != 52 ||
            !read_metadata(&gain, values + offset, sizeof(gain)) || !std::isfinite(gain) || gain < 0.f) return {};
        return HouseEmission{i, gain};
    }
    return {};
}

inline void append_material_emission(U model, uint32_t instance, const HouseEmission& emission,
                                     std::vector<native_scene::SurfaceEmissionMotion>& motion) {
    const U resource = load<U>(model, 0xd8);
    const U shapes = load<U>(resource, 40);
    const auto count = load<uint16_t>(resource, 106);
    if (!shapes || !count || count > 256) return;
    for (uint16_t shape = 0; shape < count && motion.size() < native_scene::max_surface_emission_motion; ++shape) {
        const U record = shapes + 96 * shape;
        if (load<uint32_t>(record) == 0x50485346u && load<uint16_t>(record, 82) == emission.material)  // FSHP.
            motion.push_back({instance, shape, {1, 1, 0, 0}, emission.intensity});
    }
}

inline bool snow_visible(U model) {
    const U resource = load<U>(model, 0xd8);
    const U shapes = load<U>(resource, 40);
    const U materials = load<U>(resource, 56);
    const uint16_t shape_count = load<uint16_t>(resource, 106);
    const uint16_t material_count = load<uint16_t>(resource, 108);
    if (!shapes || !materials || !material_count) return false;
    const auto visible = native_models::read_visibility(model, resource, shape_count);
    if (!visible) return false;
    for (uint16_t i = 0; i < shape_count; ++i) {
        if (!visible->visible(i)) continue;
        const U shape = shapes + 96 * i;
        if (load<uint32_t>(shape) != 0x50485346u) continue;  // FSHP.
        const auto index = load<uint16_t>(shape, 82);
        if (index >= material_count) continue;
        const U material = materials + 168 * index;
        if (load<uint32_t>(material) != 0x54414d46u) continue;  // FMAT.
        const auto name = read_name(load<U>(material, 8));
        if (name && name->view() == "mWinterSnow") return true;
    }
    return false;
}

struct CurtainPose {
    std::array<NativeSceneLiveBone, native_scene::asset_channel::max_house_curtain_bones> bones;
    uint32_t count;
};

inline std::optional<CurtainPose> read_curtain_pose(const Shell& wall) {
    const U resource = load<U>(wall.leaf, 0xd8);
    const U authored = load<U>(resource, 24);
    const U skeleton = load<U>(wall.leaf, 0x110);
    const auto count = load<uint16_t>(skeleton, 0x50);
    if (count < 4 || count > native_scene::asset_channel::max_house_curtain_bones ||
        load<uint32_t>(authored) != 0x4c4b5346u || load<uint16_t>(authored, 56) != count) return {};  // FSKL.
    const U labels = load<U>(authored, 16);
    const auto root = read_name(load<U>(labels));
    if (!root || root->view() != "Root") return {};
    uint16_t curtain_bones = 0;
    for (uint16_t i = 1; i < count; ++i) {
        const auto name = read_name(load<U>(labels, 96 * i));
        if (name && name->view().starts_with("Curtain")) ++curtain_bones;
    }
    if (curtain_bones < 2) return {};

    std::array<std::array<float, 16>, native_scene::asset_channel::max_house_curtain_bones> source{};
    const U address = load<U>(skeleton, 0x20);
    if (!address || !read_metadata(source.data(), address, count * sizeof(source[0]))) return {};
    CurtainPose pose{{}, count};
    for (size_t i = 0; i < count; ++i) {
        const auto& m = source[i];
        if (!std::ranges::all_of(m, [](float value) { return std::isfinite(value); }) ||
            m[3] != 0 || m[7] != 0 || m[11] != 0 || (m[15] != 0 && m[15] != 1)) return {};
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 4; ++col)
                pose.bones[i].model[4 * row + col] = m[4 * col + row];
    }
    Affine world{};
    std::ranges::copy(pose.bones.front().model, world.begin());
    if (!matches(world, wall.world) || load<U>(wall.leaf, 0x110) != skeleton) return {};
    return pose;
}

inline std::optional<std::array<float, 3>> read_door_socket(const Shell& wall) {
    const U resource = load<U>(wall.leaf, 0xd8);
    const U skeleton = load<U>(resource, 24);
    const U bones = load<U>(skeleton, 16);
    const auto count = load<uint16_t>(skeleton, 56);
    if (load<uint32_t>(skeleton) != 0x4c4b5346u || !bones || !count || count > 64) return {};  // FSKL.
    const auto root = read_name(load<U>(bones));
    if (!root || root->view() != "Root" || load<uint16_t>(bones, 42) != UINT16_MAX ||
        load<std::array<float, 3>>(bones, 56) != std::array{1.f, 1.f, 1.f} ||
        load<std::array<float, 4>>(bones, 68) != std::array{0.f, 0.f, 0.f, 1.f} ||
        load<std::array<float, 3>>(bones, 84) != std::array{0.f, 0.f, 0.f}) return {};

    std::optional<std::array<float, 3>> result;
    for (uint16_t i = 1; i < count; ++i) {
        const U bone = bones + 96 * i;
        const auto name = read_name(load<U>(bone));
        if (!name || name->view() != "DoorModel0") continue;
        std::array<float, 3> offset{};
        if (result || load<uint16_t>(bone, 40) != i || load<uint16_t>(bone, 42) != 0 ||
            !read_metadata(offset.data(), bone + 84, sizeof(offset)) ||
            !std::ranges::all_of(offset, [](float value) { return std::isfinite(value); })) return {};
        std::array<float, 3> position{};
        for (size_t row = 0; row < 3; ++row) {
            const auto m = wall.world.data() + 4 * row;
            position[row] = m[0] * offset[0] + m[1] * offset[1] + m[2] * offset[2] + m[3];
        }
        result = position;
    }
    return result;
}

inline bool door_at_house(const Door& door, const HouseShell& house) {
    const auto& root = door.bones[0];
    if (house.door_socket) {
        const auto& socket = *house.door_socket;
        return std::abs(root[3] - socket[0]) <= 8 * tolerance &&
               std::abs(root[7] - socket[1]) <= 8 * tolerance &&
               std::abs(root[11] - socket[2]) <= 8 * tolerance;
    }
    const auto& wall = house.wall;
    return std::hypot(root[3] - wall.world[3], root[11] - wall.world[11]) <= 10 &&
           std::abs(root[7] - wall.world[7]) <= 6;
}

inline PublishedHouse append_streamed_houses(Frame& frame, U base,
                                              std::vector<NativeSceneLiveInstance>& instances,
                                              std::vector<uint32_t>& palette_offsets,
                                              std::optional<float>& window_emission,
                                              std::vector<native_scene::SurfaceEmissionMotion>* surface_emission,
                                              std::vector<NativeSceneLiveBone>* bone_palette) {
    const auto first = instances.size();
    auto& shells = frame.observed_shells;
    std::erase_if(shells, [&](const HouseShell& house) {
        return house.conflict || !valid_shell(house.wall, false, base, true) ||
               !valid_shell(house.roof, true, base, true) ||
               house_key(house.wall.owner) != house.key || house_key(house.roof.owner) != house.key ||
               !rigid_basis(house.wall.world) || !matches(house.wall.world, house.roof.world);
    });
    std::ranges::sort(shells, {}, &HouseShell::key);
    for (auto& house : shells) house.door_socket = read_door_socket(house.wall);
    std::erase_if(frame.observed_doors, [&](const Door& door) {
        return current(door.owner.actor, door_type, base) != door.owner ||
               named_leaf(door.owner.assembly, "HouseDoor", true) != door.leaf ||
               load<U>(door.leaf, 0x110) != door.skeleton ||
               std::ranges::count_if(shells, [&](const HouseShell& house) { return door_at_house(door, house); }) != 1;
    });
    const auto add = [&](U leaf, uint32_t attachment, uint32_t bones, const Affine& transform,
                         uint32_t palette = UINT32_MAX) {
        const auto name = leaf_name(leaf);
        const auto mesh = name ? native_furniture_source::house_reference(name->view(), attachment, bones) : std::nullopt;
        if (!mesh) return false;
        NativeSceneLiveInstance instance{*mesh, {1, 1, 1, 1}, {}};
        std::ranges::copy(transform, instance.model);
        instances.push_back(instance);
        palette_offsets.push_back(palette);
        return true;
    };
    for (const auto& house : shells) {
        if (instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES - 4) break;
        const auto wall = static_cast<uint32_t>(instances.size());
        if (add(house.wall.leaf, 0, 1, house.wall.world) && surface_emission)
            if (const auto lamp = read_material_emission(house.wall.leaf, "mLamp"))
                append_material_emission(house.wall.leaf, wall, *lamp, *surface_emission);
        add(house.roof.leaf, 0, 1, house.roof.world);
        for (const auto* shell : {&house.wall, &house.roof}) {
            if (instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES - 2) break;
            if (snow_visible(shell->leaf))
                add(shell->leaf, native_scene::asset_channel::house_snow_attachment, 1, shell->world);
        }
        if (bone_palette && instances.size() <= NATIVE_SCENE_LIVE_MAX_INSTANCES - 3) {
            if (const auto pose = read_curtain_pose(house.wall); pose &&
                bone_palette->size() + pose->count <= UINT16_MAX + 1u &&
                add(house.wall.leaf, native_scene::asset_channel::house_curtain_attachment, pose->count,
                    house.wall.world, static_cast<uint32_t>(bone_palette->size()))) {
                bone_palette->insert(bone_palette->end(), pose->bones.begin(), pose->bones.begin() + pose->count);
            }
        }
        // Door actors have their own keys. The evaluated door root follows the wall's authored socket.
        const auto matches_house = [&](const Door& door) { return door_at_house(door, house); };
        const auto nearby = std::ranges::find_if(frame.observed_doors, matches_house);
        if (nearby == frame.observed_doors.end() ||
            std::find_if(std::next(nearby), frame.observed_doors.end(), matches_house) != frame.observed_doors.end())
            continue;
        const bool player = primary(house.wall.owner, base);
        const auto pane = player || surface_emission ? read_material_emission(nearby->leaf, "mWindowGlass") : std::nullopt;
        if (player && pane) window_emission = pane->intensity;
        for (uint32_t bone = 1; bone < nearby->bone_count; ++bone)
            if (rigid_basis(nearby->bones[bone])) {
                const auto instance = static_cast<uint32_t>(instances.size());
                if (add(nearby->leaf, bone, nearby->bone_count, nearby->bones[bone]) &&
                    bone == 1 && pane && surface_emission)
                    append_material_emission(nearby->leaf, instance, *pane, *surface_emission);
                static const bool trace = std::getenv("NX_NATIVE_SCENE_HOUSE_STREAM_TRACE") != nullptr;
                if (trace) {
                    const auto& matrix = nearby->bones[bone];
                    std::fprintf(stderr, "live house attachment %llu %u %.6f %.6f %.6f %.6f key=%u socket=%u\n",
                                 static_cast<unsigned long long>(frame.id), bone, matrix[0], matrix[2],
                                 matrix[3], matrix[11], house.key, unsigned(house.door_socket.has_value()));
                }
            }
    }
    return instances.size() != first ? PublishedHouse::streamed : PublishedHouse::none;
}
#endif

inline PublishedHouse append(U id, U base, uint32_t first_house_mesh,
                             std::vector<NativeSceneLiveInstance>& instances,
                             std::vector<uint32_t>& palette_offsets,
                             [[maybe_unused]] std::optional<float>& window_emission,
                             [[maybe_unused]] std::vector<native_scene::SurfaceEmissionMotion>* surface_emission = nullptr,
                             [[maybe_unused]] std::vector<NativeSceneLiveBone>* bone_palette = nullptr) {
    if (!observing(id) || first_house_mesh != house_mesh_start ||
        palette_offsets.size() != instances.size() ||
        instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES - house_mesh_count) return PublishedHouse::none;
    Frame frame;
    {
        std::lock_guard guard(lock);
        frame = frames[id % frames.size()];
    }
    if (frame.id != id) return PublishedHouse::none;
#ifdef NX_LIVE_HOUSE_ASSETS
    if (stream_house())
        return append_streamed_houses(frame, base, instances, palette_offsets, window_emission, surface_emission, bone_palette);
#endif
    if (frame.shell_conflict || !valid_shell(frame.wall, false, base, false) ||
        !valid_shell(frame.roof, true, base, false)) return PublishedHouse::none;
    const auto& m = frame.wall.world;
    const Affine saved_basis{1, 0, 0, wall_x, 0, 1, 0, m[7], 0, 0, 1, wall_z};
    if (!matches(m, saved_basis) || !matches(m, frame.roof.world)) return PublishedHouse::none;
    const auto pose = door_pose(frame, base);
    const bool with_door = pose != PublishedHouse::shell;
    if (native_capture::frame() != id) return PublishedHouse::none;

    const auto add = [&](uint32_t slot, const Affine& transform) {
        NativeSceneLiveInstance instance{first_house_mesh + slot, {1, 1, 1, 1}, {}};
        std::copy(transform.begin(), transform.end(), instance.model);
        instances.push_back(instance);
        palette_offsets.push_back(UINT32_MAX);
    };
    instances.reserve(instances.size() + (with_door ? house_mesh_count : 2));
    palette_offsets.reserve(palette_offsets.size() + (with_door ? house_mesh_count : 2));
    add(0, m);
    add(1, frame.roof.world);
    if (with_door)
        for (uint32_t bone = 1; bone < door_bone_count; ++bone)
            add(bone + 1, frame.door.bones[bone]);
    return pose;
}
}
