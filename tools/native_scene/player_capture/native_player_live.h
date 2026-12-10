#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_player_capture.h"
#include "native_face_binding_probe.h"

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
        if (variant) return {};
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
    return true;
}

struct FramePoses {
    U frame = UINT64_MAX;
    uint32_t observed = 0;
    uint32_t conflicting = 0;
    std::array<Pose, part_count> parts{};
};

inline std::mutex poses_lock;
inline std::array<FramePoses, 3> poses;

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
        if (slot.parts[part] != fresh) slot.conflicting |= mask;
        return;
    }
    slot.parts[part] = fresh;
    slot.observed |= mask;
}

inline void observe_root(U component, U body, U assembly, U base) {
    if (!enabled() || !component || !body || !assembly) return;
    const U frame = native_capture::frame();
    if (!native_capture::live::frame_window().contains(frame)) return;
    const U type = value_at<U>(value_at<U>(component, 0x48)) - base;
    for (uint32_t part = 0; part < part_count; ++part) {
        const auto& spec = actor_parts[part];
        if (type != spec.type || spec.evaluated_rigid_bone >= 0 || (spec.slot && !spec.bind.empty())) continue;
        const auto owner = owner_for(base, spec);
        if (owner.component != component || owner.body != body || owner.assembly != assembly) continue;
        const U model = select_model(assembly, spec.name);
        if (model) observe(frame, part, owner, model, base);
    }
}

#ifdef NX_LIVE_ASSET_TOOLS
inline bool live_tools() {
    static const bool requested = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_HELD_TOOLS");
        return value && std::string_view(value) == "1" && native_furniture_source::enabled();
    }();
    return requested;
}

struct ToolPose {
    U frame{};
    U model{};
    uint32_t item{};
    uint16_t count{};
    Owner owner;
    std::array<Matrix, 46> world;
    bool operator==(const ToolPose&) const = default;
};

inline std::array<ToolPose, 3> tool_poses;
inline std::array<U, 3> tool_conflicts{UINT64_MAX, UINT64_MAX, UINT64_MAX};

inline uint32_t held_item(U base) {
    const auto [table, resident, handle] = resident_zero(base);
    const U component = value_at<U>(resident, 0x60);
    if (!component) return 0;
    const U actor = live_actor(table, equipment_handle(component, held_tool_slot));
    const auto item = value_at<uint32_t>(value_at<U>(actor, 0x228));
    return item <= 0xffffu ? item : 0;
}

inline void observe_tool(U frame, U model, U base, std::string_view name) {
    if (!live_tools() || !(name == "Main" || name.starts_with("Tool"))) return;
    const uint32_t item = held_item(base);
    if (!item) return;
    const PartSpec spec{.name = name, .slot = held_tool_slot, .item_id = item};
    const auto owner = owner_for(base, spec);
    const U skeleton = value_at<U>(model, 0x110);
    ToolPose fresh{};
    fresh.frame = frame;
    fresh.model = model;
    fresh.item = item;
    fresh.count = value_at<uint16_t>(skeleton, 0x50);
    fresh.owner = owner;
    if (!owner.assembly || select_model(owner.assembly, name, model) != model ||
        !fresh.count || fresh.count > fresh.world.size()) return;
    std::array<std::array<float, 16>, 46> columns{};
    if (!read_metadata(columns.data(), value_at<U>(skeleton, 0x20), fresh.count * sizeof(columns.front()))) return;
    for (uint16_t bone = 0; bone < fresh.count; ++bone) {
        const auto& source = columns[bone];
        if (source[3] != 0 || source[7] != 0 || source[11] != 0 || (source[15] != 0 && source[15] != 1)) return;
        auto& matrix = fresh.world[bone];
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 4; ++col)
                matrix[4 * row + col] = source[4 * col + row];
        if (!finite(matrix)) return;
    }
    if (native_capture::frame() != frame || owner_for(base, spec) != owner) return;
    std::lock_guard guard(poses_lock);
    auto& stored = tool_poses[frame % tool_poses.size()];
    if (stored.frame > frame) return;
    if (stored.frame == frame && stored != fresh) {
        tool_conflicts[frame % tool_poses.size()] = frame;
        return;
    }
    stored = fresh;
}

inline void append_tool(U frame, U base, std::vector<NativeSceneLiveInstance>& instances,
                        std::vector<uint32_t>& palette_offsets, std::vector<NativeSceneLiveBone>& bones) {
    if (!live_tools() || instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) return;
    ToolPose pose;
    {
        std::lock_guard guard(poses_lock);
        const auto lane = frame % tool_poses.size();
        if (tool_poses[lane].frame != frame || tool_conflicts[lane] == frame) return;
        pose = tool_poses[lane];
    }
    const auto name = model_name(pose.model);
    const PartSpec spec{.name = name.view(), .slot = held_tool_slot, .item_id = pose.item};
    if (owner_for(base, spec) != pose.owner || select_model(pose.owner.assembly, name.view(), pose.model) != pose.model)
        return;
    const auto reference = native_furniture_source::tool_reference(name.view(), pose.item, pose.count);
    if (!reference || pose.count > UINT32_MAX - bones.size()) return;
    NativeSceneLiveInstance instance{*reference, {1, 1, 1, 1}, {}};
    std::ranges::copy(identity, instance.model);
    instances.push_back(instance);
    palette_offsets.push_back(static_cast<uint32_t>(bones.size()));
    for (size_t i = 0; i < pose.count; ++i)
        std::ranges::copy(pose.world[i], bones.emplace_back().model);
    static const bool trace = std::getenv("NX_NATIVE_SCENE_TOOL_STREAM_TRACE") != nullptr;
    if (trace) {
        const auto& root = pose.world[0];
        const auto& tip = pose.world[pose.count - 1];
        std::fprintf(stderr, "live tool pose %llu %u %u %.4f %.4f %.4f %.4f %.4f %.4f\n",
                     static_cast<unsigned long long>(frame), pose.item, pose.count,
                     root[3], root[7], root[11], tip[3], tip[7], tip[11]);
    }
}
#endif

inline void observe_equipment(U model, U base) {
    if (!enabled() || !model) return;
    const U frame = native_capture::frame();
    if (!native_capture::live::frame_window().contains(frame)) return;
    const auto name = model_name(model);
    if (!name.size) return;
#ifdef NX_LIVE_ASSET_TOOLS
    observe_tool(frame, model, base, name.view());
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
        const auto& pose = copied.parts[i];
        const auto& spec = actor_parts[i];
#ifdef NX_LIVE_ASSET_TOOLS
        if (spec.slot == held_tool_slot && live_tools()) continue;
#endif
        const auto owner = owner_for(base, spec);
        const U model = owner.assembly ? select_model(owner.assembly, spec.name) : 0;
        const uint32_t mask = 1u << i;
        const bool current = (copied.observed & mask) && !(copied.conflicting & mask) &&
                             owner == pose.owner && model == pose.model;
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
#ifdef NX_PLAYER_CATALOG_SKIN_SELECTOR
    const auto resident = owner_for(base, actor_parts[0]);
    uint8_t selector = 0;
    if (resident != copied.parts[0].owner ||
        !read_metadata(&selector, resident.component + 0xc1b0, sizeof(selector)) ||
        selector != NX_PLAYER_CATALOG_SKIN_SELECTOR) return false;
#endif
    if (native_capture::frame() != frame_id) return false;
    instances.reserve(instances.size() + count);
    palette_offsets.reserve(palette_offsets.size() + count);
    bones.reserve(bones.size() + next);
    instances.insert(instances.end(), prepared.begin(), prepared.begin() + count);
    palette_offsets.insert(palette_offsets.end(), offsets.begin(), offsets.begin() + count);
    bones.insert(bones.end(), palette.begin(), palette.begin() + next);
#ifdef NX_LIVE_ASSET_TOOLS
    append_tool(frame_id, base, instances, palette_offsets, bones);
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
