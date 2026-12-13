// Included from render.cpp after the Home finish renderer and compressed upload inputs.

namespace {
bool valid_home_probe_shell_geometry(const HomeRoomProbeShellSource& source) {
    using Profile = HomeRoomProbeShellProfile;
    const auto& mesh = source.mesh;
    const auto vertices = mesh.positions.size();
    const auto profile = source.profile;
    const bool ceiling = profile == Profile::ceiling || profile == Profile::entrance_ceiling;
    const bool tinted = profile == Profile::entrance_ceiling || profile == Profile::landing || profile == Profile::stairs;
    if (profile > Profile::stairs || !vertices || vertices > UINT32_MAX || mesh.indices.empty() ||
        mesh.indices.size() > UINT32_MAX || mesh.indices.size() % 3 || mesh.alpha_cutoff ||
        mesh.alpha_blend != (profile == Profile::window_glass) || !mesh.front_faces_only ||
        mesh.texcoords.size() != vertices || mesh.surface_normals.size() != vertices ||
        mesh.surface_tangents.size() != vertices || source.secondary_texcoords.size() != (ceiling ? vertices : 0) ||
        source.vertex_colors.size() != (tinted ? vertices : 0) ||
        !std::ranges::all_of(mesh.positions, finite<3>) || !std::ranges::all_of(mesh.texcoords, finite<2>) ||
        !std::ranges::all_of(mesh.surface_normals, finite<3>) || !std::ranges::all_of(mesh.surface_tangents, finite<4>) ||
        !std::ranges::all_of(source.secondary_texcoords, finite<2>) || !std::ranges::all_of(source.vertex_colors, finite<4>) ||
        !std::ranges::all_of(mesh.indices, [vertices](const uint32_t index) { return index < vertices; }))
        return false;
    if (profile != Profile::curtain) return mesh.skin.empty() && source.bindings.empty() && !mesh.joint_count;
    return source.bindings.size() == home_probe_curtain_bindings && mesh.joint_count == home_probe_curtain_bindings &&
        mesh.skin.size() == vertices && std::ranges::all_of(source.bindings, [](const auto& binding) {
            return binding.bone < home_probe_curtain_bones && finite(binding.inverse);
        }) && std::ranges::all_of(mesh.skin, [](const auto& influence) {
            return valid_influence(influence, home_probe_curtain_bindings);
        });
}
}

uint32_t OffscreenRenderer::Impl::register_home_room_probe_shell(const HomeRoomProbeShellKey& key,
                                                                 const HomeRoomProbeShellSource& source) {
    auto& gpu = home_room_probe_;
    if (const auto cached = gpu.shell_handles.find(key); cached != gpu.shell_handles.end()) return cached->second;
    using Profile = HomeRoomProbeShellProfile;
    const auto profile = source.profile;
    const bool ceiling = profile == Profile::ceiling || profile == Profile::entrance_ceiling;
    const bool glass = profile == Profile::window_glass;
    if (key.section.model.empty() || !home_room_probe_floor_shape(key.section.room_size) ||
        !valid_home_probe_shell_geometry(source) || source.opacity.has_value() != glass ||
        source.occlusion.has_value() != (ceiling || profile == Profile::landing) ||
        !(source.material.ibl_const_albedo_brightness > 0.f) || !std::isfinite(source.material.ibl_const_albedo_brightness) ||
        !(source.dielectric_f0 >= 0.f && source.dielectric_f0 <= 1.f) ||
        (glass && (!(source.material.const_float0 > 0.f) || !std::isfinite(source.material.const_float0) ||
                   !(source.material.const_float1 >= 0.f && source.material.const_float1 <= 1.f))))
        throw std::invalid_argument("Invalid original Home cube shell");
    if (!repeat_anisotropic_sampler_ || !clamp_v_anisotropic_sampler_ || properties_.limits.maxSamplerAnisotropy < 4.f)
        throw std::runtime_error("Home probe shells require the native 4x anisotropy samplers");
    if (gpu.assets.size() >= UINT32_MAX) throw std::length_error("Home probe shell handle space exhausted");

    const auto& mesh = source.mesh;
    HomeRoomProbeGpuAsset asset{};
    asset.index_count = static_cast<uint32_t>(mesh.indices.size());
    asset.index_offset = mesh.positions.size() * VkDeviceSize{sizeof(HomeRoomProbeShellVertex)};
    asset.shell = profile;
    asset.skin_bindings = source.bindings;
    asset.material[3][3] = source.dielectric_f0;
    // The admitted shell cube programs use the common roughness scale in this pass.
    asset.material[4] = {0.5f, source.material.ibl_const_albedo_brightness, 0.f, 0.f};
    // The glass's captured material bank sets its separate grazing lobe exponent to 20.
    asset.shell_controls = {static_cast<float>(profile), source.material.const_float0,
                            source.material.const_float1, glass ? 20.f : 0.f};
    const auto geometry_bytes = asset.index_offset + std::span(mesh.indices).size_bytes();

    constexpr std::array<uint8_t, 4> black{0, 0, 0, 255};
    std::array<HomeRoomProbeUpload, 5> uploads{};
    std::array<VkSampler, 4> samplers{};
    size_t count = 0;
    VkDeviceSize texture_bytes = 0;
    const auto add = [&](const HomeRoomProbeUpload& image, VkSampler sampler) {
        if (count < samplers.size()) samplers[count] = sampler;
        uploads[count++] = image;
        texture_bytes = texture_offset(texture_bytes, image) + image.rgba.size();
        for (const auto& mip : image.lower_mips) texture_bytes += mip.size();
    };
    const std::array formats{VK_FORMAT_BC1_RGBA_SRGB_BLOCK, VK_FORMAT_BC5_SNORM_BLOCK,
        profile == Profile::curtain ? VK_FORMAT_BC7_UNORM_BLOCK : VK_FORMAT_BC1_RGBA_UNORM_BLOCK};
    for (size_t i = 0; i < source.maps.size(); ++i) {
        const auto& image = source.maps[i];
        if (texture_format(image) != formats[i] || image.clamp || image.repeat_v || !image.anisotropic_4x ||
            image.lower_mips.size() + 1 != std::bit_width(std::max(image.width, image.height)) ||
            image.rgba.size() != texture_payload_bytes(image) || !valid_texture_mips(image) ||
            !supports_streamed_block_texture(image))
            throw std::invalid_argument("Invalid original Home shell texture");
        add({image.width, image.height, formats[i], texture_block_bytes(image), image.rgba, image.lower_mips},
            sampler_for(image));
    }
    const auto& auxiliary = glass ? source.opacity : source.occlusion;
    if (auxiliary) {
        const auto& map = *auxiliary;
        VkFormatProperties format{};
        vkGetPhysicalDeviceFormatProperties(physical_, VK_FORMAT_BC4_UNORM_BLOCK, &format);
        if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) ||
            !valid_home_room_probe_block_map(map) ||
            !supports_image(physical_, VK_FORMAT_BC4_UNORM_BLOCK, texture_usage, {map.width, map.height}))
            throw std::invalid_argument("Invalid original Home shell BC4 texture");
        const Texture sampler{.anisotropic_4x = true, .clamp_v = map.clamp_v};
        add({map.width, map.height, VK_FORMAT_BC4_UNORM_BLOCK, 8, map.mips.front(),
             std::span(map.mips).subspan(1)}, sampler_for(sampler));
    }
    const auto seed_slot = count;
    const bool need_seed = !gpu.seed.imageView;
    if (need_seed) add({1, 1, VK_FORMAT_R8G8B8A8_UNORM, 0, black, {}}, texture_sampler_);
    if (live_asset_bytes_ + geometry_bytes + texture_bytes > (512ull << 20))
        throw std::length_error("Home probe shell exceeds the graphics cache budget");

    const auto handle = static_cast<uint32_t>(gpu.assets.size());
    gpu.assets.reserve(gpu.assets.size() + 1);
    const auto entry = gpu.shell_finishes.try_emplace(key).first;
    std::array<Image, 5> images{};
    bool uploading = false;
    try {
        gpu.shell_handles.emplace(key, handle);
        create_buffer(asset.geometry, geometry_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        void* data = nullptr;
        check(vkMapMemory(device_, asset.geometry.memory, 0, VK_WHOLE_SIZE, 0, &data), "map Home probe shell geometry");
        auto* vertices = static_cast<std::byte*>(data);
        constexpr HomeRoomProbeRow white{1.f, 1.f, 1.f, 1.f};
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            const HomeRoomProbeShellVertex vertex{
                {mesh.positions[i], mesh.surface_normals[i], mesh.surface_tangents[i], mesh.texcoords[i]},
                ceiling ? source.secondary_texcoords[i] : mesh.texcoords[i],
                source.vertex_colors.empty() ? white : source.vertex_colors[i],
                mesh.skin.empty() ? SkinInfluence{} : mesh.skin[i]};
            std::memcpy(vertices + i * sizeof(vertex), &vertex, sizeof(vertex));
        }
        std::memcpy(vertices + asset.index_offset, mesh.indices.data(), std::span(mesh.indices).size_bytes());
        vkUnmapMemory(device_, asset.geometry.memory);
        wait_for_submission();
        check(vkResetCommandPool(device_, command_pool_, 0), "reset Home shell upload commands");
        uploading = true;
        upload_texture_payloads(std::span<const HomeRoomProbeUpload>(uploads).first(count),
                                std::span(images).first(count), texture_bytes);
        uploading = false;

        auto& finish = entry->second;
        for (size_t i = 0; i < seed_slot; ++i) {
            finish.images[i] = images[i];
            finish.maps[i] = {samplers[i], images[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        }
        finish.maps[4] = auxiliary ? finish.maps[3] : finish.maps[0];
        finish.maps[3] = finish.maps[0];
        if (need_seed) {
            gpu.seed_image = images[seed_slot];
            gpu.seed = {texture_sampler_, gpu.seed_image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        }
        asset.maps = finish.maps;
        gpu.assets.push_back(std::move(asset));
        live_asset_bytes_ += geometry_bytes + texture_bytes;
    } catch (...) {
        if (uploading) {
            if (submission_unfinished_) vkDeviceWaitIdle(device_);
            vkResetCommandPool(device_, command_pool_, 0);
            destroy_buffer(texture_upload_);
            texture_upload_ = {};
            for (const auto& image : images) destroy_image(image);
        }
        destroy_buffer(asset.geometry);
        gpu.shell_handles.erase(key);
        gpu.shell_finishes.erase(entry);
        throw;
    }
    return handle;
}

std::optional<HomeRoomProbeIndexRange> OffscreenRenderer::Impl::resolve_home_room_probe_shell(
    const HomeRoomProbeShellKey& key, const std::array<float, 12>& model) const {
    const auto& gpu = home_room_probe_;
    const auto cached = gpu.shell_handles.find(key);
    if (cached == gpu.shell_handles.end() || !finite(model)) return std::nullopt;
    return HomeRoomProbeIndexRange{cached->second, 0, gpu.assets[cached->second].index_count, model};
}

uint32_t OffscreenRenderer::Impl::register_home_room_probe_environment(uint32_t binding,
                                                                       const HomeRoomProbeEnvironmentSource& source) {
    auto& gpu = home_room_probe_;
    if (const auto cached = gpu.environment_handles.find(binding); cached != gpu.environment_handles.end())
        return cached->second;
    const auto& mesh = source.mesh;
    const auto slots = room_environment::textures(binding);
    if (mesh.positions.size() != 4 || mesh.surface_normals.size() != mesh.positions.size() ||
        mesh.indices.size() != 6 || !mesh.front_faces_only || mesh.alpha_blend || mesh.alpha_cutoff ||
        !std::ranges::all_of(mesh.positions, finite<3>) || !std::ranges::all_of(mesh.surface_normals, finite<3>) ||
        !std::ranges::all_of(mesh.indices, [](uint32_t index) { return index < 4; }) ||
        std::ranges::any_of(slots, [](uint8_t index) { return index >= room_environment::texture_count; }))
        throw std::invalid_argument("Invalid original Home probe backdrop geometry or binding");
    if (!repeat_anisotropic_sampler_ || !clamp_anisotropic_sampler_ || properties_.limits.maxSamplerAnisotropy < 4.f)
        throw std::runtime_error("Home probe backdrops require 4x anisotropy");
    if (gpu.assets.size() >= UINT32_MAX) throw std::length_error("Home probe backdrop handle space exhausted");

    std::array<const Texture*, room_environment::texture_count> decoded{};
    for (const auto& [index, image] : source.images) {
        if (index >= decoded.size() || decoded[index] || std::ranges::find(slots, index) == slots.end() ||
            texture_format(image) != VK_FORMAT_BC1_RGBA_SRGB_BLOCK || image.width != 512 || image.height != 256 ||
            image.lower_mips.size() != 9 || image.rgba.size() != texture_payload_bytes(image) ||
            !valid_texture_mips(image) || !supports_streamed_block_texture(image))
            throw std::invalid_argument("Invalid original Home probe backdrop image");
        decoded[index] = &image;
    }
    std::array<HomeRoomProbeUpload, 5> uploads{};
    std::array<uint8_t, 4> pending{};
    size_t count = 0;
    VkDeviceSize bytes = 0;
    for (const auto index : slots) {
        if (!decoded[index]) throw std::invalid_argument("Missing original Home probe backdrop image");
        const auto& image = *decoded[index];
        const auto scheduled = std::span(pending).first(count);
        if (gpu.environment_images[index].handle || std::ranges::find(scheduled, index) != scheduled.end()) continue;
        pending[count] = index;
        uploads[count++] = {image.width, image.height, texture_format(image), texture_block_bytes(image),
                            image.rgba, image.lower_mips};
        bytes = texture_offset(bytes, image) + texture_storage_bytes(image);
    }
    constexpr std::array<uint8_t, 4> black{0, 0, 0, 255};
    const auto seed_slot = count;
    const bool need_seed = !gpu.seed.imageView;
    if (need_seed) {
        uploads[count++] = {1, 1, VK_FORMAT_R8G8B8A8_UNORM, 0, black, {}};
        bytes += black.size();
    }

    HomeRoomProbeGpuAsset asset{};
    asset.shell = HomeRoomProbeShellProfile::environment;
    asset.shell_controls[0] = static_cast<float>(*asset.shell);
    asset.index_count = static_cast<uint32_t>(mesh.indices.size());
    asset.index_offset = mesh.positions.size() * VkDeviceSize{sizeof(HomeRoomProbeShellVertex)};
    const auto geometry_bytes = asset.index_offset + std::span(mesh.indices).size_bytes();
    if (live_asset_bytes_ + geometry_bytes + bytes > (512ull << 20))
        throw std::length_error("Home probe backdrop exceeds the graphics cache budget");

    const auto handle = static_cast<uint32_t>(gpu.assets.size());
    gpu.assets.reserve(gpu.assets.size() + 1);
    const auto entry = gpu.environment_handles.emplace(binding, handle).first;
    std::array<Image, 5> images{};
    bool uploading = false;
    try {
        create_buffer(asset.geometry, geometry_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        void* mapped = nullptr;
        check(vkMapMemory(device_, asset.geometry.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "map Home probe backdrop geometry");
        auto* vertices = static_cast<std::byte*>(mapped);
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            const HomeRoomProbeShellVertex vertex{
                {mesh.positions[i], mesh.surface_normals[i], {1.f, 0.f, 0.f, 1.f}, {}}, {}, {}, {}};
            std::memcpy(vertices + i * sizeof(vertex), &vertex, sizeof(vertex));
        }
        std::memcpy(vertices + asset.index_offset, mesh.indices.data(), std::span(mesh.indices).size_bytes());
        vkUnmapMemory(device_, asset.geometry.memory);
        if (count) {
            wait_for_submission();
            check(vkResetCommandPool(device_, command_pool_, 0), "reset Home backdrop upload commands");
            uploading = true;
            upload_texture_payloads(std::span<const HomeRoomProbeUpload>(uploads).first(count),
                                    std::span(images).first(count), bytes);
            uploading = false;
            for (size_t i = 0; i < seed_slot; ++i) gpu.environment_images[pending[i]] = images[i];
            if (need_seed) {
                gpu.seed_image = images[seed_slot];
                gpu.seed = {texture_sampler_, gpu.seed_image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            }
        }
        for (size_t i = 0; i < slots.size(); ++i)
            asset.maps[i] = {i == 0 ? repeat_anisotropic_sampler_ : clamp_anisotropic_sampler_,
                            gpu.environment_images[slots[i]].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        asset.maps[4] = asset.maps[0];
        gpu.assets.push_back(std::move(asset));
        live_asset_bytes_ += geometry_bytes + bytes;
        reused_live_textures_ += slots.size() - seed_slot;
    } catch (...) {
        if (uploading) {
            if (submission_unfinished_) vkDeviceWaitIdle(device_);
            vkResetCommandPool(device_, command_pool_, 0);
            destroy_buffer(texture_upload_);
            texture_upload_ = {};
            for (const auto& image : images) destroy_image(image);
        }
        destroy_buffer(asset.geometry);
        gpu.environment_handles.erase(entry);
        throw;
    }
    return handle;
}

std::optional<HomeRoomProbeIndexRange> OffscreenRenderer::Impl::resolve_home_room_probe_environment(
    uint32_t binding, const std::array<float, 12>& model) const {
    const auto& gpu = home_room_probe_;
    const auto cached = gpu.environment_handles.find(binding);
    if (cached == gpu.environment_handles.end() || !finite(model)) return {};
    return HomeRoomProbeIndexRange{cached->second, 0, gpu.assets[cached->second].index_count, model};
}
