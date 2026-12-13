// Included after room_probe_vulkan.inc for the position-only draw layout.

void OffscreenRenderer::Impl::register_home_room_probe_black(const RoomProbeProxySource& source) {
    constexpr std::array<float, 4> opaque_black{0.f, 0.f, 0.f, 1.f};
    constexpr size_t original_black_indices = 2160;
    if (!valid_room_probe_source(source) || source.color != opaque_black ||
        source.indices.size() != original_black_indices)
        throw std::invalid_argument("invalid native home probe BlackVR source");
    if (!home_room_probe_black_.geometry.handle) upload_room_probe_proxy(home_room_probe_black_, source);
}

std::optional<HomeRoomProbeIndexRange> OffscreenRenderer::Impl::resolve_home_room_probe_black(
    const HomeRoomProbeAssetRef& asset, const std::array<float, 12>& world_from_model) const {
    constexpr HomeRoomProbeAssetRef black_vr{.model = {'B', 'l', 'a', 'c', 'k', 'V', 'R'}};
    if (asset != black_vr || !home_room_probe_black_.geometry.handle || !finite_room_probe_values(world_from_model))
        return {};
    return HomeRoomProbeIndexRange{0, 0, home_room_probe_black_.index_count, world_from_model};
}

bool OffscreenRenderer::Impl::prepare_home_room_probe_black(VkRenderPass pass) {
    if (!pass || !home_room_probe_black_.geometry.handle) return false;
    if (!home_room_probe_black_pipeline_.handle) {
        // BlackVR draws opaque front faces with read-only LEQUAL depth.
        create_room_probe_proxy_pipeline(home_room_probe_black_pipeline_, pass, VK_FALSE);
        home_room_probe_black_pass_ = pass;
    }
    return home_room_probe_black_pass_ == pass;
}

void OffscreenRenderer::Impl::record_home_room_probe_black(VkCommandBuffer command,
                                                          const HomeRoomProbeIndexRange& range,
                                                          const HomeRoomProbeClip& clip_from_world) {
    constexpr VkDeviceSize start = 0;
    const auto& geometry = home_room_probe_black_;
    const auto& program = home_room_probe_black_pipeline_;
    const RoomProbeDraw draw{clip_from_world, range.world_from_model, geometry.color};
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, program.handle);
    vkCmdBindVertexBuffers(command, 0, 1, &geometry.geometry.handle, &start);
    vkCmdBindIndexBuffer(command, geometry.geometry.handle, geometry.index_offset, VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(command, program.layout, room_probe_stages, 0, sizeof(draw), &draw);
    vkCmdDrawIndexed(command, range.index_count, 1, range.first_index, 0, 0);
}
