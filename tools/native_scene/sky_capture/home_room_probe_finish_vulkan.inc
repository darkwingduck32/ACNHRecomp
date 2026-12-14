// Included from render.cpp after the shared cube draw ABI is defined.

namespace {
struct HomeRoomProbeVertex {
    std::array<float, 3> position, normal;
    std::array<float, 4> tangent;
    std::array<float, 2> uv;
};
static_assert(sizeof(HomeRoomProbeVertex) == 48);

struct HomeRoomProbeShellVertex {
    HomeRoomProbeVertex surface;
    std::array<float, 2> uv1;
    std::array<float, 4> pigment;
    SkinInfluence skin;
};
static_assert(sizeof(HomeRoomProbeShellVertex) == 80);

struct alignas(16) HomeRoomProbeUniform {
    HomeRoomProbeRow eye, upper, lower, direct, travel, probe, projected_uv_scale;
};
static_assert(sizeof(HomeRoomProbeUniform) == 112);
constexpr VkDeviceSize home_room_material_size = 8 * sizeof(HomeRoomProbeRow);
constexpr uint32_t home_probe_curtain_bones = 10, home_probe_curtain_bindings = 9;
constexpr VkDeviceSize home_room_shell_material_size =
    home_room_material_size + 2 * sizeof(HomeRoomProbeRow) + home_probe_curtain_bindings * sizeof(BoneMatrix);
static_assert(home_room_shell_material_size == 592);

BoneMatrix home_probe_skin_matrix(const BoneMatrix& world, const BoneMatrix& inverse) {
    BoneMatrix result{};
    for (size_t row = 0; row < 3; ++row)
        for (size_t col = 0; col < 4; ++col) {
            double value = col == 3 ? world[row * 4 + 3] : 0;
            for (size_t k = 0; k < 3; ++k)
                value += double(world[row * 4 + k]) * inverse[k * 4 + col];
            result[row * 4 + col] = static_cast<float>(value);
        }
    return result;
}

// BC4 is local to original Home sources. The scene texture format and its serialized flags stay unchanged.
struct HomeRoomProbeUpload {
    uint32_t width, height;
    VkFormat format;
    uint32_t block_bytes;
    std::span<const uint8_t> rgba;
    std::span<const std::vector<uint8_t>> lower_mips;
};

VkFormat texture_format(const HomeRoomProbeUpload& image) { return image.format; }

VkDeviceSize texture_offset(VkDeviceSize bytes, const HomeRoomProbeUpload& image) {
    const auto alignment = std::max(image.block_bytes, 4u);
    return (bytes + alignment - 1) & ~(VkDeviceSize{alignment} - 1);
}

bool valid_home_room_probe_block_map(const HomeRoomProbeBlockMap& map) {
    if (!map.width || !map.height || map.width > 8192 || map.height > 8192 ||
        map.mips.size() != std::bit_width(std::max(map.width, map.height))) return false;
    for (uint32_t level = 0; level < map.mips.size(); ++level) {
        const auto width = std::max(1u, map.width >> level);
        const auto height = std::max(1u, map.height >> level);
        if (map.mips[level].size() != VkDeviceSize{(width + 3) / 4} * ((height + 3) / 4) * 8) return false;
    }
    return true;
}

bool valid_home_room_probe_mesh(const Mesh& mesh) {
    const auto vertices = mesh.positions.size();
    return vertices && vertices <= UINT32_MAX && !mesh.indices.empty() &&
        mesh.indices.size() <= UINT32_MAX && mesh.indices.size() % 3 == 0 &&
        mesh.surface_normals.size() == vertices && mesh.surface_tangents.size() == vertices &&
        mesh.texcoords.size() == vertices && mesh.front_faces_only && !mesh.alpha_blend && !mesh.alpha_cutoff &&
        mesh.park_surface && mesh.park_surface->indoor_roughness_scale &&
        std::ranges::all_of(mesh.positions, finite<3>) && std::ranges::all_of(mesh.surface_normals, finite<3>) &&
        std::ranges::all_of(mesh.surface_tangents, finite<4>) && std::ranges::all_of(mesh.texcoords, finite<2>) &&
        std::ranges::all_of(mesh.indices, [vertices](uint32_t index) { return index < vertices; });
}
}

uint32_t OffscreenRenderer::Impl::register_home_room_probe_surface(const HomeRoomProbeSurfaceKey& key,
                                                                   const HomeRoomProbeSurface& source) {
    auto& gpu = home_room_probe_;
    if (const auto existing = gpu.handles.find(key); existing != gpu.handles.end()) return existing->second;
    const bool floor = source.floor_gradation.has_value();
    const auto gradation = axis_aligned_texture_transform(source.material.tex_srt2);
    if (key.model.empty() || !key.finish.starts_with(floor ? "RoomTexFloor" : "RoomTexWall") ||
        !home_room_probe_floor_shape(key.room_size) || floor == source.wall_height.has_value() ||
        !gradation || !valid_home_room_probe_mesh(source.mesh))
        throw std::invalid_argument("Invalid original Home probe finish");
    if (!repeat_anisotropic_sampler_ || !clamp_v_anisotropic_sampler_ || properties_.limits.maxSamplerAnisotropy < 4.f)
        throw std::runtime_error("Home probe finishes require the native 4x anisotropy samplers");
    if (gpu.assets.size() >= UINT32_MAX)
        throw std::length_error("Home probe finish handle space exhausted");

    const auto& mesh = source.mesh;
    const auto& material = source.material;
    const auto& park = *mesh.park_surface;
    HomeRoomProbeGpuAsset asset{};
    asset.index_count = static_cast<uint32_t>(mesh.indices.size());
    asset.index_offset = mesh.positions.size() * VkDeviceSize{sizeof(HomeRoomProbeVertex)};
    asset.floor = floor;
    asset.material = {
        HomeRoomProbeRow{(*gradation)[0], 0.f, 0.f, (*gradation)[1]},
        HomeRoomProbeRow{(*gradation)[2], (*gradation)[3], material.indirect_scale[0], material.indirect_scale[1]},
        HomeRoomProbeRow{material.const_color0[0], material.const_color0[1], material.const_color0[2], material.const_float1},
        HomeRoomProbeRow{material.const_color1[0], material.const_color1[1], material.const_color1[2], park.dielectric_f0},
        HomeRoomProbeRow{*park.indoor_roughness_scale, material.ibl_const_albedo_brightness, 0.f, 0.f},
    };
    if (!std::ranges::all_of(asset.material, finite<4>) || !(*park.indoor_roughness_scale > 0.f) ||
        !(material.ibl_const_albedo_brightness > 0.f))
        throw std::invalid_argument("Invalid Home probe material response");

    const auto handle = static_cast<uint32_t>(gpu.assets.size());
    const auto finish_key = std::tuple{key.finish, key.room_size, key.floor_ao};
    const bool new_finish = !gpu.finishes.contains(finish_key);
    constexpr std::array<uint8_t, 4> black{0, 0, 0, 255};
    std::array<HomeRoomProbeUpload, 6> uploads{};
    std::array<VkSampler, 5> samplers{};
    VkDeviceSize texture_bytes = 0;
    size_t upload_count = 0;
    if (new_finish) {
        const auto add = [&](HomeRoomProbeUpload image, VkSampler sampler) {
            uploads[upload_count] = image;
            if (upload_count < samplers.size()) samplers[upload_count] = sampler;
            ++upload_count;
            texture_bytes = texture_offset(texture_bytes, image) + image.rgba.size();
            for (const auto& mip : image.lower_mips) texture_bytes += mip.size();
        };
        constexpr std::array formats{VK_FORMAT_BC1_RGBA_SRGB_BLOCK, VK_FORMAT_BC5_SNORM_BLOCK,
                                     VK_FORMAT_BC1_RGBA_UNORM_BLOCK};
        for (size_t i = 0; i < source.maps.size(); ++i) {
            const auto& image = source.maps[i];
            if (texture_format(image) != formats[i] || image.clamp || image.repeat_v ||
                image.clamp_v == floor || !image.anisotropic_4x ||
                image.lower_mips.size() + 1 != std::bit_width(std::max(image.width, image.height)) ||
                image.rgba.size() != texture_payload_bytes(image) || !valid_texture_mips(image) ||
                !supports_streamed_block_texture(image))
                throw std::invalid_argument("Invalid original Home probe finish image");
            add({image.width, image.height, formats[i], texture_block_bytes(image), image.rgba, image.lower_mips},
                sampler_for(image));
        }
        VkFormatProperties format{};
        vkGetPhysicalDeviceFormatProperties(physical_, VK_FORMAT_BC4_UNORM_BLOCK, &format);
        if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
            throw std::runtime_error("Linear BC4 filtering is unavailable for Home probe finishes");
        const auto& profile = floor ? *source.floor_gradation : *source.wall_height;
        for (const auto* map : {&source.occlusion, &profile}) {
            if (!valid_home_room_probe_block_map(*map) || map->clamp_v == floor ||
                !supports_image(physical_, VK_FORMAT_BC4_UNORM_BLOCK, texture_usage, {map->width, map->height}))
                throw std::invalid_argument("Invalid original Home probe BC4 map");
            const Texture sampler{.anisotropic_4x = true, .clamp_v = map->clamp_v};
            add({map->width, map->height, VK_FORMAT_BC4_UNORM_BLOCK, 8, map->mips.front(),
                 std::span(map->mips).subspan(1)}, sampler_for(sampler));
        }
        if (!gpu.seed.imageView) add({1, 1, VK_FORMAT_R8G8B8A8_UNORM, 0, black, {}}, texture_sampler_);
    }
    const auto geometry_bytes = asset.index_offset + std::span(mesh.indices).size_bytes();
    if (live_asset_bytes_ + geometry_bytes + texture_bytes > (512ull << 20))
        throw std::length_error("Home probe finish exceeds the graphics cache budget");

    gpu.assets.reserve(gpu.assets.size() + 1);
    const auto entry = gpu.finishes.try_emplace(finish_key).first;
    std::array<Image, 6> images{};
    bool uploading = false;
    try {
        gpu.handles.emplace(key, handle);
        create_buffer(asset.geometry, geometry_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        void* data = nullptr;
        check(vkMapMemory(device_, asset.geometry.memory, 0, VK_WHOLE_SIZE, 0, &data), "map Home probe geometry");
        auto* vertices = static_cast<std::byte*>(data);
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            const HomeRoomProbeVertex value{mesh.positions[i], mesh.surface_normals[i],
                                            mesh.surface_tangents[i], mesh.texcoords[i]};
            std::memcpy(vertices + i * sizeof(value), &value, sizeof(value));
        }
        std::memcpy(vertices + asset.index_offset, mesh.indices.data(), std::span(mesh.indices).size_bytes());
        vkUnmapMemory(device_, asset.geometry.memory);
        auto& finish = entry->second;
        if (new_finish) {
            wait_for_submission();
            check(vkResetCommandPool(device_, command_pool_, 0), "reset Home probe upload commands");
            uploading = true;
            upload_texture_payloads(std::span<const HomeRoomProbeUpload>(uploads).first(upload_count),
                                  std::span(images).first(upload_count), texture_bytes);
            uploading = false;
            for (size_t i = 0; i < finish.images.size(); ++i) {
                finish.images[i] = images[i];
                finish.maps[i] = {samplers[i], images[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            }
            if (!gpu.seed.imageView) {
                gpu.seed_image = images.back();
                gpu.seed = {texture_sampler_, gpu.seed_image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            }
        }
        asset.maps = finish.maps;
        gpu.assets.push_back(std::move(asset));
        live_asset_bytes_ += geometry_bytes + texture_bytes;
        if (!new_finish) reused_live_textures_ += finish.maps.size();
    } catch (...) {
        if (uploading) {
            if (submission_unfinished_) vkDeviceWaitIdle(device_);
            vkResetCommandPool(device_, command_pool_, 0);
            destroy_buffer(texture_upload_);
            texture_upload_ = {};
            for (const auto& image : images) destroy_image(image);
        }
        destroy_buffer(asset.geometry);
        gpu.handles.erase(key);
        if (new_finish) gpu.finishes.erase(entry);
        throw;
    }
    return handle;
}

std::optional<HomeRoomProbeIndexRange> OffscreenRenderer::Impl::resolve_home_room_probe_surface(
    const HomeRoomProbeSurfaceKey& key, const std::array<float, 12>& model) const {
    const auto& gpu = home_room_probe_;
    const auto found = gpu.handles.find(key);
    if (found == gpu.handles.end() || !finite(model)) return std::nullopt;
    return HomeRoomProbeIndexRange{found->second, 0, gpu.assets[found->second].index_count, model};
}

void OffscreenRenderer::Impl::create_home_room_probe_pipelines(VkRenderPass pass) {
    auto& gpu = home_room_probe_;
    if (gpu.layout) return;
    const VkPushConstantRange push{room_probe_stages, 0, sizeof(RoomProbeDraw)};
    std::array<VkDescriptorSetLayoutBinding, 8> bindings{};
    for (uint32_t i = 0; i < 6; ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[6] = {6, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, room_probe_stages, nullptr};
    bindings[7] = {7, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    const VkDescriptorSetLayoutCreateInfo descriptors{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
    std::array<VkShaderModule, 5> shaders{};
    try {
        check(vkCreateDescriptorSetLayout(device_, &descriptors, nullptr, &gpu.descriptor_layout),
              "create Home probe descriptor layout");
        const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1, .pSetLayouts = &gpu.descriptor_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
        check(vkCreatePipelineLayout(device_, &layout, nullptr, &gpu.layout), "create Home probe pipeline layout");
        shaders[0] = create_shader(room_probe_finish_vert_spv);
        shaders[1] = create_shader(room_probe_finish_wall_frag_spv);
        shaders[2] = create_shader(room_probe_finish_floor_frag_spv);
        shaders[3] = create_shader(home_room_probe_shell_vert_spv);
        shaders[4] = create_shader(home_room_probe_shell_frag_spv);
        const std::array attributes{
            VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(HomeRoomProbeVertex, position)},
            VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(HomeRoomProbeVertex, normal)},
            VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(HomeRoomProbeVertex, tangent)},
            VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(HomeRoomProbeVertex, uv)},
        };
        const std::array shell_attributes{attributes[0], attributes[1], attributes[2], attributes[3],
            VkVertexInputAttributeDescription{4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(HomeRoomProbeShellVertex, uv1)},
            VkVertexInputAttributeDescription{5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(HomeRoomProbeShellVertex, pigment)},
            VkVertexInputAttributeDescription{6, 0, VK_FORMAT_R8G8B8A8_UINT, offsetof(HomeRoomProbeShellVertex, skin)},
            VkVertexInputAttributeDescription{7, 0, VK_FORMAT_R8G8B8A8_UINT,
                offsetof(HomeRoomProbeShellVertex, skin) + offsetof(SkinInfluence, weights)},
        };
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
        VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
        VkPipelineColorBlendAttachmentState output{.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
            VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
        const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1, .pAttachments = &output};
        for (size_t i = 0; i < gpu.pipelines.size(); ++i) {
            const bool shell = i >= 2;
            const bool glass = i == 3;
            if (glass) {
                VkFormatProperties format{};
                vkGetPhysicalDeviceFormatProperties(physical_, ParkProbeCube::color_format, &format);
                if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) continue;
                depth.depthWriteEnable = VK_FALSE;
                output.blendEnable = VK_TRUE;
                output.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                output.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                output.colorBlendOp = VK_BLEND_OP_ADD;
                output.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                output.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                output.alphaBlendOp = VK_BLEND_OP_ADD;
            }
            const VkVertexInputBindingDescription binding{0,
                static_cast<uint32_t>(shell ? sizeof(HomeRoomProbeShellVertex) : sizeof(HomeRoomProbeVertex)),
                VK_VERTEX_INPUT_RATE_VERTEX};
            const auto inputs = shell ? std::span<const VkVertexInputAttributeDescription>(shell_attributes) :
                                        std::span<const VkVertexInputAttributeDescription>(attributes);
            const VkPipelineVertexInputStateCreateInfo vertices{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &binding,
                .vertexAttributeDescriptionCount = static_cast<uint32_t>(inputs.size()), .pVertexAttributeDescriptions = inputs.data()};
            const std::array stages{
                VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = shaders[shell ? 3 : 0], .pName = "main"},
                VkPipelineShaderStageCreateInfo{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = shaders[shell ? 4 : i + 1], .pName = "main"},
            };
            const VkGraphicsPipelineCreateInfo graphics{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .stageCount = static_cast<uint32_t>(stages.size()), .pStages = stages.data(), .pVertexInputState = &vertices,
                .pInputAssemblyState = &input, .pViewportState = &view, .pRasterizationState = &raster,
                .pMultisampleState = &samples, .pDepthStencilState = &depth, .pColorBlendState = &blend,
                .layout = gpu.layout, .renderPass = pass};
            check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &graphics, nullptr, &gpu.pipelines[i]),
                  "create Home probe finish pipeline");
        }
        gpu.material_alignment = properties_.limits.minUniformBufferOffsetAlignment;
        const auto alignment = gpu.material_alignment;
        const auto material_stride = (home_room_shell_material_size + alignment - 1) & ~(alignment - 1);
        const auto material_capacity = material_stride * max_home_room_probe_placements;
        if (material_capacity > UINT32_MAX) throw std::length_error("Home probe dynamic material offset exceeds uint32");
        constexpr auto uniform_usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        create_buffer(gpu.materials, material_capacity, uniform_usage);
        create_buffer(gpu.lighting, sizeof(HomeRoomProbeUniform), uniform_usage);
    } catch (...) {
        for (auto shader : shaders) if (shader) vkDestroyShaderModule(device_, shader, nullptr);
        for (auto& pipeline : gpu.pipelines) {
            if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
            pipeline = {};
        }
        if (gpu.layout) vkDestroyPipelineLayout(device_, gpu.layout, nullptr);
        if (gpu.descriptor_layout) vkDestroyDescriptorSetLayout(device_, gpu.descriptor_layout, nullptr);
        destroy_buffer(gpu.materials);
        destroy_buffer(gpu.lighting);
        gpu.materials = {};
        gpu.lighting = {};
        gpu.layout = {};
        gpu.descriptor_layout = {};
        throw;
    }
    for (auto shader : shaders) vkDestroyShaderModule(device_, shader, nullptr);
}

bool OffscreenRenderer::Impl::prepare_home_room_probe_face(VkRenderPass pass, std::span<const HomeRoomProbeRange> ranges,
    const VkDescriptorImageInfo& prior, const IndoorLighting& lighting, const IndoorSurfaceEnvironment& environment,
    const std::array<float, 3>& eye) {
    auto& gpu = home_room_probe_;
    gpu.face_descriptors.clear();
    gpu.face_offsets.clear();
    if (ranges.empty()) return true;
    const bool has_prior = prior.imageView && prior.sampler &&
        (prior.imageLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL || prior.imageLayout == VK_IMAGE_LAYOUT_GENERAL);
    if ((!has_prior && (prior.imageView || prior.sampler)) || ranges.size() > max_home_room_probe_placements ||
        !pass || !gpu.seed.imageView || !valid_indoor_lighting(lighting) ||
        !valid_indoor_surface_environment(environment) || !finite(eye)) return false;
    for (const auto& range : ranges) {
        const auto& draw = range.geometry;
        if (draw.handle >= gpu.assets.size() || !draw.index_count || draw.first_index % 3 || draw.index_count % 3 ||
            draw.first_index > gpu.assets[draw.handle].index_count ||
            draw.index_count > gpu.assets[draw.handle].index_count - draw.first_index || !finite(draw.world_from_model) ||
            !finite(range.base_uv) || !finite(range.ao_uv) || !finite(range.uv_translation))
            return false;
        const bool curtain = gpu.assets[draw.handle].shell == HomeRoomProbeShellProfile::curtain;
        if (range.skin_palette.size() != (curtain ? home_probe_curtain_bones : 0u) ||
            !std::ranges::all_of(range.skin_palette, finite<12>)) return false;
        const auto& controls = range.environment_controls;
        if (gpu.assets[draw.handle].shell == HomeRoomProbeShellProfile::environment) {
            if (!finite(controls) || controls[3] < 0.f ||
                !std::ranges::all_of(std::span(controls).first<3>(), [](float value) { return value >= 0.f && value <= 1.f; }))
                return false;
        } else if (controls != HomeRoomProbeRow{}) return false;
    }
    create_home_room_probe_pipelines(pass);
    if (!gpu.pipelines[3] && std::ranges::any_of(ranges, [&](const auto& range) {
            return gpu.assets[range.geometry.handle].shell == HomeRoomProbeShellProfile::window_glass;
        })) return false;
    gpu.face_descriptors.reserve(ranges.size());
    gpu.face_offsets.reserve(ranges.size());
    gpu.material_rows.clear();
    const auto& atlas = has_prior ? prior : gpu.seed;
    const VkDescriptorBufferInfo scene{gpu.lighting.handle, 0, sizeof(HomeRoomProbeUniform)};
    for (const auto& range : ranges) {
        auto& asset = gpu.assets[range.geometry.handle];
        const auto material_size = asset.shell ? home_room_shell_material_size : home_room_material_size;
        const auto row_offset = gpu.material_rows.size();
        const auto alignment = gpu.material_alignment;
        gpu.material_rows.resize(row_offset + ((material_size + alignment - 1) & ~(alignment - 1)));
        gpu.face_offsets.push_back(static_cast<uint32_t>(row_offset));
        auto* row = gpu.material_rows.data() + row_offset;
        const std::array base{range.base_uv, range.ao_uv, range.uv_translation};
        std::memcpy(row, base.data(), sizeof(base));
        std::memcpy(row + sizeof(base), asset.material.data(), sizeof(asset.material));
        if (asset.shell) {
            std::memcpy(row + home_room_material_size, &asset.shell_controls, sizeof(asset.shell_controls));
            auto* destination = row + home_room_material_size + sizeof(asset.shell_controls);
            std::memcpy(destination, &range.environment_controls, sizeof(range.environment_controls));
            destination += sizeof(range.environment_controls);
            for (const auto& bind : asset.skin_bindings) {
                const auto matrix = home_probe_skin_matrix(range.skin_palette[bind.bone], bind.inverse);
                if (!finite(matrix)) return false;
                std::memcpy(destination, &matrix, sizeof(matrix));
                destination += sizeof(matrix);
            }
        }
        const auto existing = std::ranges::find_if(asset.descriptors, [&](const auto& item) {
            const auto& image = item.first;
            return image.imageView == atlas.imageView && image.sampler == atlas.sampler && image.imageLayout == atlas.imageLayout;
        });
        if (existing != asset.descriptors.end()) {
            gpu.face_descriptors.push_back(existing->second);
            continue;
        }
        asset.descriptors.reserve(asset.descriptors.size() + 1);
        constexpr uint32_t page = 128;
        if (gpu.pools.empty() || gpu.pool_used == page) {
            gpu.pools.reserve(gpu.pools.size() + 1);
            const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6 * page},
                VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, page},
                VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, page}};
            const VkDescriptorPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                .maxSets = page, .poolSizeCount = static_cast<uint32_t>(sizes.size()), .pPoolSizes = sizes.data()};
            VkDescriptorPool pool{};
            check(vkCreateDescriptorPool(device_, &pool_info, nullptr, &pool), "create Home probe descriptor pool");
            gpu.pools.push_back(pool);
            gpu.pool_used = 0;
        }
        const VkDescriptorSetAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = gpu.pools.back(), .descriptorSetCount = 1, .pSetLayouts = &gpu.descriptor_layout};
        VkDescriptorSet descriptor{};
        check(vkAllocateDescriptorSets(device_, &allocate, &descriptor), "allocate Home probe descriptor");
        ++gpu.pool_used;
        std::array<VkWriteDescriptorSet, 8> writes{};
        for (uint32_t binding = 0; binding < 6; ++binding)
            writes[binding] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor,
                .dstBinding = binding, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = binding < asset.maps.size() ? &asset.maps[binding] : &atlas};
        const VkDescriptorBufferInfo materials{gpu.materials.handle, 0, material_size};
        writes[6] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor,
            .dstBinding = 6, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, .pBufferInfo = &materials};
        writes[7] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptor,
            .dstBinding = 7, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &scene};
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
        asset.descriptors.emplace_back(atlas, descriptor);
        gpu.face_descriptors.push_back(descriptor);
    }
    const auto& light = lighting.lights;
    const auto rgb = [](const auto& color, float power) {
        return HomeRoomProbeRow{color[0] * power, color[1] * power, color[2] * power, 0.f};
    };
    const HomeRoomProbeUniform values{{eye[0], eye[1], eye[2], 0.f}, rgb(light.sky_color, light.hemisphere_intensity),
        rgb(light.ground_color, light.hemisphere_intensity), rgb(light.direct_color, light.direct_intensity),
        {light.direction[0], light.direction[1], light.direction[2], 0.f},
        {has_prior ? 1.f : 0.f, environment.probe_saturation, environment.probe_eye_gain[3], 1.f}, {}};
    const auto barrier_for = [](VkBuffer buffer, VkDeviceSize size) {
        return VkBufferMemoryBarrier{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = buffer, .offset = 0, .size = size};
    };
    std::array barriers{barrier_for(gpu.materials.handle, gpu.material_rows.size()),
                        barrier_for(gpu.lighting.handle, sizeof(values))};
    constexpr auto stages = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    vkCmdPipelineBarrier(commands_, stages, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                         static_cast<uint32_t>(barriers.size()), barriers.data(), 0, nullptr);
    constexpr size_t update_limit = 65536;
    for (size_t offset = 0; offset < gpu.material_rows.size(); offset += update_limit) {
        const auto size = std::min(update_limit, gpu.material_rows.size() - offset);
        vkCmdUpdateBuffer(commands_, gpu.materials.handle, offset, size, gpu.material_rows.data() + offset);
    }
    vkCmdUpdateBuffer(commands_, gpu.lighting.handle, 0, sizeof(values), &values);
    for (auto& barrier : barriers) std::swap(barrier.srcAccessMask, barrier.dstAccessMask);
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, stages, 0, 0, nullptr,
                         static_cast<uint32_t>(barriers.size()), barriers.data(), 0, nullptr);
    return true;
}

void OffscreenRenderer::Impl::record_home_room_probe_draw(VkCommandBuffer command,
    const HomeRoomProbeRange& draw_range, const HomeRoomProbeClip& clip_from_world, size_t draw_index, VkPipeline& bound) {
    const auto& gpu = home_room_probe_;
    const auto& range = draw_range.geometry;
    const auto& asset = gpu.assets[range.handle];
    const auto slot = asset.shell ? 2u + (asset.shell == HomeRoomProbeShellProfile::window_glass) : uint32_t{asset.floor};
    const auto pipeline = gpu.pipelines[slot];
    if (pipeline != bound) {
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        bound = pipeline;
    }
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, gpu.layout, 0, 1,
                            &gpu.face_descriptors[draw_index], 1, &gpu.face_offsets[draw_index]);
    constexpr VkDeviceSize start = 0;
    vkCmdBindVertexBuffers(command, 0, 1, &asset.geometry.handle, &start);
    vkCmdBindIndexBuffer(command, asset.geometry.handle, asset.index_offset, VK_INDEX_TYPE_UINT32);
    const RoomProbeDraw draw{clip_from_world, range.world_from_model, {}};
    vkCmdPushConstants(command, gpu.layout, room_probe_stages, 0, sizeof(draw), &draw);
    vkCmdDrawIndexed(command, range.index_count, 1, range.first_index, 0, 0);
}

void OffscreenRenderer::Impl::destroy_home_room_probe() noexcept {
    auto& gpu = home_room_probe_;
    for (const auto pool : gpu.pools) vkDestroyDescriptorPool(device_, pool, nullptr);
    for (const auto pipeline : gpu.pipelines) if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
    if (gpu.layout) vkDestroyPipelineLayout(device_, gpu.layout, nullptr);
    if (gpu.descriptor_layout) vkDestroyDescriptorSetLayout(device_, gpu.descriptor_layout, nullptr);
    destroy_buffer(gpu.materials);
    destroy_buffer(gpu.lighting);
    for (const auto& asset : gpu.assets) destroy_buffer(asset.geometry);
    for (const auto& [key, finish] : gpu.finishes)
        for (const auto& image : finish.images) destroy_image(image);
    for (const auto& [key, finish] : gpu.shell_finishes)
        for (const auto& image : finish.images) destroy_image(image);
    for (const auto& image : gpu.environment_images) destroy_image(image);
    destroy_image(gpu.seed_image);
}
