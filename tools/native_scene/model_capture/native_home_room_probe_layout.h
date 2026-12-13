#pragma once

#include "home_room_probe_source.h"

#include <charconv>

namespace native_room_live {

#ifdef NX_LIVE_FURNITURE

inline std::optional<std::array<uint16_t, 2>> home_probe_room_size(std::string_view model) {
    constexpr std::string_view floor_prefix = "RoomMdlFloor";
    if (!model.starts_with(floor_prefix)) return {};
    const auto layout = model.substr(floor_prefix.size());
    const auto split = layout.find('x');
    if (split == layout.npos) return {};
    std::array<uint16_t, 2> size{};
    const auto* end = layout.data() + layout.size();
    const auto* middle = layout.data() + split;
    const auto width = std::from_chars(layout.data(), middle, size[0]);
    const auto depth = std::from_chars(middle + 1, end, size[1]);
    if (width.ec != std::errc{} || width.ptr != middle || depth.ec != std::errc{} || depth.ptr != end || !size[0] || !size[1])
        return {};
    return size;
}

inline std::optional<uint16_t> home_probe_finish_shape(std::string_view model, bool floor) {
    if (floor || model == "RoomMdlWall") return 0;
    if (model == "RoomMdlWindowWallSquare2m") return 1;
    if (model == "RoomMdlEntranceNml2m") return 4;
    return {};
}

enum class HomeProbeFinishBinding { floor, wall, ceiling, curtain, embedded };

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
    {"RoomMdlCeling6x6", {0, "mDummyCeling", HomeProbeFinishBinding::ceiling}},
    {"RoomMdlEntranceNml2m", {0, "mDummyCeling", HomeProbeFinishBinding::ceiling}},
    {"RoomMdlEntranceNml2m", {1, "mDummyLanding", HomeProbeFinishBinding::wall}},
    {"RoomMdlEntranceBothCover", {0, "mDummyLanding", HomeProbeFinishBinding::embedded}},
    {"RoomMdlWindowSquareCrossWood03", {0, "mGlass", HomeProbeFinishBinding::embedded}},
    {"RoomMdlWindowSquareCrossWood03", {1, "mFrame", HomeProbeFinishBinding::embedded}},
    {"RoomMdlCurtainNml", {0, "mDummyCurtain", HomeProbeFinishBinding::curtain}},
    {"black_vr", {0, "VR_SkyDaytime00", HomeProbeFinishBinding::embedded}},
};

inline bool read_home_probe_ceiling_finish(U material, U header, native_scene::HomeRoomProbeName& destination) {
    uint8_t count{};
    U names{};
    if (!read(count, header + 157) || count > 32 || !read(names, header + 48) || !names) return false;
    for (size_t slot = 0; slot < count; ++slot) {
        U label{};
        if (!read(label, names + slot * sizeof(U))) return false;
        if (!material_name(label, "mDummyCeling_Nrm")) continue;
        const auto texture = native_furniture_source::active_texture(material, slot);
        if (!texture || !read(label, texture + 0x60)) return false;
        std::array<char, 64> buffer{};
        const auto name = native_furniture_source::room_texture_name(label, buffer);
        if (!name.starts_with("RoomTexCeling") || !name.ends_with("_Nrm")) return false;
        std::ranges::copy(name.substr(0, name.size() - 4), destination.begin());
        return true;
    }
    return false;
}

inline bool read_home_probe_material(U wrapper, const native_models::EvaluatedModel& evaluated,
                                     HomeProbeShape shape, native_scene::HomeRoomProbeAssetRef& asset,
                                     native_scene::HomeRoomProbePlacement& placement) {
    using namespace native_scene;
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
        const auto prefix = curtain ? "RoomTexCurtain" :
                            shape.binding == HomeProbeFinishBinding::floor ? "RoomTexFloor" : "RoomTexWall";
        if (!finish || !finish->starts_with(prefix)) return false;
        std::ranges::copy(*finish, asset.finish.begin());
    }
    if (shape.binding == HomeProbeFinishBinding::ceiling &&
        !read_home_probe_ceiling_finish(material, parameters->resource, asset.auxiliary_finish)) return false;

    TextureSrt base{}, ao{};
    if (!read_material_parameter(base, parameters->records + 32 * 63, parameters->values, "tex_srt0", 30, 0x184) ||
        !read_material_parameter(ao, parameters->records + 32 * 64, parameters->values, "tex_srt1", 30, 0x19c)) return false;
    const auto base_rows = vr_moon_texture_transform(base), ao_rows = vr_moon_texture_transform(ao);
    if (!base_rows || !ao_rows) return false;

    std::ranges::copy(evaluated.name(), asset.model.begin());
    asset.shape = shape.ordinal;
    const auto columns = [](const auto& rows) -> HomeRoomProbeRow {
        return {rows[0][0], rows[1][0], rows[0][1], rows[1][1]};
    };
    placement.base_uv = columns(*base_rows);
    placement.ao_uv = columns(*ao_rows);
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
    if (std::ranges::find(home_probe_shell_shapes, evaluated.name(), &HomeProbeShellShape::model) ==
        std::end(home_probe_shell_shapes)) return;
    uint16_t count{};
    if (!read(count, evaluated.resource + 106)) return;
    const auto visibility = read_visibility(wrapper, evaluated.resource, count);
    if (!visibility) return;
    for (const auto& spec : home_probe_shell_shapes) {
        if (spec.model != evaluated.name() || spec.shape.ordinal >= count ||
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
        const auto size = home_probe_room_size(evaluated->name());
        const auto shape = home_probe_finish_shape(evaluated->name(), size.has_value());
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
