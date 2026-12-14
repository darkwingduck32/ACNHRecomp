// Included from render.cpp after OffscreenRenderer::Impl is defined.

namespace {

constexpr uint32_t room_probe_opaque_pool_capacity = 128;

struct RoomProbeOpaqueVertex {
    std::array<float, 3> position, normal;
    std::array<float, 4> tangent;
    std::array<float, 2> uv;
};
static_assert(sizeof(RoomProbeOpaqueVertex) == 48);

struct RoomProbeWallVertex {
    RoomProbeOpaqueVertex opaque;
    std::array<float, 4> color;
};
static_assert(sizeof(RoomProbeWallVertex) == 64 && offsetof(RoomProbeWallVertex, color) == 48);

struct RoomProbeFenceVertex {
    RoomProbeOpaqueVertex opaque;
    std::array<float, 2> secondary_uv;
};
static_assert(sizeof(RoomProbeFenceVertex) == 56 && offsetof(RoomProbeFenceVertex, secondary_uv) == 48);

struct RoomProbeGrassVertex {
    std::array<float, 3> position, normal;
};
static_assert(sizeof(RoomProbeGrassVertex) == 24 && offsetof(RoomProbeGrassVertex, normal) == 12);
static_assert(sizeof(RoomProbeWindowVertex) == 20 && offsetof(RoomProbeWindowVertex, uv) == 12);
static_assert(offsetof(RoomProbeOpaqueDraw, probe_eye) == 112 && sizeof(RoomProbeOpaqueDraw) == 128);
constexpr VkShaderStageFlags room_probe_push_stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

constexpr uint32_t room_probe_vertex_stride(RoomProbeOpaqueProfile profile) {
    switch (profile) {
    case RoomProbeOpaqueProfile::wall_surface: return sizeof(RoomProbeWallVertex);
    case RoomProbeOpaqueProfile::wood_fence: return sizeof(RoomProbeFenceVertex);
    case RoomProbeOpaqueProfile::window_emission: return sizeof(RoomProbeWindowVertex);
    case RoomProbeOpaqueProfile::grass: return sizeof(RoomProbeGrassVertex);
    case RoomProbeOpaqueProfile::soil_road: return sizeof(RoomProbeGrassVertex);
    case RoomProbeOpaqueProfile::cliff_fringe: return sizeof(RoomProbeCliffFringeVertex);
    case RoomProbeOpaqueProfile::proc_grass: return sizeof(RoomProbeProcGrassVertex);
    case RoomProbeOpaqueProfile::grass_xlu: return sizeof(RoomProbeGrassXluVertex);
    default: return sizeof(RoomProbeOpaqueVertex);
    }
}

constexpr uint32_t room_probe_profile_bit(RoomProbeOpaqueProfile profile) {
    return 1u << static_cast<uint32_t>(profile);
}

bool valid_room_probe_prior(const VkDescriptorImageInfo& prior) {
    return prior.imageView && prior.sampler && (prior.imageLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
                                               prior.imageLayout == VK_IMAGE_LAYOUT_GENERAL);
}

bool room_probe_alpha_blend_supported(VkPhysicalDevice physical) {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(physical, ParkProbeCube::color_format, &properties);
    return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT) != 0;
}

bool exact_room_probe_sampler(const VkDescriptorImageInfo& a, const VkDescriptorImageInfo& b) {
    return a.imageView == b.imageView && a.sampler == b.sampler && a.imageLayout == b.imageLayout;
}

bool valid_room_probe_opaque_material(RoomProbeOpaqueAssetKey key, const RoomProbeOpaqueSource& source) {
    const auto& material = source.material;
    const auto& mesh = source.geometry;
    return valid_room_probe_opaque_profile(key, source) &&
        finite(std::array{material.fresnel_offset, material.ibl_albedo_brightness, material.environment_intensity,
                          material.inside_ao_multiply_intensity, material.game_fill_ratio, material.zprepass_alpha[0]}) &&
        finite(material.game_fill_color) && !mesh.positions.empty() && mesh.positions.size() <= UINT32_MAX &&
        !mesh.indices.empty() && mesh.indices.size() <= UINT32_MAX && mesh.indices.size() % 3 == 0 &&
        mesh.texcoords.size() == mesh.positions.size() && valid_surface_basis(mesh) &&
        std::ranges::all_of(mesh.positions, finite<3>) && std::ranges::all_of(mesh.texcoords, finite<2>) &&
        std::ranges::all_of(mesh.indices, [&](uint32_t index) { return index < mesh.positions.size(); });
}

bool valid_room_probe_opaque_lighting(const RoomProbeOpaqueLighting& lighting) {
    return finite(lighting.hemi_upper) && finite(lighting.hemi_lower) && finite(lighting.direct_radiance) &&
        finite(lighting.light_travel) && finite(lighting.probe_controls) && finite(lighting.diffuse_controls) &&
        finite(lighting.response_controls) && finite(lighting.atlas_rotation);
}

}  // namespace

RoomProbeOpaqueHandle OffscreenRenderer::Impl::register_room_probe_opaque(RoomProbeOpaqueAssetKey key,
    const RoomProbeOpaqueSource& source, const RoomProbeSubmeshes* submeshes) {
    if (key.archive.empty() || key.model.empty()) throw std::invalid_argument("unidentified native room probe asset");
    if (room_probe_window_section_index(key.archive, key.model, key.shape))
        throw std::invalid_argument("greenhouse window needs its original geometry and textures");
    auto& gpu = room_probe_opaque_;
    const auto identity = std::tuple{std::string(key.archive), std::string(key.model), key.shape};
    if (const auto existing = gpu.handles.find(identity); existing != gpu.handles.end()) {
        if (const auto extra = room_probe_extended_profile(key); extra && source.material.profile != *extra)
            throw std::invalid_argument("room probe source profile differs from the verified shape");
        return existing->second;
    }
    if (!valid_room_probe_opaque_material(key, source) || !supports_streamed_block_texture(source.albedo) ||
        !supports_streamed_block_texture(source.normal) || !supports_streamed_block_texture(source.mix))
        throw std::invalid_argument("invalid native opaque room probe source");
    if (!sampler_anisotropy_ || properties_.limits.maxSamplerAnisotropy < 4.f)
        throw std::runtime_error("opaque room probes require 4x anisotropy");
    if (gpu.assets.size() == invalid_room_probe_opaque_handle)
        throw std::length_error("native opaque room probe asset handle space exhausted");

    const auto& mesh = source.geometry;
    RoomProbeOpaqueGpuAsset asset{};
    asset.index_count = static_cast<uint32_t>(mesh.indices.size());
    const RoomProbeSubmeshes full_mesh{.index_count = asset.index_count};
    asset.geometry_radii = greenhouse_geometry_radii(mesh.indices, submeshes ? *submeshes : full_mesh,
        [&](uint32_t index) { return mesh.positions[index]; });
    asset.profile = source.material.profile;
    const bool wall = asset.profile == RoomProbeOpaqueProfile::wall_surface;
    const bool foliage = asset.profile == RoomProbeOpaqueProfile::cutout_foliage;
    const bool fence = asset.profile == RoomProbeOpaqueProfile::wood_fence;
    const auto vertex_stride = room_probe_vertex_stride(asset.profile);
    asset.index_offset = VkDeviceSize(mesh.positions.size()) * vertex_stride;
    const auto parameters = room_probe_wall_foliage_material(source.material);
    asset.material_size = wall || foliage ? sizeof(parameters) : sizeof(parameters.opaque);
    const auto handle = static_cast<RoomProbeOpaqueHandle>(gpu.assets.size());
    gpu.assets.reserve(gpu.assets.size() + 1);
    const auto entry = gpu.handles.emplace(identity, handle).first;
    bool recording = false;
    try {
        if (!gpu.textures) gpu.textures = std::make_unique<RoomProbeOpaqueTextures>(device_, physical_);
        create_buffer(asset.geometry, asset.index_offset + std::span(mesh.indices).size_bytes(),
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        void* mapped = nullptr;
        check(vkMapMemory(device_, asset.geometry.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "map opaque room probe geometry");
        auto* vertices = static_cast<std::byte*>(mapped);
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            const RoomProbeOpaqueVertex vertex{mesh.positions[i], mesh.surface_normals[i], mesh.surface_tangents[i], mesh.texcoords[i]};
            if (wall) {
                const RoomProbeWallVertex colored{vertex, source.vertex_colors[i]};
                std::memcpy(vertices + i * vertex_stride, &colored, sizeof(colored));
            } else if (fence) {
                const RoomProbeFenceVertex second_texture{vertex, source.secondary_texcoords[i]};
                std::memcpy(vertices + i * vertex_stride, &second_texture, sizeof(second_texture));
            } else {
                std::memcpy(vertices + i * vertex_stride, &vertex, sizeof(vertex));
            }
        }
        std::memcpy(vertices + asset.index_offset, mesh.indices.data(), std::span(mesh.indices).size_bytes());
        vkUnmapMemory(device_, asset.geometry.memory);
        create_buffer(asset.material, asset.material_size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        check(vkMapMemory(device_, asset.material.memory, 0, asset.material_size, 0, &mapped), "map opaque room probe material");
        std::memcpy(mapped, &parameters, asset.material_size);
        vkUnmapMemory(device_, asset.material.memory);

        wait_for_submission();
        check(vkResetCommandPool(device_, command_pool_, 0), "reset opaque room probe upload commands");
        const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        check(vkBeginCommandBuffer(commands_, &begin), "begin opaque room probe textures");
        recording = true;
        if (foliage) std::ranges::copy(gpu.textures->record_cutout_material(commands_, source), asset.maps.begin());
        else std::ranges::copy(gpu.textures->record_material(commands_, source), asset.maps.begin());
        submit_commands();
        gpu.textures->release_staging();
    } catch (...) {
        if (recording && !submission_unfinished_) vkResetCommandPool(device_, command_pool_, 0);
        destroy_buffer(asset.geometry);
        destroy_buffer(asset.material);
        gpu.handles.erase(entry);
        throw;
    }
    gpu.assets.push_back(std::move(asset));
    return handle;
}

bool OffscreenRenderer::Impl::room_probe_opaque_ready(std::span<const RoomProbeOpaqueRange> ranges) const {
    return std::ranges::all_of(ranges, [&](const RoomProbeOpaqueRange& range) {
        return range.handle < room_probe_opaque_.assets.size() &&
            valid_room_probe_opaque_range(range, room_probe_opaque_.assets[range.handle].index_count);
    });
}

void OffscreenRenderer::Impl::create_room_probe_opaque_pipelines(VkRenderPass pass, uint32_t requested) {
    auto& gpu = room_probe_opaque_;
    for (uint32_t slot = 0; slot < gpu.pipelines.size(); ++slot)
        if (gpu.pipelines[slot]) requested &= ~(1u << slot);
    if (!requested) return;

    const bool new_layout = !gpu.layout;
    std::array<VkShaderModule, 20> shaders{};
    decltype(gpu.pipelines) created{};
    try {
        if (new_layout) {
            std::array<VkDescriptorSetLayoutBinding, 9> bindings{};
            for (uint32_t i = 0; i < bindings.size(); ++i) {
                const bool uniform = i == 4 || i == 5;
                bindings[i] = {i, uniform ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                               1, uniform ? room_probe_push_stages : VkShaderStageFlags(VK_SHADER_STAGE_FRAGMENT_BIT), nullptr};
            }
            const VkDescriptorSetLayoutCreateInfo descriptors{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
            check(vkCreateDescriptorSetLayout(device_, &descriptors, nullptr, &gpu.descriptor_layout), "create opaque room probe descriptors");
            const VkPushConstantRange push{room_probe_push_stages, 0, sizeof(RoomProbeOpaqueDraw)};
            const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                .setLayoutCount = 1, .pSetLayouts = &gpu.descriptor_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
            check(vkCreatePipelineLayout(device_, &layout, nullptr, &gpu.layout), "create opaque room probe pipeline layout");
            create_buffer(gpu.lighting, sizeof(RoomProbeOpaqueLighting),
                          VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        }
        const auto shader_pair = [&](size_t pair, std::span<const uint32_t> vertex, std::span<const uint32_t> fragment) {
            shaders[pair] = create_shader(vertex);
            shaders[pair + 1] = create_shader(fragment);
        };
        if (requested & (room_probe_profile_bit(RoomProbeOpaqueProfile::room_surface) |
                         room_probe_profile_bit(RoomProbeOpaqueProfile::room_detail)))
            shader_pair(0, room_probe_opaque_vert_spv, room_probe_opaque_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::wall_surface))
            shader_pair(2, room_probe_wall_vert_spv, room_probe_wall_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::cutout_foliage))
            shader_pair(4, room_probe_foliage_vert_spv, room_probe_foliage_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::wood_fence))
            shader_pair(6, room_probe_wood_fence_vert_spv, room_probe_wood_fence_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::window_emission))
            shader_pair(8, room_probe_window_vert_spv, room_probe_window_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::grass))
            shader_pair(10, room_probe_grass_vert_spv, room_probe_grass_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::soil_road))
            shader_pair(12, room_probe_soil_road_vert_spv, room_probe_soil_road_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::cliff_fringe))
            shader_pair(14, room_probe_cliff_fringe_vert_spv, room_probe_cliff_fringe_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::proc_grass))
            shader_pair(16, room_probe_proc_grass_vert_spv, room_probe_proc_grass_frag_spv);
        if (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::grass_xlu))
            shader_pair(18, room_probe_grass_xlu_vert_spv, room_probe_grass_xlu_frag_spv);
        const std::array attributes{
            VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeOpaqueVertex, position)},
            VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeOpaqueVertex, normal)},
            VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RoomProbeOpaqueVertex, tangent)},
            VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RoomProbeOpaqueVertex, uv)},
            VkVertexInputAttributeDescription{4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(RoomProbeWallVertex, color)},
        };
        auto fence_attributes = attributes;
        fence_attributes.back() = {4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RoomProbeFenceVertex, secondary_uv)};
        const std::array window_attributes{
            VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeWindowVertex, position)},
            VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RoomProbeWindowVertex, uv)},
        };
        const std::array proc_grass_attributes{
            VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeProcGrassVertex, position)},
            VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeProcGrassVertex, normal)},
            VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32_SFLOAT, offsetof(RoomProbeProcGrassVertex, pin)},
        };
        const VkPipelineInputAssemblyStateCreateInfo primitive{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        constexpr float size = ParkProbeCube::face_size;
        const VkViewport viewport{0, 0, size, size, 0, 1};
        const VkRect2D scissor{{0, 0}, {ParkProbeCube::face_size, ParkProbeCube::face_size}};
        const VkPipelineViewportStateCreateInfo view{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
        const VkPipelineMultisampleStateCreateInfo samples{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        const VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
        const VkPipelineColorBlendAttachmentState output{.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
            VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
        constexpr VkSpecializationMapEntry detail_slot{0, 0, sizeof(uint32_t)};
        constexpr std::array profiles{RoomProbeOpaqueProfile::room_surface, RoomProbeOpaqueProfile::room_detail,
                                      RoomProbeOpaqueProfile::wall_surface, RoomProbeOpaqueProfile::cutout_foliage,
                                      RoomProbeOpaqueProfile::wood_fence, RoomProbeOpaqueProfile::window_emission,
                                      RoomProbeOpaqueProfile::grass, RoomProbeOpaqueProfile::soil_road,
                                      RoomProbeOpaqueProfile::cliff_fringe, RoomProbeOpaqueProfile::proc_grass,
                                      RoomProbeOpaqueProfile::grass_xlu};
        constexpr std::array shader_offsets{0u, 0u, 2u, 4u, 6u, 8u, 10u, 12u, 14u, 16u, 18u};
        for (const auto profile : profiles) {
            if (!(requested & room_probe_profile_bit(profile))) continue;
            const auto slot = static_cast<uint32_t>(profile);
            const bool wall = profile == RoomProbeOpaqueProfile::wall_surface;
            const bool foliage = profile == RoomProbeOpaqueProfile::cutout_foliage;
            const bool fence = profile == RoomProbeOpaqueProfile::wood_fence;
            const bool window = profile == RoomProbeOpaqueProfile::window_emission;
            const bool grass = room_probe_ground_lighting(profile);
            const bool blended = room_probe_straight_alpha(profile);
            const auto shader_index = shader_offsets[slot];
            auto vertex_attributes = std::span<const VkVertexInputAttributeDescription>(fence ? fence_attributes : attributes)
                .first(grass ? 2u : wall || fence ? 5u : 4u);
            if (window) vertex_attributes = window_attributes;
            if (profile == RoomProbeOpaqueProfile::cliff_fringe) vertex_attributes = room_probe_cliff_fringe_attributes;
            if (profile == RoomProbeOpaqueProfile::proc_grass) vertex_attributes = proc_grass_attributes;
            if (profile == RoomProbeOpaqueProfile::grass_xlu) vertex_attributes = room_probe_grass_xlu_attributes;
            auto depth_state = depth;
            if (blended) depth_state.depthWriteEnable = VK_FALSE;
            const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .attachmentCount = 1, .pAttachments = blended ? &room_probe_straight_alpha_blending : &output};
            const VkVertexInputBindingDescription binding{0, room_probe_vertex_stride(profile), VK_VERTEX_INPUT_RATE_VERTEX};
            const VkPipelineVertexInputStateCreateInfo vertices{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &binding,
                .vertexAttributeDescriptionCount = static_cast<uint32_t>(vertex_attributes.size()),
                .pVertexAttributeDescriptions = vertex_attributes.data()};
            const VkPipelineRasterizationStateCreateInfo raster{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VkCullModeFlags(foliage ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT),
                .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.f};
            const VkSpecializationInfo detail{1, &detail_slot, sizeof(slot), &slot};
            const std::array stages{
                VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = shaders[shader_index], .pName = "main"},
                VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = shaders[shader_index + 1], .pName = "main",
                    .pSpecializationInfo = shader_index == 0 ? &detail : nullptr},
            };
            const VkGraphicsPipelineCreateInfo graphics{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .stageCount = static_cast<uint32_t>(stages.size()), .pStages = stages.data(), .pVertexInputState = &vertices,
                .pInputAssemblyState = &primitive, .pViewportState = &view, .pRasterizationState = &raster,
                .pMultisampleState = &samples, .pDepthStencilState = &depth_state, .pColorBlendState = &blend,
                .layout = gpu.layout, .renderPass = pass};
            check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &graphics, nullptr, &created[slot]),
                  "create opaque room probe pipeline");
        }
    } catch (...) {
        for (auto shader : shaders) if (shader) vkDestroyShaderModule(device_, shader, nullptr);
        for (auto pipeline : created) if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
        if (new_layout) {
            if (gpu.layout) vkDestroyPipelineLayout(device_, gpu.layout, nullptr);
            if (gpu.descriptor_layout) vkDestroyDescriptorSetLayout(device_, gpu.descriptor_layout, nullptr);
            destroy_buffer(gpu.lighting);
            gpu.layout = {};
            gpu.descriptor_layout = {};
            gpu.lighting = {};
        }
        throw;
    }
    for (auto shader : shaders) if (shader) vkDestroyShaderModule(device_, shader, nullptr);
    for (size_t slot = 0; slot < created.size(); ++slot)
        if (created[slot]) gpu.pipelines[slot] = created[slot];
}

VkDescriptorSet OffscreenRenderer::Impl::room_probe_opaque_descriptor(RoomProbeOpaqueGpuAsset& asset,
                                                                      const VkDescriptorImageInfo& prior) {
    const bool window = asset.profile == RoomProbeOpaqueProfile::window_emission;
    const bool grass = room_probe_ground_lighting(asset.profile);
    const bool proc_grass = asset.profile == RoomProbeOpaqueProfile::proc_grass;
    const auto prior_key = window ? VkDescriptorImageInfo{} : prior;
    const auto known = std::ranges::find_if(asset.descriptors, [&](const auto& set) {
        return exact_room_probe_sampler(set.prior, prior_key);
    });
    if (known != asset.descriptors.end()) return known->handle;
    auto& gpu = room_probe_opaque_;
    asset.descriptors.reserve(asset.descriptors.size() + 1);
    if (gpu.pools.empty() || gpu.pool_used == room_probe_opaque_pool_capacity) {
        gpu.pools.reserve(gpu.pools.size() + 1);
        const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7 * room_probe_opaque_pool_capacity},
                               VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 * room_probe_opaque_pool_capacity}};
        const VkDescriptorPoolCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = room_probe_opaque_pool_capacity, .poolSizeCount = static_cast<uint32_t>(sizes.size()), .pPoolSizes = sizes.data()};
        VkDescriptorPool pool{};
        check(vkCreateDescriptorPool(device_, &info, nullptr, &pool), "create opaque room probe descriptor pool");
        gpu.pools.push_back(pool);
        gpu.pool_used = 0;
    }
    VkDescriptorSet descriptor{};
    const VkDescriptorSetAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = gpu.pools.back(), .descriptorSetCount = 1, .pSetLayouts = &gpu.descriptor_layout};
    check(vkAllocateDescriptorSets(device_, &allocate, &descriptor), "allocate opaque room probe descriptor");
    const std::array images{asset.maps[0], asset.maps[1], asset.maps[2], grass ? asset.maps[3] : prior};
    auto lighting = grass ? VkDescriptorBufferInfo{gpu.grass_lighting.handle, 0, sizeof(RoomProbeGrassUniform)}
                          : VkDescriptorBufferInfo{gpu.lighting.handle, 0, sizeof(RoomProbeOpaqueLighting)};
    if (proc_grass) lighting = {gpu.proc_grass_lighting.handle, 0, sizeof(RoomProbeProcGrassUniform)};
    const std::array uniforms{lighting,
                              VkDescriptorBufferInfo{asset.material.handle, 0, asset.material_size}};
    std::array<VkWriteDescriptorSet, 9> writes{};
    for (uint32_t i = 0; i < 6; ++i) {
        writes[i] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor, .dstBinding = i,
            .descriptorCount = 1, .descriptorType = i < 4 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            .pImageInfo = i < 4 ? &images[i] : nullptr, .pBufferInfo = i >= 4 ? &uniforms[i - 4] : nullptr};
    }
    uint32_t count = 6;
    const auto write_sampler = [&](uint32_t binding, const VkDescriptorImageInfo& image) {
        writes[count++] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor, .dstBinding = binding,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &image};
    };
    if (window) {
        writes[2] = writes[5];
        count = 3;
    } else if (grass || proc_grass || asset.profile == RoomProbeOpaqueProfile::cutout_foliage) {
        write_sampler(6, grass || proc_grass ? prior : asset.maps[3]);
        if (room_probe_straight_alpha(asset.profile)) {
            write_sampler(7, asset.maps[4]);
            write_sampler(8, asset.maps[5]);
        }
    }
    vkUpdateDescriptorSets(device_, count, writes.data(), 0, nullptr);
    ++gpu.pool_used;
    asset.descriptors.push_back({prior_key, descriptor});
    return descriptor;
}

bool OffscreenRenderer::Impl::prepare_room_probe_opaque_face(VkRenderPass pass, std::span<const RoomProbeOpaqueRange> ranges,
                              const VkDescriptorImageInfo& prior, const RoomProbeSceneEnvironment& environment,
                              const RoomProbePoint& eye) {
    if (ranges.empty()) return true;
    const auto& lighting = environment.lighting;
    const auto state = room_probe_opaque_pass(environment);
    if (!pass || !room_probe_opaque_ready(ranges) || !valid_room_probe_prior(prior) ||
        !valid_room_probe_opaque_lighting(lighting) || !valid_room_probe_opaque_pass(state)) return false;
    uint32_t requested = 0;
    for (const auto& range : ranges) requested |= room_probe_profile_bit(room_probe_opaque_.assets[range.handle].profile);
    constexpr auto extra = room_probe_profile_bit(RoomProbeOpaqueProfile::wall_surface) |
                           room_probe_profile_bit(RoomProbeOpaqueProfile::cutout_foliage) |
                           room_probe_profile_bit(RoomProbeOpaqueProfile::wood_fence);
    if ((requested & extra) && !valid_room_probe_wall_foliage_pass({state, (environment.flags & room_probe_black_ground) != 0}))
        return false;
    if ((requested & room_probe_profile_bit(RoomProbeOpaqueProfile::window_emission)) &&
        !valid_room_probe_scene_windows(environment)) return false;
    constexpr auto ground_profiles = room_probe_profile_bit(RoomProbeOpaqueProfile::grass) |
                                     room_probe_profile_bit(RoomProbeOpaqueProfile::soil_road) |
                                     room_probe_profile_bit(RoomProbeOpaqueProfile::cliff_fringe) |
                                     room_probe_profile_bit(RoomProbeOpaqueProfile::grass_xlu);
    const bool grass_requested = (requested & ground_profiles) != 0;
    const auto grass = grass_requested && environment.grass_controls
        ? room_probe_grass_uniform(eye, *environment.grass_controls, environment) : std::nullopt;
    if (grass_requested && !grass) return false;
    const bool proc_grass_requested = (requested & room_probe_profile_bit(RoomProbeOpaqueProfile::proc_grass)) != 0;
    const auto proc_grass = proc_grass_requested ? room_probe_proc_grass_uniform(environment) : std::nullopt;
    if (proc_grass_requested && !proc_grass) return false;
    create_room_probe_opaque_pipelines(pass, requested);
    if (grass && !room_probe_opaque_.grass_lighting.handle)
        create_buffer(room_probe_opaque_.grass_lighting, sizeof(RoomProbeGrassUniform),
                      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    if (proc_grass && !room_probe_opaque_.proc_grass_lighting.handle)
        create_buffer(room_probe_opaque_.proc_grass_lighting, sizeof(RoomProbeProcGrassUniform),
                      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    for (const auto& range : ranges) room_probe_opaque_descriptor(room_probe_opaque_.assets[range.handle], prior);

    const auto update = [&](const Buffer& buffer, const auto& values, VkPipelineStageFlags stages) {
        VkBufferMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = buffer.handle, .offset = 0, .size = sizeof(values)};
        vkCmdPipelineBarrier(commands_, stages, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &barrier, 0, nullptr);
        vkCmdUpdateBuffer(commands_, buffer.handle, 0, sizeof(values), &values);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT;
        vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, stages, 0, 0, nullptr, 1, &barrier, 0, nullptr);
    };
    update(room_probe_opaque_.lighting, lighting, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    if (grass)
        update(room_probe_opaque_.grass_lighting, *grass,
               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    if (proc_grass)
        update(room_probe_opaque_.proc_grass_lighting, *proc_grass,
               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    return true;
}

void OffscreenRenderer::Impl::record_room_probe_opaque_face(VkCommandBuffer command, std::span<const RoomProbeOpaqueRange> ranges,
                             const std::array<RoomProbeOpaqueRow, 4>& clip_from_world, const std::array<float, 3>& probe_eye,
                             const VkDescriptorImageInfo& prior, const RoomProbeWindowControls* window_lighting) {
    auto& gpu = room_probe_opaque_;
    VkPipeline bound = VK_NULL_HANDLE;
    for (const auto& range : ranges) {
        const auto& asset = gpu.assets[range.handle];
        const bool window = asset.profile == RoomProbeOpaqueProfile::window_emission;
        const auto prior_key = window ? VkDescriptorImageInfo{} : prior;
        const auto descriptor = std::ranges::find_if(asset.descriptors, [&](const auto& set) {
            return exact_room_probe_sampler(set.prior, prior_key);
        });
        if (descriptor == asset.descriptors.end()) throw std::logic_error("opaque room probe face was not prepared");
        const auto pipeline = gpu.pipelines[static_cast<uint32_t>(asset.profile)];
        if (pipeline != bound) {
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            bound = pipeline;
        }
        RoomProbeOpaqueDraw constants{clip_from_world, range.world_from_model, {probe_eye[0], probe_eye[1], probe_eye[2], 0.f}};
        if (window)
            constants.probe_eye = {window_lighting->gradient_u, window_lighting->gradient_blend,
                                   window_lighting->exposure, asset.window_intensity};
        constexpr VkDeviceSize start = 0;
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, gpu.layout, 0, 1, &descriptor->handle, 0, nullptr);
        vkCmdBindVertexBuffers(command, 0, 1, &asset.geometry.handle, &start);
        vkCmdBindIndexBuffer(command, asset.geometry.handle, asset.index_offset, VK_INDEX_TYPE_UINT32);
        vkCmdPushConstants(command, gpu.layout, room_probe_push_stages, 0, sizeof(constants), &constants);
        vkCmdDrawIndexed(command, range.index_count, 1, range.first_index, 0, 0);
    }
}

void OffscreenRenderer::Impl::destroy_room_probe_opaque() noexcept {
    auto& gpu = room_probe_opaque_;
    for (const auto pool : gpu.pools) vkDestroyDescriptorPool(device_, pool, nullptr);
    for (const auto pipeline : gpu.pipelines) if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
    if (gpu.layout) vkDestroyPipelineLayout(device_, gpu.layout, nullptr);
    if (gpu.descriptor_layout) vkDestroyDescriptorSetLayout(device_, gpu.descriptor_layout, nullptr);
    destroy_buffer(gpu.lighting);
    destroy_buffer(gpu.grass_lighting);
    destroy_buffer(gpu.proc_grass_lighting);
    for (const auto& asset : gpu.assets) {
        destroy_buffer(asset.geometry);
        destroy_buffer(asset.material);
    }
    gpu.textures.reset();
}
