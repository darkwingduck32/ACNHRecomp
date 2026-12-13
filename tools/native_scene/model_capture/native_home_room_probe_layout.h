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

inline bool read_home_probe_finish(U wrapper, const native_models::EvaluatedModel& evaluated,
                                   uint16_t shape, bool floor, native_scene::HomeRoomProbeAssetRef& asset,
                                   native_scene::HomeRoomProbePlacement& placement) {
    using namespace native_scene;
    if (evaluated.bone_count != 1) return false;
    uint16_t shape_count{}, material_count{}, material_index{};
    U shape_table{}, live_materials{};
    if (!read(shape_count, evaluated.resource + 106) || shape >= shape_count ||
        !read(material_count, evaluated.resource + 108) || !material_count ||
        !read(shape_table, evaluated.resource + 40) || !shape_table ||
        !read(material_index, shape_table + uint64_t{shape} * 96 + 82) || material_index >= material_count ||
        !read(live_materials, wrapper + 0x120) || !live_materials) return false;

    const auto material = live_materials + uint64_t{material_index} * 0x80;
    const auto parameters = material_parameters(material);
    U label{};
    if (!parameters || parameters->count <= 64 || !read(label, parameters->resource + 8) ||
        !material_name(label, floor ? "mDummyFloor" : "mDummyWall")) return false;

    std::array<char, 64> finish_name{};
    const auto finish = native_furniture_source::active_room_finish(material, parameters->resource, finish_name);
    if (!finish || !finish->starts_with(floor ? "RoomTexFloor" : "RoomTexWall")) return false;

    TextureSrt base{}, ao{};
    if (!read_material_parameter(base, parameters->records + 32 * 63, parameters->values, "tex_srt0", 30, 0x184) ||
        !read_material_parameter(ao, parameters->records + 32 * 64, parameters->values, "tex_srt1", 30, 0x19c)) return false;
    const auto base_rows = vr_moon_texture_transform(base), ao_rows = vr_moon_texture_transform(ao);
    if (!base_rows || !ao_rows) return false;

    std::ranges::copy(evaluated.name(), asset.model.begin());
    std::ranges::copy(*finish, asset.finish.begin());
    asset.shape = shape;
    const auto columns = [](const auto& rows) -> HomeRoomProbeRow {
        return {rows[0][0], rows[1][0], rows[0][1], rows[1][1]};
    };
    placement.base_uv = columns(*base_rows);
    placement.ao_uv = columns(*ao_rows);
    placement.uv_translation = {(*base_rows)[0][2], (*base_rows)[1][2], (*ao_rows)[0][2], (*ao_rows)[1][2]};
    return true;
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
        const auto size = home_probe_room_size(evaluated->name());
        const auto shape = home_probe_finish_shape(evaluated->name(), size.has_value());
        if (!shape) continue;
        if (std::ranges::find(shell.surfaces, *shape, &RoomShellPose::Surface::shape) == shell.surfaces.end()) return {};

        HomeRoomProbeAssetRef asset{};
        HomeRoomProbePlacement placement{.world_from_model = shell.transform};
        if (!read_home_probe_finish(wrapper, *evaluated, *shape, size.has_value(), asset, placement)) return {};
        if (size) {
            if (layout.floor_owner) return {};
            layout.floor_owner = wrapper;
            layout.room_size = *size;
        } else wall = true;

        const auto entry = std::ranges::find(layout.assets, asset);
        placement.asset = static_cast<uint32_t>(entry - layout.assets.begin());
        if (entry == layout.assets.end()) layout.assets.push_back(asset);
        layout.placements.push_back(placement);
    }
    if (!layout.floor_owner || !wall) return {};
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
