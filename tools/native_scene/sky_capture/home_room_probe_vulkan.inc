void OffscreenRenderer::Impl::record_home_room_probe(const HomeRoomProbeScene* scene, uint64_t source_frame,
                                                     RenderReport& report) {
    const auto work = home_room_probe_cycle_.next(scene, source_frame, [&](const HomeRoomProbeScene& requested) {
        std::vector<HomeRoomProbeRange> ready;
        ready.reserve(requested.placements.size());
        for (const auto& placed : requested.placements) {
            const auto& asset = requested.assets[placed.asset];
            const HomeRoomProbeSurfaceKey key{std::string(home_room_probe_name(asset.model)),
                                              std::string(home_room_probe_name(asset.finish)),
                                              asset.shape, requested.room_size};
            const auto geometry = resolve_home_room_probe_surface(key, placed.world_from_model);
            if (!geometry) return false;
            ready.push_back({*geometry, placed.base_uv, placed.ao_uv, placed.uv_translation});
        }
        home_room_probe_ranges_ = std::move(ready);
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
    } else {
        const auto active = home_room_probe_cycle_.active_slot();
        const auto prior = active ? home_room_probe_atlas_->sampled(*active) : VkDescriptorImageInfo{};
        if (!prepare_home_room_probe_face(home_room_probe_cube_->render_pass(), home_room_probe_ranges_, prior,
                                          building.lighting, building.environment, building.eye))
            throw std::logic_error("a decoded home room probe face could not be prepared");
        home_room_probe_cube_->record_face(commands_, work->face, [&](VkCommandBuffer command) {
            record_home_room_probe_face(command, home_room_probe_ranges_, building.faces[work->face]);
        });
        report.home_room_probe_face = work->face;
    }
    home_room_probe_cycle_.recorded(*work);
}
