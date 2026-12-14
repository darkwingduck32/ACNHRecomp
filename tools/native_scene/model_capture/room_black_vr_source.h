#pragma once

#include "../room_probe_visibility.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace native_scene {

enum class RoomBlackVrActor { replaced_sky, explicit_background };

inline constexpr std::string_view greenhouse_black_vr_room = "IdrMuseumInsect_0";
inline constexpr std::string_view room_black_vr_model = "black_vr";

struct EvaluatedRoomBlackVr {
    uint64_t actor, model, configuration;
    RoomBlackVrActor source;
    std::array<float, 12> world_from_model;

    bool operator==(const EvaluatedRoomBlackVr&) const = default;
};

// The wrapper and actor come from the live evaluated model owner join. This
// certifies the active black material and transform, independent of face culling.
template<class Reader>
std::optional<EvaluatedRoomBlackVr> read_evaluated_room_black_vr(
    uint64_t module, uint64_t wrapper, uint64_t actor, const Reader& read) {
    const auto field = [&](auto& value, uint64_t address) {
        return address && read(&value, address, sizeof(value));
    };
    const auto pointer = [&](uint64_t address) {
        uint64_t value{};
        return field(value, address) ? value : uint64_t{};
    };
    const auto label = [&](uint64_t address, std::string_view expected) {
        uint16_t count{};
        std::array<char, 32> name{};
        return field(count, address) && count == expected.size() && count <= name.size() &&
            read(name.data(), address + 2, count) && std::string_view(name.data(), count) == expected;
    };
    if (!module || !wrapper || !actor) return {};
    const auto actor_type = pointer(actor);
    constexpr uint64_t actor_vr = 0x480a210;
    constexpr uint64_t actor_black_vr = 0x47fda90;
    const bool replaces_sky = actor_type == module + actor_vr;
    if (!replaces_sky && actor_type != module + actor_black_vr) return {};
    const auto component = pointer(actor + 0x60);
    std::array<char, 8> key{};
    const auto current_key = component ? pointer(component + 0x280) : 0;
    if (!current_key || pointer(component + 0x48) != actor || !read(key.data(), current_key, key.size()) ||
        key != std::array{'B', 'l', 'a', 'c', 'k', 'V', 'R', '\0'}) return {};

    const auto global = pointer(module + 0x4ab2200);
    const auto services = global ? pointer(global) : 0;
    const auto config = services ? pointer(services + 0x70) : 0;
    uint8_t active{};
    if (!config || !field(active, config + (replaces_sky ? 0xd0 : 0xd9)) || !active) return {};
    std::array<float, 3> center{};
    const auto target = replaces_sky ? config + 0x10c : pointer(services + 0x78);
    constexpr std::array greenhouse_center{262.f, 18.f, 288.f};
    if (!target || !field(center, target + (replaces_sky ? 0 : 0x50)) || center != greenhouse_center) return {};

    const auto resource = pointer(wrapper + 0xd8);
    uint32_t tag{};
    uint16_t shapes{}, materials{}, total{}, visible{}, shape_ordinal{}, bones{};
    if (!resource || !field(tag, resource) || tag != 0x4c444d46 ||  // FMDL
        !label(pointer(resource + 8), room_black_vr_model) || !field(shapes, resource + 106) || shapes != 1 ||
        !field(materials, resource + 108) || materials != 1 ||
        !field(total, wrapper + 0x108) || total != 1 || !field(visible, wrapper + 0xb6) || visible != 1) return {};
    const auto shape = pointer(resource + 40);
    const auto admitted = pointer(wrapper + 8);
    const auto instance = admitted ? pointer(admitted) : 0;
    if (!shape || !field(tag, shape) || tag != 0x50485346 ||  // FSHP
        !label(pointer(shape + 8), "SkyDaytime__VR_SkyDaytime00") ||
        !instance || !field(shape_ordinal, instance + 0x14) || shape_ordinal != 0) return {};
    const auto skeleton = pointer(wrapper + 0x110);
    const auto root = skeleton ? pointer(skeleton + 0x20) : 0;
    std::array<float, 16> columns{};
    const std::array expected{.3f, 0.f, 0.f, 0.f, 0.f, .3f, 0.f, 0.f, 0.f, 0.f, .3f, 0.f,
                              center[0], center[1], center[2], 1.f};
    if (!root || !field(bones, skeleton + 0x50) || bones != 1 || !field(columns, root) ||
        (columns[15] != 0.f && columns[15] != 1.f)) return {};
    for (std::size_t lane = 0; lane < expected.size() - 1; ++lane)
        if (columns[lane] != expected[lane]) return {};

    const auto runtime_material = pointer(wrapper + 0x120);
    const auto material = runtime_material ? pointer(runtime_material) : 0;
    uint16_t parameter_count{};
    if (!material || material != pointer(resource + 56) || !field(tag, material) || tag != 0x54414d46 ||  // FMAT
        !label(pointer(material + 8), "VR_SkyDaytime00") ||
        !field(parameter_count, material + 158) || parameter_count != 66) return {};
    const auto records = pointer(material + 80), values = pointer(runtime_material + 0x48);
    if (!records || !values) return {};
    const auto parameter = [&](auto& value, uint32_t index, std::string_view name, uint8_t kind, uint16_t offset) {
        const auto record = records + 32 * index;
        uint8_t type{}, size{};
        uint16_t site{};
        return label(pointer(record + 8), name) && field(type, record + 16) && type == kind &&
            field(size, record + 17) && size == sizeof(value) && field(site, record + 18) && site == offset &&
            field(value, values + site);
    };
    float fill_ratio{};
    std::array<float, 4> color{}, fill{}, alpha{};
    if (!parameter(fill_ratio, 32, "material_game_fill_ratio", 12, 128) || fill_ratio != 0.f ||
        !parameter(color, 52, "const_color0", 15, 212) || color[0] != 0.f || color[1] != 0.f || color[2] != 0.f ||
        !parameter(fill, 59, "material_game_fill_color", 15, 324) || !std::isfinite(fill[0]) ||
        !std::isfinite(fill[1]) || !std::isfinite(fill[2]) ||
        !parameter(alpha, 61, "gsys_xlu_zprepass_alpha", 15, 356) || alpha[0] != 1.f) return {};

    return EvaluatedRoomBlackVr{
        actor, wrapper, config, replaces_sky ? RoomBlackVrActor::replaced_sky : RoomBlackVrActor::explicit_background,
        {columns[0], columns[4], columns[8], columns[12], columns[1], columns[5], columns[9], columns[13],
         columns[2], columns[6], columns[10], columns[14]},
    };
}

struct GreenhouseBlackVrRoom {
    uint64_t identity{}, shell{}, heap{}, parent{};
    bool operator==(const GreenhouseBlackVrRoom&) const = default;
};

inline std::optional<GreenhouseBlackVrRoom> greenhouse_black_vr_room_owner(
    uint64_t identity, uint64_t shell, std::string_view model, const RoomProbeTransform& transform,
    uint64_t shell_heap, uint64_t shell_parent, uint64_t active_heap, uint64_t active_parent) {
    constexpr RoomProbeTransform root{1, 0, 0, 160, 0, 1, 0, 0, 0, 0, 1, 160};
    if (!identity || !shell || model != greenhouse_black_vr_room || transform != root ||
        !shell_heap || !shell_parent || shell_heap != active_heap || shell_parent != active_parent) return {};
    return GreenhouseBlackVrRoom{identity, shell, shell_heap, shell_parent};
}

struct GreenhouseBlackVrActor {
    uint64_t model{}, heap{}, parent{};
    std::optional<EvaluatedRoomBlackVr> evaluated;
    bool operator==(const GreenhouseBlackVrActor&) const = default;
};

inline constexpr size_t greenhouse_black_vr_retained_frames = 2 * std::tuple_size_v<decltype(RoomProbeVolumeFrame::faces)> + 1;

struct GreenhouseBlackVrEvidence {
    uint64_t room_identity{}, source_frame{};
    std::array<uint64_t, greenhouse_black_vr_retained_frames> actor_frames{};

    bool matches(uint64_t active_room, uint64_t first_room_frame, uint64_t current_frame,
                 uint64_t first_face_frame, uint64_t last_face_frame, uint64_t face_frame) const {
        return active_room && active_room == room_identity && current_frame == source_frame &&
            face_frame && face_frame >= first_room_frame && face_frame >= first_face_frame &&
            face_frame <= last_face_frame && last_face_frame <= source_frame &&
            actor_frames[face_frame % actor_frames.size()] == face_frame;
    }
};

class GreenhouseBlackVrHistory {
public:
    void observe_actor(uint64_t id, const GreenhouseBlackVrActor& actor) {
        if (!actor.model || !actor.heap || !actor.parent) return;
        auto* frame = capture(id);
        if (!frame) return;
        auto& actors = frame->actors;
        for (auto& previous : actors) {
            if (previous.model != actor.model) continue;
            frame->ambiguous |= previous != actor;
            return;
        }
        for (auto& previous : actors) {
            if (previous.model) continue;
            previous = actor;
            return;
        }
        frame->ambiguous = true;
    }

    void observe_room(uint64_t id, const GreenhouseBlackVrRoom& room) {
        if (auto* frame = capture(id)) {
            if (frame->room) frame->ambiguous |= *frame->room != room;
            else frame->room = room;
        }
    }

    GreenhouseBlackVrEvidence evidence(uint64_t id, const GreenhouseBlackVrRoom& room) const {
        const auto current = matching_actor(id, room);
        if (!current) return {};
        GreenhouseBlackVrEvidence result{room.identity, id};
        for (const auto& frame : slots_) {
            if (frame.id < room.identity || frame.id > id) continue;
            const auto actor = matching_actor(frame.id, room);
            if (actor == current) result.actor_frames[frame.id % result.actor_frames.size()] = frame.id;
        }
        return result;
    }

private:
    struct Frame {
        uint64_t id{};
        std::optional<GreenhouseBlackVrRoom> room;
        std::array<GreenhouseBlackVrActor, 4> actors{};
        bool ambiguous{};
    };

    Frame* capture(uint64_t id) {
        if (!id) return nullptr;
        auto& frame = slots_[id % slots_.size()];
        if (frame.id > id) return nullptr;
        if (frame.id != id) frame = Frame{.id = id};
        return &frame;
    }

    std::optional<GreenhouseBlackVrActor> matching_actor(uint64_t id, const GreenhouseBlackVrRoom& room) const {
        const auto& frame = slots_[id % slots_.size()];
        if (!id || frame.id != id || frame.ambiguous || frame.room != room) return {};
        std::optional<GreenhouseBlackVrActor> matched;
        for (const auto& actor : frame.actors) {
            if (!actor.model || actor.parent != room.parent) continue;
            if (matched || !actor.evaluated || actor.evaluated->model != actor.model) return {};
            matched = actor;
        }
        return matched;
    }

    std::array<Frame, greenhouse_black_vr_retained_frames> slots_{};
};

} // namespace native_scene
