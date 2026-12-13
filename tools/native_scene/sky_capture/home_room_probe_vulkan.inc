namespace {

// The measured cube writes opaque window frames and curtains first, then the room
// finish and landing depth, the depth-read-only black enclosure, and finally glass.
int home_room_probe_draw_order(const HomeRoomProbeAssetRef& asset) {
    const auto model = home_room_probe_name(asset.model);
    if (model == "RoomMdlWindowSquareCrossWood03") return asset.shape == 1 ? 0 : 13;
    if (model == "RoomMdlCurtainNml") return 1;
    if (model == "RoomMdlEntranceNml2m") {
        if (asset.shape == 4) return 2;
        return asset.shape == 0 ? 6 : 9;
    }
    if (model == "RoomMdlWindowWallSquare2m") return 3;
    if (model.starts_with("RoomMdlCeling")) return 5;
    if (model.starts_with("RoomMdlFloor")) return 7;
    if (model == "RoomMdlEntranceBothCover") return 8;
    if (model == "RoomMdlStairsNml") return 10;
    if (model == room_environment::archive) return 11;
    if (model == "BlackVR") return 12;
    return 4;
}

}  // namespace

void OffscreenRenderer::Impl::record_home_room_probe(const HomeRoomProbeScene* scene, uint64_t source_frame,
                                                     RenderReport& report) {
    const auto work = home_room_probe_cycle_.next(scene, source_frame, [&](const HomeRoomProbeScene& requested) {
        std::vector<const HomeRoomProbePlacement*> ordered;
        ordered.reserve(requested.placements.size());
        for (const auto& placed : requested.placements) ordered.push_back(&placed);
        std::ranges::stable_sort(ordered, {}, [&](const auto* placed) {
            return home_room_probe_draw_order(requested.assets[placed->asset]);
        });

        std::vector<HomeRoomProbeRange> ready;
        decltype(home_room_probe_draws_) draws;
        ready.reserve(ordered.size());
        draws.reserve(ordered.size());
        for (const auto* placement : ordered) {
            const auto& placed = *placement;
            const auto& asset = requested.assets[placed.asset];
            const auto kind = home_room_probe_asset_kind(asset);
            if (kind == HomeRoomProbeAssetKind::black) {
                const auto geometry = resolve_home_room_probe_black(asset, placed.world_from_model);
                if (!geometry) return false;
                draws.emplace_back(*geometry);
                continue;
            }
            const HomeRoomProbeSurfaceKey key{std::string(home_room_probe_name(asset.model)),
                std::string(home_room_probe_name(asset.finish)), asset.shape, requested.room_size, asset.floor_ao};
            const auto geometry = [&] {
                if (kind == HomeRoomProbeAssetKind::environment)
                    return resolve_home_room_probe_environment(asset.environment_binding, placed.world_from_model);
                if (kind == HomeRoomProbeAssetKind::shell)
                    return resolve_home_room_probe_shell({key, std::string(home_room_probe_name(asset.auxiliary_finish))}, placed.world_from_model);
                return resolve_home_room_probe_surface(key, placed.world_from_model);
            }();
            if (!geometry) return false;
            draws.emplace_back(ready.size());
            auto& range = ready.emplace_back(*geometry, placed.base_uv, placed.ao_uv, placed.uv_translation);
            range.environment_controls = placed.environment_controls;
            if (placed.palette_offset != UINT32_MAX) {
                const auto first = requested.bone_palette.begin() + placed.palette_offset;
                range.skin_palette.assign(first, first + home_room_probe_curtain_bones);
            }
        }
        home_room_probe_ranges_ = std::move(ready);
        home_room_probe_draws_ = std::move(draws);
        return true;
    });
    if (!work) return;
    const auto& building = home_room_probe_cycle_.building();
    if (!home_room_probe_cube_) {
        auto cube = std::make_unique<ParkProbeCube>(physical_, device_);
        home_room_probe_atlas_ = std::make_unique<ParkProbeAtlas>(
            device_, physical_, cube->sampled_cube(), VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
        home_room_probe_cube_ = std::move(cube);
    }
    const auto stages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    if (work->filtering()) {
        home_room_probe_atlas_->record(commands_, work->slot, home_room_probe_cycle_.initialized(work->slot), stages,
                                      building.illuminance.base, building.illuminance.diffuse);
        report.home_room_probe_atlas_updated = true;
        report.home_room_probe_writer_draws = static_cast<uint32_t>(home_room_probe_draws_.size());
    } else {
        const auto active = home_room_probe_cycle_.active_slot();
        const auto prior = active ? home_room_probe_atlas_->sampled(*active) : VkDescriptorImageInfo{};
        const auto pass = home_room_probe_cube_->render_pass();
        if ((!home_room_probe_ranges_.empty() &&
             !prepare_home_room_probe_face(pass, home_room_probe_ranges_, prior, building.lighting, building.environment, building.eye)) ||
            (home_room_probe_draws_.size() != home_room_probe_ranges_.size() && !prepare_home_room_probe_black(pass)))
            throw std::logic_error("a decoded home room probe face could not be prepared");
        home_room_probe_cube_->record_face(commands_, work->face, [&](VkCommandBuffer command) {
            const auto& clip = building.faces[work->face];
            VkPipeline bound{};
            for (const auto& draw : home_room_probe_draws_) {
                if (const auto* index = std::get_if<size_t>(&draw)) {
                    record_home_room_probe_draw(command, home_room_probe_ranges_[*index], clip, *index, bound);
                } else {
                    record_home_room_probe_black(command, std::get<HomeRoomProbeIndexRange>(draw), clip);
                    bound = {};
                }
            }
        });
        report.home_room_probe_face = work->face;
    }
    home_room_probe_cycle_.recorded(*work);
}
