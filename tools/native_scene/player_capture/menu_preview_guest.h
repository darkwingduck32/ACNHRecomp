#pragma once

namespace native_menu_preview {

using namespace native_player_live;

struct Camera {
    std::array<float, 12> view{};
    std::array<float, 16> projection{};
};

// The title's secondary Wardrobe scene owns a render bank with a separate view
// and projection. The primary room bank has a different layer mask and weight.
inline std::optional<Camera> wardrobe_camera(U renderer) {
    const auto count = value_at<uint32_t>(renderer, 0x108);
    const U bank = value_at<U>(renderer, 0x110);
    if (!count || count > 64 || !bank || value_at<uint16_t>(bank, 0x3c8) != 0x033f ||
        value_at<float>(bank, 0x14) != 1.f) return {};
    const U state = value_at<U>(bank, 0x18);
    Camera result;
    const auto finite = [](float element) { return std::isfinite(element); };
    if (!state || !read_metadata(result.view.data(), state, sizeof(result.view)) ||
        !read_metadata(result.projection.data(), state + 0xc0, sizeof(result.projection)) ||
        !std::ranges::all_of(result.view, finite) || !std::ranges::all_of(result.projection, finite) ||
        result.projection[0] <= 0.f || result.projection[5] <= 0.f) return {};
    return result;
}

#ifdef NX_LIVE_EQUIPMENT_ASSETS

inline Owner attachment(const Owner& preview, U table, U slot) {
    const auto handle = snapshot_equipment_handle(preview.component, slot);
    if (!handle || !table) return {};
    const U actor = snapshot_actor(table, handle);
    const U component = value_at<U>(actor, 0x60);
    const U body = value_at<U>(actor, 0x68);
    const U assembly = value_at<U>(component, 0x1150);
    if (!actor || !component || !body || !assembly || value_at<U>(component, 0x48) != actor) return {};
    return {preview.resident, actor, component, body, assembly, preview.resident_handle, handle};
}

inline void append_wardrobe_equipment(U frame, U base, const Owner& preview, U table,
                                      native_scene::MenuModelPreview& output) {
    for (const auto& slot : equipped_slots) {
        if (slot.kind != AssetKind::clothing || !streamed(slot)) continue;
        const auto owner = attachment(preview, table, slot.offset);
        const auto count = value_at<int32_t>(owner.assembly, 0x30);
        const auto entries = value_at<U>(owner.assembly, 0x38);
        const U type = value_at<U>(owner.actor) - base;
        if (!entries || count <= 0 || count > 32 ||
            (type != slot.primary_type && type != slot.secondary_type)) continue;
        const auto item = value_at<uint32_t>(value_at<U>(owner.actor, 0x228));
        if (!item || item >= 0xfffdu) continue;

        for (int32_t index = 0; index < count; ++index) {
            const auto model = value_at<U>(value_at<U>(entries, 8 * index));
            const auto name = model_name(model);
            if (!matches(name.view(), slot)) continue;
            EquipmentPose pose{.frame = frame, .model = model, .type = type, .item = item, .owner = owner};
            if (!read_equipment_bones(pose, model)) continue;
            std::optional<uint32_t> reference;
            if (name.view() == native_scene::asset_channel::custom_shirt) {
                const auto design = native_furniture_source::active_shirt_design(model, value_at<U>(model, 0xd8));
                reference = native_design_source::shirt_reference(design, item, pose.count);
            } else {
                const auto color = slot.category == "cap" ? headwear_color(model) : std::nullopt;
                reference = native_furniture_source::equipped_reference(slot.kind, slot.category, name.view(), item,
                                                                       pose.count, color);
            }
            if (reference)
                append_equipment_instance(pose, *reference, output.instances, output.palette_offsets, output.bone_palette);
        }
    }

    const auto hair = attachment(preview, table, hair_slot);
    if (value_at<U>(hair.actor) != base + hair_type) return;
    if (const auto pose = read_hair_pose(frame, hair)) {
        const auto name = model_name(pose->equipment.model);
        if (const auto reference = native_furniture_source::hair_reference(name.view(), pose->equipment.count,
                pose->coverage, pose->color, pose->scalp_colors))
            append_equipment_instance(pose->equipment, *reference, output.instances, output.palette_offsets,
                                      output.bone_palette);
    }
}

inline std::optional<native_scene::MenuModelPreview> wardrobe_model(U frame, U base,
                                                                  const std::array<float, 16>& camera) {
    if (!enabled() || !clothing_enabled()) return {};
    Owner owner;
    {
        std::lock_guard guard(poses_lock);
        const auto& lane = preview_owners[frame % preview_owners.size()];
        if (lane.frame != frame || lane.conflicting) return {};
        owner = lane.owner;
    }
    const U table = native_player_capture::actor_table(base);
    if (!table || !owner.actor || value_at<U>(owner.actor) != base + menu_preview_actor_type ||
        value_at<uint32_t>(owner.actor, 0x230) != owner.actor_handle ||
        value_at<U>(owner.actor, 0x60) != owner.component ||
        value_at<U>(owner.component, 0x1150) != owner.assembly) return {};
    const auto& spec = actor_parts[0];
    const U model = select_model(owner.assembly, spec.name);
    if (!model || spec.bind.empty()) return {};
    Pose body;
    uint8_t skin = 0;
    if (!copy_pose(body, owner, model, spec) ||
        !read_metadata(&skin, owner.component + 0xc1b0, sizeof(skin))) return {};
    const auto reference = native_furniture_source::resident_skin_reference(skin);
    if (!reference) return {};

    native_scene::MenuModelPreview output{.camera = camera};
    NativeSceneLiveInstance instance{*reference, {1, 1, 1, 1}, {}};
    std::ranges::copy(identity, instance.model);
    output.instances.push_back(instance);
    output.palette_offsets.push_back(0);
    for (size_t i = 0; i < spec.bind.size(); ++i)
        std::ranges::copy(body.palette[i], output.bone_palette.emplace_back().model);
    const native_player_capture::Resident subject{table, owner.actor, owner.actor_handle};
    append_socks(frame, base, body, skin, instance, 0, output.instances, output.palette_offsets, &subject);
#ifdef NX_PLAYER_CATALOG_STREAM_FACES
    uint8_t iris = 0;
    const auto iris_selector = read_metadata(&iris, owner.component + 0xc1ab, sizeof(iris)) ?
        std::optional(iris) : std::nullopt;
    append_faces(body, skin, instance, 0, output.instances, output.palette_offsets, iris_selector);
#endif
    append_wardrobe_equipment(frame, base, owner, table, output);
    if (native_capture::frame() != frame || !native_scene::frame_stream::valid_menu_preview(output)) return {};
    return output;
}

#endif

}  // namespace native_menu_preview
