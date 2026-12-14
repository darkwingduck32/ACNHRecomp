#pragma once

#include "../room_probe_scene.h"
#include "room_black_vr_source.h"
#include "room_probe_nameboard_source.h"
#include "room_probe_nameboard_table.h"
#include "../sky_capture/room_probe_grass_asset.h"
#include "../sky_capture/room_probe_cliff_fringe.h"
#include "../sky_capture/room_probe_grass_xlu.h"
#include "../sky_capture/room_probe_proc_grass_asset.h"
#include "../sky_capture/room_probe_soil_road.h"

#include <bit>
#include <functional>
#include <numbers>

namespace native_scene {

inline constexpr std::string_view greenhouse_probe_room = greenhouse_black_vr_room;

struct GreenhouseProbeModel {
    std::string_view archive, model;
    uint32_t opaque_shapes;
    uint32_t black_ground_shapes{};
    uint32_t window_shapes{};
    uint16_t resource_shapes{};
    uint32_t cube_writer_shapes{};
};

// Original fixed-room LOD-zero sections identified by vertex/index signatures in the
// greenhouse stock probe, using fragments 234edc46960c4db4 or 5ff30302d9fe9eff.
// The movable nameboards require the cube's separate per-face actor admission.
inline constexpr auto greenhouse_probe_models = std::to_array<GreenhouseProbeModel>({
    {greenhouse_probe_room, "IdrMuseumInsect0DV00", 0x6d5, 0x20, 0, 11, 0x6f5},
    {greenhouse_probe_room, "IdrMuseumInsect0DV01", 0x1, 0x202, 0, 10, 0x24f},
    {greenhouse_probe_room, "IdrMuseumInsect0DV02", 0x18, 0x40, 0x6, 7, 0x5e},
    {greenhouse_probe_room, "IdrMuseumInsect0Structure00", 0x1ff, 0, 0, 9, 0x1ff},
    {greenhouse_probe_room, "IdrMuseumInsect0Structure01", 0xb, 0x4, 0, 6, 0xf},
    {greenhouse_probe_room, "IdrMuseumInsect0Structure02", 0x3f, 0, 0, 6, 0x3f},
    {greenhouse_probe_room, "IdrMuseumInsect0Structure03", 0x2, 0x4, 0, 3, 0x6},
    {greenhouse_probe_room, greenhouse_probe_room, 0xf1fdf347, 0x18, 0, 32, 0xf9ffffff},
});

inline constexpr const GreenhouseProbeModel* greenhouse_probe_model(std::string_view model) {
    const auto found = std::ranges::find(greenhouse_probe_models, model, &GreenhouseProbeModel::model);
    return found == greenhouse_probe_models.end() ? nullptr : &*found;
}

struct EvaluatedGreenhouseProbeModel {
    const GreenhouseProbeModel* original{};
    uint32_t visible_shapes{};
    RoomProbeTransform world_from_model{};
    uint16_t resource_shapes{};
};

struct GreenhouseProbeRoomModels {
    uint64_t source_frame{}, room_identity{}, first_room_frame{};
    std::vector<EvaluatedGreenhouseProbeModel> placements;
    GreenhouseBlackVrEvidence black_background;
};

struct GreenhouseProbePassEvidence {
    uint64_t first_source_frame{}, last_source_frame{};
    std::array<RoomProbeSceneEnvironment, room_probe_face_count> faces;
};

using GreenhouseProbeNameboardFaces = std::array<std::vector<EvaluatedGreenhouseNameboard>, room_probe_face_count>;

struct GreenhouseProbeWriterEvidence {
    uint64_t room_identity{};
    std::array<uint64_t, room_probe_face_count> source_frames{};
    std::array<bool, room_probe_face_count> fixed_writers{}, nameboard_writers{};
};

inline bool valid_greenhouse_fixed_writers(std::span<const EvaluatedGreenhouseProbeModel> placements) {
    // Every authored static cube writer uses the original room's common rigid root.
    constexpr RoomProbeTransform root{1, 0, 0, 160, 0, 1, 0, 0, 0, 0, 1, 160};
    if (placements.size() != greenhouse_probe_models.size()) return false;
    std::array<bool, greenhouse_probe_models.size()> seen{};
    for (const auto& placement : placements) {
        const auto spec = std::ranges::find_if(greenhouse_probe_models, [&](const auto& model) {
            return &model == placement.original;
        });
        if (spec == greenhouse_probe_models.end() || placement.resource_shapes != spec->resource_shapes ||
            placement.world_from_model != root || placement.visible_shapes != UINT32_MAX >> (32 - spec->resource_shapes))
            return false;
        auto& matched = seen[static_cast<size_t>(spec - greenhouse_probe_models.begin())];
        if (matched) return false;
        matched = true;
    }
    return true;
}

inline bool valid_greenhouse_nameboard_writers(std::span<const GreenhouseNameboardRow> roster,
    std::span<const EvaluatedGreenhouseNameboard> names, const RoomProbeVolume& volume) {
    // 15 original stand models and one inset plate in this greenhouse stage roster.
    constexpr size_t authored_boards = 16;
    if (roster.size() != authored_boards || names.size() != authored_boards ||
        std::ranges::count(roster, 1u, &GreenhouseNameboardRow::model) != 1) return false;
    std::array<bool, authored_boards> seen{};
    for (const auto& author : roster) {
        if (author.model >= greenhouse_nameboard_models.size() || !std::isfinite(author.authored_yaw) ||
            !finite_probe_coordinates(author.authored_position)) return false;
        const auto [x, y, z] = author.authored_position;
        const float angle = author.authored_yaw * std::numbers::pi_v<float> / 180.f;
        const float c = std::cos(angle), s = std::sin(angle);
        const RoomProbeTransform authored{c, 0, s, x, 0, 1, 0, y, -s, 0, c, z};
        const auto match = [&](const auto& name) {
            return name.model == author.model && std::ranges::equal(name.world_from_model, authored,
                [](float a, float b) { return std::abs(a - b) <= 1e-4f; });
        };
        const auto name = std::ranges::find_if(names, match);
        if (name == names.end() || std::ranges::find_if(std::next(name), names.end(), match) != names.end() ||
            seen[static_cast<size_t>(name - names.begin())] ||
            !greenhouse_nameboard_in_volume(*name, volume).has_value()) return false;
        seen[static_cast<size_t>(name - names.begin())] = true;
    }
    return true;
}

inline std::optional<RoomProbeScene> make_greenhouse_probe_scene(
    const GreenhouseProbeRoomModels& room, const RoomProbeVolumeFrame& volume,
    const GreenhouseProbePassEvidence& pass, const GreenhouseProbeNameboardFaces& nameboards = {},
    const GreenhouseProbeWriterEvidence* writer_evidence = nullptr) {
    if (!room.room_identity || !room.first_room_frame || room.first_room_frame > volume.first_source_frame ||
        volume.first_source_frame > volume.last_source_frame || volume.last_source_frame > room.source_frame ||
        pass.first_source_frame != volume.first_source_frame || pass.last_source_frame != volume.last_source_frame ||
        room.placements.empty() || !std::ranges::all_of(pass.faces, [](const auto& face) {
            return valid_room_probe_scene_environment(face) && valid_room_probe_opaque_pass(room_probe_opaque_pass(face));
        })) return {};

    RoomProbeScene result{room.room_identity, volume.last_source_frame, volume.eye};
    const bool black_ground = std::ranges::all_of(pass.faces, [](const auto& face) {
        return (face.flags & room_probe_black_ground) != 0;
    });
    const bool window_lighting = std::ranges::all_of(pass.faces, valid_room_probe_scene_windows);
    const bool grass_lighting = std::ranges::all_of(pass.faces, [](const auto& face) {
        return face.grass_controls && valid_room_probe_grass_pass(face);
    });
    const bool proc_grass_lighting = std::ranges::all_of(pass.faces, valid_room_probe_proc_grass_pass);
    std::array<uint32_t, greenhouse_probe_models.size()> registered{};
    std::array<uint32_t, greenhouse_probe_models.size()> writer_masks{};
    registered.fill(UINT32_MAX);
    std::vector<RoomProbeSceneRange> candidates;
    std::array<std::vector<RoomProbeSceneRange>, 2> cliff_fringe;
    std::vector<RoomProbeSceneRange> translucent_grass;
    for (const auto& placement : room.placements) {
        // Only the explicitly joined original model/shape combinations belong to this profile.
        const auto spec = std::ranges::find_if(greenhouse_probe_models, [&](const auto& original) {
            return &original == placement.original;
        });
        if (spec == greenhouse_probe_models.end() || !finite_room_probe_values(placement.world_from_model)) return {};
        const uint32_t ground = grass_lighting ? room_probe_grass_shape_mask(spec->archive, spec->model) : 0u;
        const uint32_t road = grass_lighting && room_probe_soil_road_key(spec->archive, spec->model, room_probe_soil_road_shape)
            ? 1u << room_probe_soil_road_shape : 0u;
        const uint32_t proc_grass = proc_grass_lighting &&
            room_probe_proc_grass_section(spec->archive, spec->model, room_probe_proc_grass_shape)
            ? 1u << room_probe_proc_grass_shape : 0u;
        const uint32_t supported = spec->opaque_shapes | (black_ground ? spec->black_ground_shapes : 0) |
            ground | road | proc_grass;
        auto shapes = placement.visible_shapes & supported;
        auto windows = window_lighting ? placement.visible_shapes & spec->window_shapes : 0u;
        const uint16_t fringe_shape = spec->model == greenhouse_probe_room ? 11 : 3;
        const bool fringe = grass_lighting && (placement.visible_shapes & (1u << fringe_shape)) != 0 &&
            !room_probe_cliff_fringe_shape(spec->archive, spec->model, fringe_shape).empty();
        const bool grass_xlu = grass_lighting && (placement.visible_shapes & (1u << room_probe_grass_xlu_ordinal)) != 0 &&
            room_probe_grass_xlu_shape(spec->archive, spec->model, room_probe_grass_xlu_ordinal);
        if (!shapes && !windows && !fringe && !grass_xlu) continue;
        const size_t slot = static_cast<size_t>(spec - greenhouse_probe_models.begin());
        writer_masks[slot] |= shapes | windows | (fringe ? 1u << fringe_shape : 0u) |
            (grass_xlu ? 1u << room_probe_grass_xlu_ordinal : 0u);
        auto& id = registered[slot];
        if (id == UINT32_MAX) {
            id = static_cast<uint32_t>(result.models.size());
            auto& name = result.models.emplace_back();
            std::ranges::copy(spec->archive, name.archive.begin());
            std::ranges::copy(spec->model, name.model.begin());
        }
        if (candidates.size() + cliff_fringe[0].size() + cliff_fringe[1].size() +
            translucent_grass.size() + static_cast<size_t>(std::popcount(shapes | windows)) + fringe + grass_xlu >
            max_room_probe_ranges_per_face) return {};
        if (fringe)
            cliff_fringe[spec->model == greenhouse_probe_room ? 0 : 1].push_back(
                {id, fringe_shape, 0, 0, 0, placement.world_from_model, RoomProbeSceneRange::Selection::volume});
        if (grass_xlu)
            translucent_grass.push_back({id, room_probe_grass_xlu_ordinal, 0, 0, 0, placement.world_from_model,
                                         RoomProbeSceneRange::Selection::volume});
        while (windows) {
            // The stock greenhouse draws the upper emission section before the lower one on all six faces.
            const auto shape = static_cast<uint16_t>(std::bit_width(windows) - 1);
            windows &= ~(1u << shape);
            candidates.push_back({id, shape, 0, 0, 0, placement.world_from_model,
                                  RoomProbeSceneRange::Selection::authored});
        }
        while (shapes) {
            const auto shape = static_cast<uint16_t>(std::countr_zero(shapes));
            shapes &= shapes - 1;
            candidates.push_back({id, shape, 0, 0, 0, placement.world_from_model,
                                  RoomProbeSceneRange::Selection::volume});
        }
    }
    const auto opaque_count = candidates.size();
    // The cube renders translucent cliff grass after depth writers, shell before waterfall.
    for (const auto& section : cliff_fringe) candidates.insert(candidates.end(), section.begin(), section.end());
    candidates.insert(candidates.end(), translucent_grass.begin(), translucent_grass.end());
    if (candidates.empty()) return {};
    const bool complete_writers = writer_evidence && writer_evidence->room_identity == room.room_identity &&
        writer_evidence->source_frames == volume.face_source_frames && valid_greenhouse_fixed_writers(room.placements) &&
        std::ranges::all_of(volume.face_source_frames, [&](uint64_t frame) {
            return frame >= volume.first_source_frame && frame <= volume.last_source_frame;
        }) &&
        std::ranges::equal(writer_masks, greenhouse_probe_models, [](uint32_t mask, const GreenhouseProbeModel& model) {
            return mask == model.cube_writer_shapes;
        }) && std::ranges::all_of(writer_evidence->fixed_writers, std::identity{}) &&
        std::ranges::all_of(writer_evidence->nameboard_writers, std::identity{});
    std::array<uint32_t, greenhouse_nameboard_models.size()> registered_nameboards{};
    registered_nameboards.fill(UINT32_MAX);
    for (size_t face = 0; face < result.faces.size(); ++face) {
        auto& output = result.faces[face];
        output.clip_from_world = volume.faces[face].clip_from_world;
        output.culling = volume.faces[face].culling;
        output.environment = pass.faces[face];
        const auto source_frame = volume.face_source_frames[face];
        auto& flags = output.environment.flags;
        flags &= ~(uint32_t{room_probe_complete_face} | uint32_t{room_probe_evaluated_black_background});
        if (complete_writers) flags |= room_probe_complete_face;
        if (room.black_background.matches(room.room_identity, room.first_room_frame, room.source_frame,
                volume.first_source_frame, volume.last_source_frame, source_frame))
            flags |= room_probe_evaluated_black_background;
        output.ranges.assign(candidates.begin(), candidates.begin() + opaque_count);
        if (source_frame >= volume.first_source_frame && source_frame <= volume.last_source_frame) {
            for (const auto& board : nameboards[face]) {
                if (!greenhouse_nameboard_in_volume(board, volume.faces[face].culling).value_or(false)) continue;
                auto& model = registered_nameboards[board.model];
                if (model == UINT32_MAX) {
                    model = static_cast<uint32_t>(result.models.size());
                    auto& name = result.models.emplace_back();
                    std::ranges::copy(greenhouse_nameboard_models[board.model], name.archive.begin());
                    name.model = name.archive;
                }
                output.ranges.push_back({model, 0, 0, 0, 0, board.world_from_model,
                                         RoomProbeSceneRange::Selection::authored});
            }
        }
        output.ranges.insert(output.ranges.end(), candidates.begin() + opaque_count, candidates.end());
    }
    return valid_room_probe_scene(result) ? std::optional{std::move(result)} : std::nullopt;
}

// Publication requires current fixed, moving and background evidence for all six faces.
inline std::optional<std::string_view> greenhouse_probe_writer_rejection(
    const GreenhouseProbeRoomModels& room, const RoomProbeVolumeFrame& volume,
    const GreenhouseProbeWriterEvidence& writers, const std::optional<RoomProbeScene>& scene) {
    if (writers.room_identity != room.room_identity || writers.source_frames != volume.face_source_frames)
        return "writer_generation";
    if (!valid_greenhouse_fixed_writers(room.placements) ||
        !std::ranges::all_of(writers.fixed_writers, std::identity{}))
        return "fixed_writers";
    if (!std::ranges::all_of(writers.nameboard_writers, std::identity{}))
        return "nameboard_writers";
    if (!scene) return "writer_assembly";
    if (!room_probe_scene_complete(*scene)) return "writer_coverage";
    if (!std::ranges::all_of(scene->faces, [](const auto& face) {
        return (face.environment.flags & room_probe_evaluated_black_background) != 0;
    })) return "black_background";
    if (!std::ranges::all_of(scene->faces, [](const auto& face) {
        return face.environment.lighting.probe_controls[2] == 1.f;
    })) return "cube_exposure";
    return {};
}

} // namespace native_scene
