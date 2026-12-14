// Included from render.cpp after OffscreenRenderer::Impl is defined.

namespace {
struct RoomProbeDraw {
    std::array<std::array<float, 4>, 4> clip_from_world;
    std::array<float, 12> world_from_model;
    std::array<float, 4> color;
};
static_assert(sizeof(RoomProbeDraw) == 128 && offsetof(RoomProbeDraw, color) == 112);
constexpr VkShaderStageFlags room_probe_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
}

void OffscreenRenderer::Impl::register_room_probe_proxy(RoomProbeProxyId id, const RoomProbeProxySource& source) {
    const auto* spec = room_probe_proxy_spec(id);
    if (!spec || !valid_room_probe_source(source)) throw std::invalid_argument("invalid native room probe proxy");
    auto& proxy = room_probe_proxies_[spec - room_probe_proxies.data()];
    if (!proxy.geometry.handle) upload_room_probe_proxy(proxy, source);
}

void OffscreenRenderer::Impl::upload_room_probe_proxy(RoomProxyGeometry& proxy, const RoomProbeProxySource& source) {
    const auto vertex_bytes = std::span(source.positions).size_bytes();
    const auto index_bytes = std::span(source.indices).size_bytes();
    Buffer buffer;
    try {
        create_buffer(buffer, vertex_bytes + index_bytes,
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        void* mapped = nullptr;
        check(vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory (room probe proxy)");
        std::memcpy(mapped, source.positions.data(), vertex_bytes);
        std::memcpy(static_cast<std::byte*>(mapped) + vertex_bytes, source.indices.data(), index_bytes);
        vkUnmapMemory(device_, buffer.memory);
    } catch (...) {
        destroy_buffer(buffer);
        throw;
    }
    proxy = {buffer, vertex_bytes, static_cast<uint32_t>(source.indices.size()), source.color};
}

void OffscreenRenderer::Impl::create_room_probe_proxy_pipeline(Pipeline& program, VkRenderPass pass,
                                                              VkBool32 write_depth) {
    try {
        program.vertex = create_shader(room_probe_proxy_vert_spv);
        program.fragment = create_shader(room_probe_proxy_frag_spv);
        const std::array stages{
            VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = program.vertex, .pName = "main"},
            VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = program.fragment, .pName = "main"},
        };
        const VkPushConstantRange push{room_probe_stages, 0, sizeof(RoomProbeDraw)};
        const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
        check(vkCreatePipelineLayout(device_, &layout, nullptr, &program.layout), "vkCreatePipelineLayout (room probe)");
        const VkVertexInputBindingDescription binding{0, sizeof(std::array<float, 3>), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription position{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
        const VkPipelineVertexInputStateCreateInfo vertices{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &binding,
            .vertexAttributeDescriptionCount = 1, .pVertexAttributeDescriptions = &position};
        const VkPipelineInputAssemblyStateCreateInfo input{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        constexpr float size = ParkProbeCube::face_size;
        const VkViewport viewport{0, 0, size, size, 0, 1};
        const VkRect2D scissor{{0, 0}, {ParkProbeCube::face_size, ParkProbeCube::face_size}};
        const VkPipelineViewportStateCreateInfo view{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
        const VkPipelineRasterizationStateCreateInfo raster{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_BACK_BIT,
            .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.f};
        const VkPipelineMultisampleStateCreateInfo samples{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        const VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = VK_TRUE, .depthWriteEnable = write_depth, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
        const VkPipelineColorBlendAttachmentState writing{.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
        const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1, .pAttachments = &writing};
        const VkGraphicsPipelineCreateInfo graphics{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount = static_cast<uint32_t>(stages.size()), .pStages = stages.data(), .pVertexInputState = &vertices,
            .pInputAssemblyState = &input, .pViewportState = &view, .pRasterizationState = &raster,
            .pMultisampleState = &samples, .pDepthStencilState = &depth, .pColorBlendState = &blend,
            .layout = program.layout, .renderPass = pass};
        check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &graphics, nullptr, &program.handle),
              "vkCreateGraphicsPipelines (room probe)");
    } catch (...) {
        destroy_pipeline(program);
        program = {};
        throw;
    }
}

void OffscreenRenderer::Impl::create_room_probe_pipeline() {
    create_room_probe_proxy_pipeline(room_probe_pipeline_, room_probe_cube_->render_pass(), VK_TRUE);
}

void OffscreenRenderer::Impl::record_room_probe(const std::optional<RoomProbeFrame>& frame, uint64_t source_frame,
                                                 RenderReport& report) {
    const bool available = frame && std::ranges::all_of(room_probe_proxies_, [](const auto& proxy) {
        return proxy.geometry.handle != VK_NULL_HANDLE;
    });
    const auto work = room_probe_cycle_.next(frame, available, source_frame);
    if (work) {
        const auto& building = room_probe_cycle_.building();
        if (!room_probe_cube_) {
            auto cube = std::make_unique<ParkProbeCube>(physical_, device_);
            room_probe_atlas_ = std::make_unique<ParkProbeAtlas>(
                device_, physical_, cube->sampled_cube(), VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
            room_probe_cube_ = std::move(cube);
        }
        if (work->filtering()) {
            room_probe_atlas_->record(commands_, work->slot, room_probe_cycle_.initialized(work->slot),
                                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                      building.illuminance.base, building.illuminance.diffuse);
            report.room_probe_atlas_updated = true;
        } else {
            if (!room_probe_pipeline_.handle) create_room_probe_pipeline();
            const auto camera = make_park_probe_projection(work->face, building.eye, 1.f, 10000.f);
            if (!camera) throw std::invalid_argument("invalid native room probe face projection");
            room_probe_cube_->record_face(commands_, work->face, [&](VkCommandBuffer command) {
                constexpr VkDeviceSize start = 0;
                vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, room_probe_pipeline_.handle);
                for (size_t i = 0; i < building.placements.size(); ++i) {
                    const auto& proxy = room_probe_proxies_[i];
                    const RoomProbeDraw draw{*camera, building.placements[i].transform, proxy.color};
                    vkCmdBindVertexBuffers(command, 0, 1, &proxy.geometry.handle, &start);
                    vkCmdBindIndexBuffer(command, proxy.geometry.handle, proxy.index_offset, VK_INDEX_TYPE_UINT32);
                    vkCmdPushConstants(command, room_probe_pipeline_.layout, room_probe_stages, 0, sizeof(draw), &draw);
                    vkCmdDrawIndexed(command, proxy.index_count, 1, 0, 0, 0);
                }
            });
            report.room_probe_face = work->face;
        }
        room_probe_cycle_.recorded(*work);
    }
    report.room_probe_atlas_ready = room_probe_cycle_.active_slot().has_value();
}
