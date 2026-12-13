#pragma once

#include "home_room_probe_source.h"

namespace native_room_live {

#ifdef NX_LIVE_FURNITURE

inline std::optional<uint16_t> home_probe_wall_shape(std::string_view model) {
    if (model == "RoomMdlWall") return 0;
    if (model == "RoomMdlWindowWallSquare2m") return 1;
    if (model == "RoomMdlEntranceNml2m") return 4;
    return {};
}

enum class HomeProbeFinishBinding { floor, wall, ceiling, curtain, stairs, environment, embedded };

struct HomeProbeShape {
    uint16_t ordinal;
    std::string_view material;
    HomeProbeFinishBinding binding;
};

struct HomeProbeShellShape {
    std::string_view model;
    HomeProbeShape shape;
};

inline constexpr HomeProbeShellShape home_probe_shell_shapes[]{
    {"RoomMdlCeling", {0, "mDummyCeling", HomeProbeFinishBinding::ceiling}},
    {"RoomMdlEntranceNml2m", {0, "mDummyCeling", HomeProbeFinishBinding::ceiling}},
    {"RoomMdlEntranceNml2m", {1, "mDummyLanding", HomeProbeFinishBinding::wall}},
    {"RoomMdlEntranceBothCover", {0, "mDummyLanding", HomeProbeFinishBinding::embedded}},
    {"RoomMdlWindowSquareCrossWood03", {0, "mGlass", HomeProbeFinishBinding::embedded}},
    {"RoomMdlWindowSquareCrossWood03", {1, "mFrame", HomeProbeFinishBinding::embedded}},
    {"RoomMdlCurtainNml", {0, "mDummyCurtain", HomeProbeFinishBinding::curtain}},
    {"RoomMdlStairsNml", {0, "mDummyStairs", HomeProbeFinishBinding::stairs}},
    {native_scene::room_environment::archive, {0, "mEnv", HomeProbeFinishBinding::environment}},
    {"black_vr", {0, "VR_SkyDaytime00", HomeProbeFinishBinding::embedded}},
};

inline std::string_view read_home_probe_bound_texture(U material, U header, std::string_view authored,
                                                       std::array<char, 64>& buffer) {
    uint8_t count{};
    U names{};
    if (!read(count, header + 157) || count > 32 || !read(names, header + 48) || !names) return {};
    for (size_t slot = 0; slot < count; ++slot) {
        U label{};
        if (!read(label, names + slot * sizeof(U))) return {};
        if (native_furniture_source::room_texture_name(label, buffer) != authored) continue;
        const auto texture = native_furniture_source::active_texture(material, slot);
        if (!texture || !read(label, texture + 0x60)) return {};
        return native_furniture_source::room_texture_name(label, buffer);
    }
    return {};
}

inline bool read_home_probe_ceiling_finish(U material, U header, native_scene::HomeRoomProbeName& destination) {
    std::array<char, 64> buffer{};
    const auto name = read_home_probe_bound_texture(material, header, "mDummyCeling_Nrm", buffer);
    if (!name.starts_with("RoomTexCeling") || !name.ends_with("_Nrm")) return false;
    std::ranges::copy(name.substr(0, name.size() - 4), destination.begin());
    return true;
}

inline std::optional<native_scene::HomeRoomProbeFloorAo> read_home_probe_floor_ao(U material, U header) {
    using Ao = native_scene::HomeRoomProbeFloorAo;
    std::array<char, 64> buffer{};
    const auto name = read_home_probe_bound_texture(material, header, "mDummyFloor_OclMlp", buffer);
    if (name == "RoomTexShareTextureFloorAO6x6_OclMlp") return Ao::floor_6x6;
    if (name == "RoomTexShareTextureFloorAO8x8_OclMlp") return Ao::floor_8x8;
    if (name == "RoomTexShareTextureFloorAO10x6_OclMlp") return Ao::floor_10x6;
    return {};
}

inline native_scene::HomeRoomProbeRow home_probe_uv_columns(const native_scene::VrMoonState::Uv& rows) {
    return {rows[0][0], rows[1][0], rows[0][1], rows[1][1]};
}

inline bool read_home_probe_environment(U wrapper, const native_models::EvaluatedModel& evaluated,
                                        native_scene::HomeRoomProbeAssetRef& asset,
                                        native_scene::HomeRoomProbePlacement& placement) {
    const auto state = read_room_environment_material(evaluated, wrapper);
    if (!state || state->parameters.count <= 63) return false;
    const auto& parameters = state->parameters;
    native_scene::TextureSrt base{};
    if (!read_material_parameter(base, parameters.records + 32 * 63, parameters.values,
                                 "tex_srt0", 30, 0x184)) return false;
    const auto rows = native_scene::vr_moon_texture_transform(base);
    if (!rows) return false;

    std::ranges::copy(evaluated.name(), asset.model.begin());
    asset.environment_binding = state->binding;
    placement.environment_controls = state->controls;
    placement.base_uv = home_probe_uv_columns(*rows);
    placement.uv_translation = {(*rows)[0][2], (*rows)[1][2], 0.f, 0.f};
    return true;
}

inline bool read_home_probe_material(U wrapper, const native_models::EvaluatedModel& evaluated,
                                     HomeProbeShape shape, native_scene::HomeRoomProbeAssetRef& asset,
                                     native_scene::HomeRoomProbePlacement& placement) {
    using namespace native_scene;
    if (shape.binding == HomeProbeFinishBinding::environment)
        return read_home_probe_environment(wrapper, evaluated, asset, placement);
    const bool curtain = shape.binding == HomeProbeFinishBinding::curtain;
    if (evaluated.bone_count != (curtain ? home_room_probe_curtain_bones : 1u)) return false;
    uint16_t shape_count{}, material_count{}, material_index{};
    U shape_table{}, live_materials{};
    if (!read(shape_count, evaluated.resource + 106) || shape.ordinal >= shape_count ||
        !read(material_count, evaluated.resource + 108) || !material_count ||
        !read(shape_table, evaluated.resource + 40) || !shape_table ||
        !read(material_index, shape_table + uint64_t{shape.ordinal} * 96 + 82) || material_index >= material_count ||
        !read(live_materials, wrapper + 0x120) || !live_materials) return false;

    const auto material = live_materials + uint64_t{material_index} * 0x80;
    if (evaluated.name() == "black_vr") {
        U header{}, label{};
        uint32_t magic{};
        if (!read(header, material) || !read(magic, header) || magic != 0x54414d46 ||
            !read(label, header + 8) || !material_name(label, shape.material)) return false;
        std::ranges::copy(std::string_view{"BlackVR"}, asset.model.begin());
        asset.shape = shape.ordinal;
        placement.base_uv = placement.ao_uv = {1, 0, 0, 1};
        return true;
    }
    const auto parameters = material_parameters(material);
    U label{};
    if (!parameters || parameters->count <= 64 || !read(label, parameters->resource + 8) ||
        !material_name(label, shape.material)) return false;

    if (shape.binding != HomeProbeFinishBinding::embedded) {
        std::array<char, 64> finish_name{};
        const auto finish = native_furniture_source::active_room_finish(material, parameters->resource, finish_name);
        std::string_view prefix = "RoomTexWall";
        if (shape.binding == HomeProbeFinishBinding::floor) prefix = "RoomTexFloor";
        else if (curtain) prefix = "RoomTexCurtain";
        else if (shape.binding == HomeProbeFinishBinding::stairs) prefix = "RoomTexStairs";
        if (!finish || !finish->starts_with(prefix)) return false;
        std::ranges::copy(*finish, asset.finish.begin());
    }
    if (shape.binding == HomeProbeFinishBinding::ceiling &&
        !read_home_probe_ceiling_finish(material, parameters->resource, asset.auxiliary_finish)) return false;
    if (shape.binding == HomeProbeFinishBinding::floor || shape.binding == HomeProbeFinishBinding::ceiling) {
        const auto ao = read_home_probe_floor_ao(material, parameters->resource);
        if (!ao) return false;
        asset.floor_ao = *ao;
    }

    TextureSrt base{}, ao{};
    if (!read_material_parameter(base, parameters->records + 32 * 63, parameters->values, "tex_srt0", 30, 0x184) ||
        !read_material_parameter(ao, parameters->records + 32 * 64, parameters->values, "tex_srt1", 30, 0x19c)) return false;
    const auto base_rows = vr_moon_texture_transform(base), ao_rows = vr_moon_texture_transform(ao);
    if (!base_rows || !ao_rows) return false;

    std::ranges::copy(evaluated.name(), asset.model.begin());
    asset.shape = shape.ordinal;
    placement.base_uv = home_probe_uv_columns(*base_rows);
    placement.ao_uv = home_probe_uv_columns(*ao_rows);
    placement.uv_translation = {(*base_rows)[0][2], (*base_rows)[1][2], (*ao_rows)[0][2], (*ao_rows)[1][2]};
    return true;
}

inline void add_home_probe_placement(native_scene::EvaluatedHomeProbeLayout& layout,
                                     const native_scene::HomeRoomProbeAssetRef& asset,
                                     native_scene::HomeRoomProbePlacement placement) {
    const auto entry = std::ranges::find(layout.assets, asset);
    placement.asset = static_cast<uint32_t>(entry - layout.assets.begin());
    if (entry == layout.assets.end()) layout.assets.push_back(asset);
    layout.placements.push_back(placement);
}

inline void add_home_probe_shell_shapes(native_scene::EvaluatedHomeProbeLayout& layout, U wrapper,
                                       const native_models::EvaluatedModel& evaluated, const Affine& transform,
                                       std::span<const NativeSceneLiveBone> palette = {}) {
    using namespace native_scene;
    const auto matches = [&](const HomeProbeShellShape& spec) {
        if (spec.model == "RoomMdlCeling")
            return home_room_probe_model_size(evaluated.name(), spec.model) == layout.room_size;
        return spec.model == evaluated.name();
    };
    if (std::ranges::none_of(home_probe_shell_shapes, matches)) return;
    uint16_t count{};
    if (!read(count, evaluated.resource + 106)) return;
    const auto visibility = read_visibility(wrapper, evaluated.resource, count);
    if (!visibility) return;
    for (const auto& spec : home_probe_shell_shapes) {
        if (!matches(spec) || spec.shape.ordinal >= count ||
            !visibility->visible(spec.shape.ordinal)) continue;
        HomeRoomProbeAssetRef asset{};
        HomeRoomProbePlacement placement{.world_from_model = transform};
        if (!read_home_probe_material(wrapper, evaluated, spec.shape, asset, placement)) continue;
        if (spec.shape.binding == HomeProbeFinishBinding::curtain) {
            if (palette.size() != home_room_probe_curtain_bones ||
                layout.bone_palette.size() + palette.size() > max_home_room_probe_bones) continue;
            placement.palette_offset = static_cast<uint32_t>(layout.bone_palette.size());
            for (const auto& bone : palette) std::ranges::copy(bone.model, layout.bone_palette.emplace_back().begin());
        }
        add_home_probe_placement(layout, asset, placement);
    }
}

inline std::optional<native_scene::EvaluatedHomeProbeLayout> read_home_room_probe_layout(uint64_t source) {
    using namespace native_scene;
    std::lock_guard guard(lock);
    const auto& frame = frames[source % frames.size()];
    if (frame.id != source || !frame.floor || frame.conflicting_interiors() || !frame.facility_name.empty()) return {};

    EvaluatedHomeProbeLayout layout;
    bool wall = false;
    // Use the evaluated shell roster before append() hides the wall nearest the main camera.
    for (const auto& [wrapper, shell] : frame.room_shells) {
        const auto evaluated = native_models::read(wrapper);
        if (!evaluated) return {};
        add_home_probe_shell_shapes(layout, wrapper, *evaluated, shell.transform, shell.palette);
        const auto size = home_room_probe_model_size(evaluated->name(), "RoomMdlFloor");
        const auto shape = size ? home_room_probe_floor_shape(*size) : home_probe_wall_shape(evaluated->name());
        if (!shape) continue;
        if (std::ranges::find(shell.surfaces, *shape, &RoomShellPose::Surface::shape) == shell.surfaces.end()) return {};

        HomeRoomProbeAssetRef asset{};
        HomeRoomProbePlacement placement{.world_from_model = shell.transform};
        const HomeProbeShape surface{*shape, size ? "mDummyFloor" : "mDummyWall",
                                    size ? HomeProbeFinishBinding::floor : HomeProbeFinishBinding::wall};
        if (!read_home_probe_material(wrapper, *evaluated, surface, asset, placement)) return {};
        if (size) {
            if (layout.floor_owner) return {};
            layout.floor_owner = wrapper;
            layout.room_size = *size;
        } else wall = true;

        add_home_probe_placement(layout, asset, placement);
    }
    if (!layout.floor_owner || !wall) return {};
    for (const auto& [wrapper, transform] : frame.home_probe_extras)
        if (!frame.room_shells.contains(wrapper))
            if (const auto evaluated = native_models::read(wrapper))
                add_home_probe_shell_shapes(layout, wrapper, *evaluated, transform);
    return layout;
}

inline std::optional<native_scene::HomeRoomProbeScene> publish_home_room_probe(
    uint64_t source, const std::optional<native_scene::IndoorLighting>& lighting,
    const std::optional<native_scene::IndoorSurfaceEnvironment>& environment) {
    return native_scene::home_room_probe_publisher().publish(source, read_home_room_probe_layout(source), lighting,
                                                            environment, native_scene::room_probe_illuminance_latch());
}

#endif

}  // namespace native_room_live
