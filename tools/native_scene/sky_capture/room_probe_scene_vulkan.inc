// Included from render.cpp after the room probe material writer.

namespace {

void verify_room_probe_submeshes(const RoomProbeSubmeshes& submeshes, size_t index_count) {
    if (submeshes.index_count != index_count)
        throw std::invalid_argument("room probe ranges do not match the original geometry");
    uint32_t end = 0;
    for (const auto& submesh : submeshes.submeshes) {
        if (submesh.first_index != end || !submesh.index_count || submesh.index_count % 3 ||
            submesh.index_count > submeshes.index_count - end || !valid_probe_bounds(submesh.local_bounds))
            throw std::invalid_argument("invalid room probe submesh range or bounds");
        end += submesh.index_count;
    }
    if (!submeshes.submeshes.empty() && end != submeshes.index_count)
        throw std::invalid_argument("room probe submeshes do not cover the original geometry");
}

void verify_room_probe_ground_geometry(const Mesh& mesh) {
    if (mesh.surface_normals.size() != mesh.positions.size() ||
        !std::ranges::all_of(mesh.positions, [](const auto& position) { return finite(position); }) ||
        !std::ranges::all_of(mesh.surface_normals, [](const auto& normal) { return finite(normal) && normal != RoomProbePoint{}; }))
        throw std::invalid_argument("invalid original room ground vertex geometry");
}

std::vector<RoomProbeGrassVertex> room_probe_ground_vertices(const Mesh& mesh) {
    verify_room_probe_ground_geometry(mesh);
    std::vector<RoomProbeGrassVertex> vertices;
    vertices.reserve(mesh.positions.size());
    for (size_t i = 0; i < mesh.positions.size(); ++i)
        vertices.push_back({mesh.positions[i], mesh.surface_normals[i]});
    return vertices;
}

}  // namespace

void OffscreenRenderer::Impl::register_room_probe_scene_material(RoomProbeOpaqueAssetKey key,
                                                                 const RoomProbeOpaqueSource& source,
                                                                 RoomProbeSubmeshes submeshes) {
    verify_room_probe_submeshes(submeshes, source.geometry.indices.size());
    const auto handle = register_room_probe_opaque(key, source, &submeshes);
    if (room_probe_scene_submeshes_.size() <= handle) room_probe_scene_submeshes_.resize(size_t{handle} + 1);
    if (!room_probe_scene_submeshes_[handle]) {
        room_probe_scene_submeshes_[handle] = std::move(submeshes);
        ++room_probe_scene_asset_epoch_;
    }
}

void OffscreenRenderer::Impl::register_room_probe_scene_windows(
    const RoomProbeWindowAsset& source, std::array<RoomProbeSubmeshes, room_probe_window_shapes.size()> submeshes) {
    auto& gpu = room_probe_opaque_;
    using Key = decltype(gpu.handles)::key_type;
    const std::array keys{
        Key{room_probe_window_archive, room_probe_window_model, room_probe_window_first_shape},
        Key{room_probe_window_archive, room_probe_window_model, room_probe_window_first_shape + 1},
    };
    const auto known = std::ranges::count_if(keys, [&](const auto& key) { return gpu.handles.contains(key); });
    if (known == static_cast<ptrdiff_t>(keys.size())) return;
    if (known) throw std::logic_error("partial greenhouse window asset registration");
    if (!bc_compression_ || !sampler_anisotropy_ || properties_.limits.maxSamplerAnisotropy < 4.f)
        throw std::runtime_error("greenhouse windows require BC compression and 4x anisotropy");
    if (gpu.assets.size() > invalid_room_probe_opaque_handle - keys.size())
        throw std::length_error("native room probe window handle space exhausted");

    for (size_t i = 0; i < keys.size(); ++i) {
        const auto& section = source.sections[i];
        verify_room_probe_submeshes(submeshes[i], section.indices.size());
        if (section.vertices.empty() || section.vertices.size() > UINT32_MAX || section.indices.empty() ||
            section.indices.size() % 3 || !finite(section.gradient_rows) ||
            !std::isfinite(section.emission_intensity) || section.emission_intensity < 0.f ||
            !std::ranges::all_of(section.vertices, [](const auto& vertex) {
                return finite(vertex.position) && finite(vertex.uv);
            }) || !std::ranges::all_of(section.indices, [&](uint32_t index) { return index < section.vertices.size(); }))
            throw std::invalid_argument("invalid original greenhouse window geometry");
    }

    std::array<RoomProbeOpaqueGpuAsset, keys.size()> assets{};
    const auto base = static_cast<RoomProbeOpaqueHandle>(gpu.assets.size());
    gpu.assets.reserve(gpu.assets.size() + keys.size());
    if (room_probe_scene_submeshes_.size() < gpu.assets.size() + keys.size())
        room_probe_scene_submeshes_.resize(gpu.assets.size() + keys.size());
    size_t registered = 0;
    bool recording = false;
    try {
        for (size_t i = 0; i < keys.size(); ++i) {
            gpu.handles.emplace(keys[i], base + static_cast<RoomProbeOpaqueHandle>(i));
            ++registered;
            auto& asset = assets[i];
            const auto& section = source.sections[i];
            asset.profile = RoomProbeOpaqueProfile::window_emission;
            asset.geometry_radii = greenhouse_geometry_radii(section.indices, submeshes[i],
                [&](uint32_t index) { return section.vertices[index].position; });
            asset.window_intensity = section.emission_intensity;
            asset.index_count = static_cast<uint32_t>(section.indices.size());
            asset.index_offset = std::span(section.vertices).size_bytes();
            asset.material_size = sizeof(section.gradient_rows);
            const auto index_bytes = std::span(section.indices).size_bytes();
            create_buffer(asset.geometry, asset.index_offset + index_bytes,
                          VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            void* mapped = nullptr;
            check(vkMapMemory(device_, asset.geometry.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "map room window geometry");
            std::memcpy(mapped, section.vertices.data(), asset.index_offset);
            std::memcpy(static_cast<std::byte*>(mapped) + asset.index_offset, section.indices.data(), index_bytes);
            vkUnmapMemory(device_, asset.geometry.memory);
            create_buffer(asset.material, asset.material_size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
            check(vkMapMemory(device_, asset.material.memory, 0, asset.material_size, 0, &mapped), "map room window gradient");
            std::memcpy(mapped, section.gradient_rows.data(), asset.material_size);
            vkUnmapMemory(device_, asset.material.memory);
        }
        if (!gpu.textures) gpu.textures = std::make_unique<RoomProbeOpaqueTextures>(device_, physical_);
        wait_for_submission();
        check(vkResetCommandPool(device_, command_pool_, 0), "reset room window upload commands");
        const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        check(vkBeginCommandBuffer(commands_, &begin), "begin room window texture upload");
        recording = true;
        const auto maps = gpu.textures->record_windows(commands_, source);
        submit_commands();
        gpu.textures->release_staging();
        for (auto& asset : assets) std::ranges::copy(maps, asset.maps.begin());
    } catch (...) {
        if (recording && !submission_unfinished_) vkResetCommandPool(device_, command_pool_, 0);
        for (const auto& asset : assets) {
            destroy_buffer(asset.geometry);
            destroy_buffer(asset.material);
        }
        while (registered) gpu.handles.erase(keys[--registered]);
        throw;
    }
    for (size_t i = 0; i < keys.size(); ++i) {
        gpu.assets.push_back(std::move(assets[i]));
        room_probe_scene_submeshes_[base + i] = std::move(submeshes[i]);
    }
    ++room_probe_scene_asset_epoch_;
}

void OffscreenRenderer::Impl::register_room_probe_scene_grass(RoomProbeOpaqueAssetKey key,
                                                              const RoomProbeGrassSource& source) {
    if (!room_probe_grass_section(key.archive, key.model, key.shape) || !source.geometry.park_grass ||
        !valid_park_grass(source.geometry, source.maps))
        throw std::invalid_argument("invalid original room grass");
    const auto material = park_grass_constants(*source.geometry.park_grass);
    const auto vertices = room_probe_ground_vertices(source.geometry);
    register_room_probe_ground(key, RoomProbeOpaqueProfile::grass, std::as_bytes(std::span(vertices)),
                               source.geometry.indices, source.submeshes,
                               std::as_bytes(std::span(&material, 1)), source.maps);
}

void OffscreenRenderer::Impl::register_room_probe_scene_soil_road(RoomProbeOpaqueAssetKey key,
                                                                  const RoomProbeSoilRoadSource& source) {
    const auto& material = source.material;
    if (!room_probe_soil_road_key(key.archive, key.model, key.shape) ||
        !std::ranges::all_of(material.uv_rows, [](const auto& row) { return finite(row); }) ||
        !finite(material.dry_edge) || !finite(material.wet_edge) || !finite(material.reflection) ||
        !finite(material.palette) || !finite(material.normals))
        throw std::invalid_argument("invalid original room soil road");
    const auto vertices = room_probe_ground_vertices(source.geometry);
    register_room_probe_ground(key, RoomProbeOpaqueProfile::soil_road, std::as_bytes(std::span(vertices)),
                               source.geometry.indices, source.submeshes,
                               std::as_bytes(std::span(&material, 1)), source.textures);
}

void OffscreenRenderer::Impl::register_room_probe_ground(RoomProbeOpaqueAssetKey key, RoomProbeOpaqueProfile profile,
    std::span<const std::byte> vertices, std::span<const uint32_t> indices, RoomProbeSubmeshes submeshes,
    std::span<const std::byte> material, std::span<const Texture> textures) {
    auto& gpu = room_probe_opaque_;
    const auto identity = std::tuple{std::string(key.archive), std::string(key.model), key.shape};
    if (gpu.handles.contains(identity)) return;
    const bool fringe = profile == RoomProbeOpaqueProfile::cliff_fringe;
    const bool proc_grass = profile == RoomProbeOpaqueProfile::proc_grass;
    const bool grass_xlu = profile == RoomProbeOpaqueProfile::grass_xlu;
    const auto stride = room_probe_vertex_stride(profile);
    const auto vertex_count = vertices.size() / stride;
    if (textures.size() != (room_probe_straight_alpha(profile) ? 6u : proc_grass ? 3u : 4u) || vertices.empty() ||
        vertices.size() % stride || vertex_count > UINT32_MAX || indices.empty() || indices.size() > UINT32_MAX ||
        indices.size() % 3 || !std::ranges::all_of(indices, [&](uint32_t index) { return index < vertex_count; }))
        throw std::invalid_argument("invalid original room ground geometry");
    verify_room_probe_submeshes(submeshes, indices.size());
    if (gpu.assets.size() == invalid_room_probe_opaque_handle)
        throw std::length_error("native room probe ground handle space exhausted");
    if (!bc_compression_ || !sampler_anisotropy_ || properties_.limits.maxSamplerAnisotropy < 4.f)
        throw std::runtime_error("native room ground needs BC compression and 4x anisotropy");

    const auto handle = static_cast<RoomProbeOpaqueHandle>(gpu.assets.size());
    gpu.assets.reserve(gpu.assets.size() + 1);
    if (room_probe_scene_submeshes_.size() <= handle) room_probe_scene_submeshes_.resize(size_t{handle} + 1);
    const auto entry = gpu.handles.emplace(identity, handle).first;
    RoomProbeOpaqueGpuAsset asset{};
    asset.profile = profile;
    asset.index_count = static_cast<uint32_t>(indices.size());
    asset.index_offset = vertices.size();
    asset.material_size = material.size_bytes();
    const auto index_bytes = indices.size_bytes();
    bool recording = false;
    auto* shared_maps = fringe ? &gpu.cliff_fringe_maps : profile == RoomProbeOpaqueProfile::grass ? &gpu.grass_maps : nullptr;
    try {
        asset.geometry_radii = greenhouse_geometry_radii(indices, submeshes, [&](uint32_t index) {
            RoomProbePoint position;
            std::memcpy(position.data(), vertices.data() + size_t{index} * stride, sizeof(position));
            return position;
        });
        create_buffer(asset.geometry, asset.index_offset + index_bytes,
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        void* mapped{};
        check(vkMapMemory(device_, asset.geometry.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "map room ground geometry");
        std::memcpy(mapped, vertices.data(), vertices.size());
        std::memcpy(static_cast<std::byte*>(mapped) + asset.index_offset, indices.data(), index_bytes);
        vkUnmapMemory(device_, asset.geometry.memory);
        create_buffer(asset.material, asset.material_size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        check(vkMapMemory(device_, asset.material.memory, 0, asset.material_size, 0, &mapped), "map room ground material");
        std::memcpy(mapped, material.data(), asset.material_size);
        vkUnmapMemory(device_, asset.material.memory);

        // Within each family the original sections share the same texture objects.
        if (shared_maps && *shared_maps) {
            asset.maps = **shared_maps;
        } else {
            if (!gpu.textures) gpu.textures = std::make_unique<RoomProbeOpaqueTextures>(device_, physical_);
            wait_for_submission();
            check(vkResetCommandPool(device_, command_pool_, 0), "reset room ground upload commands");
            const VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
            check(vkBeginCommandBuffer(commands_, &begin), "begin room ground texture upload");
            recording = true;
            if (fringe)
                asset.maps = gpu.textures->record_cliff_fringe(commands_, textures.first<6>());
            else if (grass_xlu) {
                std::optional<std::array<VkDescriptorImageInfo, 4>> shared;
                if (gpu.grass_maps) {
                    const auto& grass = *gpu.grass_maps;
                    shared = std::array{grass[0], grass[1], grass[2], grass[3]};
                }
                asset.maps = gpu.textures->record_grass_xlu(commands_, textures.first<6>(), shared ? &*shared : nullptr);
            }
            else if (proc_grass)
                std::ranges::copy(gpu.textures->record_proc_grass(commands_, textures.first<3>()), asset.maps.begin());
            else
                std::ranges::copy(gpu.textures->record_ground(commands_, profile, textures.first<4>()), asset.maps.begin());
            submit_commands();
            gpu.textures->release_staging();
            if (shared_maps) *shared_maps = asset.maps;
            if (grass_xlu && !gpu.grass_maps)
                gpu.grass_maps = std::array{asset.maps[0], asset.maps[2], asset.maps[4], asset.maps[5],
                                            VkDescriptorImageInfo{}, VkDescriptorImageInfo{}};
        }
    } catch (...) {
        if (recording && !submission_unfinished_) vkResetCommandPool(device_, command_pool_, 0);
        destroy_buffer(asset.geometry);
        destroy_buffer(asset.material);
        gpu.handles.erase(entry);
        throw;
    }
    gpu.assets.push_back(std::move(asset));
    room_probe_scene_submeshes_[handle] = std::move(submeshes);
    ++room_probe_scene_asset_epoch_;
}

void OffscreenRenderer::Impl::register_room_probe_scene_cliff_fringe(RoomProbeOpaqueAssetKey key,
                                                                    const RoomProbeCliffFringeSource& source) {
    const auto& mesh = source.geometry;
    const auto& material = source.material;
    if (room_probe_cliff_fringe_shape(key.archive, key.model, key.shape).empty() ||
        mesh.texcoords.size() != mesh.positions.size() || mesh.vertex_coverage.size() != mesh.positions.size() ||
        !std::ranges::all_of(mesh.texcoords, [](const auto& uv) { return finite(uv); }) ||
        !std::ranges::all_of(mesh.vertex_coverage, [](float value) { return value >= 0.f && value <= 1.f; }) ||
        !finite(material.reflection) || !finite(material.edge) || !finite(material.alpha))
        throw std::invalid_argument("invalid original room cliff fringe");
    if (!room_probe_alpha_blend_supported(physical_))
        throw std::runtime_error("native room cliff fringe needs HDR alpha blending");
    verify_room_probe_ground_geometry(mesh);
    std::vector<RoomProbeCliffFringeVertex> vertices;
    vertices.reserve(mesh.positions.size());
    for (size_t i = 0; i < mesh.positions.size(); ++i)
        vertices.push_back({mesh.positions[i], mesh.surface_normals[i], mesh.texcoords[i], mesh.vertex_coverage[i]});
    register_room_probe_ground(key, RoomProbeOpaqueProfile::cliff_fringe, std::as_bytes(std::span(vertices)),
                               mesh.indices, source.submeshes,
                               std::as_bytes(std::span(&material, 1)), source.textures);
}

void OffscreenRenderer::Impl::register_room_probe_scene_proc_grass(RoomProbeOpaqueAssetKey key,
                                                                  const RoomProbeProcGrassSource& source) {
    const auto& material = source.material;
    if (!room_probe_proc_grass_section(key.archive, key.model, key.shape) || !finite(material.normal_uv) ||
        !finite(material.surface) || !finite(material.palette) ||
        !std::ranges::all_of(source.vertices, [](const auto& vertex) {
            return finite(vertex.position) && finite(vertex.normal) && vertex.normal != RoomProbePoint{} &&
                   vertex.pin >= 0.f && vertex.pin <= 1.f;
        })) throw std::invalid_argument("invalid original room procedural grass");
    register_room_probe_ground(key, RoomProbeOpaqueProfile::proc_grass, std::as_bytes(std::span(source.vertices)),
                               source.indices, source.submeshes, std::as_bytes(std::span(&material, 1)), source.maps);
}

void OffscreenRenderer::Impl::register_room_probe_scene_grass_xlu(RoomProbeOpaqueAssetKey key,
                                                                  const RoomProbeGrassXluSource& source) {
    const auto& mesh = source.geometry;
    const auto& material = source.material;
    if (!room_probe_grass_xlu_shape(key.archive, key.model, key.shape) ||
        mesh.texcoords.size() != mesh.positions.size() || source.vertex_tints.size() != mesh.positions.size() ||
        !std::ranges::all_of(mesh.texcoords, [](const auto& uv) { return finite(uv); }) ||
        !std::ranges::all_of(source.vertex_tints, [](const auto& color) { return finite(color); }) ||
        !std::ranges::all_of(material.uv, [](const auto& row) { return finite(row); }) ||
        !finite(material.reflection) || !finite(material.edge) || !finite(material.coverage))
        throw std::invalid_argument("invalid original room translucent grass");
    if (!room_probe_alpha_blend_supported(physical_))
        throw std::runtime_error("native room translucent grass needs HDR alpha blending");
    verify_room_probe_ground_geometry(mesh);
    std::vector<RoomProbeGrassXluVertex> vertices;
    vertices.reserve(mesh.positions.size());
    for (size_t i = 0; i < mesh.positions.size(); ++i)
        vertices.push_back({mesh.positions[i], mesh.surface_normals[i], mesh.texcoords[i], source.vertex_tints[i]});
    register_room_probe_ground(key, RoomProbeOpaqueProfile::grass_xlu, std::as_bytes(std::span(vertices)),
                               mesh.indices, source.submeshes, std::as_bytes(std::span(&material, 1)), source.textures);
}

std::optional<std::vector<RoomProbeOpaqueRange>> OffscreenRenderer::Impl::resolve_room_probe_scene_face(
    const RoomProbeScene& scene, const RoomProbeSceneFace& face) const {
    if (!valid_room_probe_opaque_pass(room_probe_opaque_pass(face.environment))) return {};
    std::vector<RoomProbeOpaqueRange> result;
    result.reserve(face.ranges.size());
    for (const auto& range : face.ranges) {
        if (range.lod || range.model >= scene.models.size()) return {};
        const auto& original = scene.models[range.model];
        const auto key = std::tuple{std::string(RoomProbeSceneModel::name(original.archive)),
            std::string(RoomProbeSceneModel::name(original.model)), uint32_t{range.shape}};
        const auto asset = room_probe_opaque_.handles.find(key);
        if (asset == room_probe_opaque_.handles.end()) return {};
        const auto handle = asset->second;
        if (handle >= room_probe_scene_submeshes_.size() || !room_probe_scene_submeshes_[handle]) return {};
        const auto profile = room_probe_opaque_.assets[handle].profile;
        if (room_probe_uses_black_ground(profile) && (face.environment.flags & room_probe_black_ground) == 0) return {};
        const auto& submeshes = *room_probe_scene_submeshes_[handle];
        const bool cull = range.selection == RoomProbeSceneRange::Selection::volume;
        if (cull && !face.culling) return {};
        const auto indices = cull ? select_greenhouse_probe_range(submeshes, range.world_from_model, *face.culling)
                                  : authored_room_probe_range(submeshes, range.first_submesh, range.submesh_count);
        if (!indices) {
            if (cull) continue;
            return {};
        }
        if (profile == RoomProbeOpaqueProfile::window_emission && !valid_room_probe_scene_windows(face.environment))
            return {};
        if (room_probe_ground_lighting(profile) &&
            (!face.environment.grass_controls ||
             !room_probe_grass_uniform(scene.eye, *face.environment.grass_controls, face.environment))) return {};
        if (profile == RoomProbeOpaqueProfile::proc_grass && !room_probe_proc_grass_uniform(face.environment)) return {};
        result.push_back({handle, indices->first_index, indices->index_count, range.world_from_model});
    }
    if (!room_probe_opaque_ready(result)) return {};
    return result;
}

void OffscreenRenderer::Impl::create_room_probe_scene_targets() {
    if (room_probe_scene_cube_) return;
    auto cube = std::make_unique<ParkProbeCube>(physical_, device_);
    room_probe_scene_atlas_ = std::make_unique<ParkProbeAtlas>(
        device_, physical_, cube->sampled_cube(), VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT);
    room_probe_scene_cube_ = std::move(cube);
}

void OffscreenRenderer::Impl::prewarm_room_probe_scene() {
    create_room_probe_scene_targets();
    auto profiles = (1u << room_probe_opaque_.pipelines.size()) - 1u;
    if (!room_probe_alpha_blend_supported(physical_))
        profiles &= ~(room_probe_profile_bit(RoomProbeOpaqueProfile::cliff_fringe) |
                      room_probe_profile_bit(RoomProbeOpaqueProfile::grass_xlu));
    create_room_probe_opaque_pipelines(room_probe_scene_cube_->render_pass(), profiles);
}

bool OffscreenRenderer::Impl::verify_room_probe_background(const RoomProbeScene& scene, size_t index,
                                                           std::span<const RoomProbeOpaqueRange> ranges) const {
    const auto& face = scene.faces[index];
    if (!(face.environment.flags & room_probe_evaluated_black_background)) return false;
    const auto depth = greenhouse_black_probe_depth(face.clip_from_world, scene.eye, index);
    const auto hull = greenhouse_black_probe_hull("IdrMuseumInsect_0", scene.eye, greenhouse_black_vr_transform, true);
    if (!depth || !hull) return false;

    std::vector<RoomProbeBlackWriterBound> writers;
    writers.reserve(ranges.size());
    for (const auto& range : ranges) {
        const auto& asset = room_probe_opaque_.assets[range.handle];
        switch (asset.profile) {
        case RoomProbeOpaqueProfile::cliff_fringe:
        case RoomProbeOpaqueProfile::grass_xlu:
            writers.push_back({RoomProbeBlackWriterOrder::later_source_alpha, 0., true, true});
            continue;
        case RoomProbeOpaqueProfile::room_surface:
        case RoomProbeOpaqueProfile::room_detail:
        case RoomProbeOpaqueProfile::wall_surface:
        case RoomProbeOpaqueProfile::cutout_foliage:
        case RoomProbeOpaqueProfile::wood_fence:
        case RoomProbeOpaqueProfile::window_emission:
        case RoomProbeOpaqueProfile::grass:
        case RoomProbeOpaqueProfile::soil_road:
        case RoomProbeOpaqueProfile::proc_grass:
            break;
        default:
            return false;
        }
        RoomProbePoint displacement{};
        if (asset.profile == RoomProbeOpaqueProfile::proc_grass) {
            const auto& wind = face.environment.proc_grass_wind;
            if (!wind || !valid_room_probe_proc_grass_wind(*wind)) return false;
            const auto bounded = [](const auto& row) {
                return std::ranges::all_of(row, [](float value) { return std::abs(value) <= 1e4f; });
            };
            if (!bounded(wind->wave) || !bounded(wind->gust) || !bounded(wind->phase)) return false;
            const double amplitude = std::abs(double(wind->phase[1])) *
                (std::abs(double(wind->wave[1])) + .2 * std::abs(double(wind->gust[1]) * wind->phase[2]));
            // Both shader offsets are at most the bend magnitude, plus the inverse-length epsilon.
            const auto maximum = static_cast<float>(amplitude * 1.0001 + .001);
            displacement = {maximum, maximum, 0.f};
        }
        const bool anchored = range.world_from_model == greenhouse_rigid_writer_transform;
        if (!anchored && !std::ranges::all_of(range.world_from_model, [](float value) { return std::abs(value) <= 1024.f; }))
            return false;
        uint32_t covered = 0;
        double farthest = 0.;
        const uint32_t end = range.first_index + range.index_count;
        for (const auto& part : asset.geometry_radii) {
            if (part.first_index < range.first_index || part.first_index + part.index_count > end) continue;
            if (anchored) {
                farthest = std::max(farthest, part.fixed_radius + std::hypot(displacement[0], displacement[1], displacement[2]));
            } else {
                const auto radius = black_probe_writer_radius(part.bounds, range.world_from_model, scene.eye, displacement);
                if (!radius) return false;
                farthest = std::max(farthest, *radius);
            }
            covered += part.index_count;
        }
        if (covered != range.index_count) return false;
        writers.push_back({RoomProbeBlackWriterOrder::prior_depth_write, farthest, true, true});
    }
    return room_probe_black_seed_matches_radiance({scene.eye, (*depth)[0], (*depth)[1], true, true, true, true},
                                                   *hull, writers);
}

void OffscreenRenderer::Impl::record_room_probe_scene(const RoomProbeScene* scene, uint64_t source_frame,
                                                      RenderReport& report) {
    if (!scene) {
        room_probe_scene_cycle_.next(nullptr, false, source_frame);
        room_probe_scene_readiness_.reset();
        return;
    }
    const auto room = scene->room_identity;
    const bool coverage_claimed = room_probe_scene_complete(*scene);
    const bool background_observed = std::ranges::all_of(scene->faces, [](const auto& face) {
        return (face.environment.flags & room_probe_evaluated_black_background) != 0;
    });
    const auto& ready = room_probe_scene_readiness_;
    if (!ready || ready->room != room || ready->revision != scene->revision || ready->asset_epoch != room_probe_scene_asset_epoch_ ||
        ready->coverage_claimed != coverage_claimed || ready->background_observed != background_observed) {
        bool assets_ready = valid_room_probe_scene(*scene);
        bool verified = assets_ready && coverage_claimed && background_observed && room_probe_greenhouse_shell(*scene);
        for (size_t i = 0; assets_ready && i < scene->faces.size(); ++i) {
            const auto ranges = resolve_room_probe_scene_face(*scene, scene->faces[i]);
            assets_ready = ranges.has_value();
            verified = assets_ready && verified && verify_room_probe_background(*scene, i, *ranges);
        }
        room_probe_scene_readiness_ = RoomProbeSceneReadiness{room, scene->revision, room_probe_scene_asset_epoch_,
                                                             assets_ready, coverage_claimed, background_observed, verified};
    }
    // A pending revision cannot replace the previous complete atlas for this same visit.
    const auto work = room_probe_scene_cycle_.next(scene, ready->ready && (!coverage_claimed || ready->verified), source_frame);
    if (work) {
        create_room_probe_scene_targets();
        if (work->filtering()) {
            const auto& lighting = room_probe_scene_cycle_.building()->illuminance;
            room_probe_scene_atlas_->record(commands_, work->slot, room_probe_scene_cycle_.initialized(work->slot),
                                           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                           lighting.base, lighting.diffuse);
            report.room_probe_atlas_updated = true;
            report.room_probe_atlas_complete = room_probe_scene_complete(*room_probe_scene_cycle_.building());
        } else {
            const auto& building = *room_probe_scene_cycle_.building();
            const auto& face = building.faces[work->face];
            const auto ranges = resolve_room_probe_scene_face(building, face);
            if (!ranges) throw std::logic_error("a registered room probe face became unavailable");
            if (!work->prior_slot && !room_probe_scene_seed_.imageView)
                room_probe_scene_seed_ = room_probe_opaque_.textures->record_black_seed(commands_);
            const auto prior = work->prior_slot ? room_probe_scene_atlas_->sampled(*work->prior_slot) : room_probe_scene_seed_;
            const auto window_lighting = face.environment.window_lighting ? &*face.environment.window_lighting : nullptr;
            if (!prepare_room_probe_opaque_face(room_probe_scene_cube_->render_pass(), *ranges, prior,
                                                face.environment, building.eye))
                throw std::logic_error("a validated room probe face could not be prepared");
            const auto background = (face.environment.flags & room_probe_opaque_black_background)
                ? ParkProbeCube::BackgroundClear::opaque_black : ParkProbeCube::BackgroundClear::transparent_black;
            room_probe_scene_cube_->record_face(commands_, work->face, [&](VkCommandBuffer command) {
                record_room_probe_opaque_face(command, *ranges, face.clip_from_world, building.eye, prior, window_lighting);
            }, background);
            report.room_probe_face = work->face;
            report.room_probe_authored_draws = static_cast<uint32_t>(std::ranges::count(
                face.ranges, RoomProbeSceneRange::Selection::authored, &RoomProbeSceneRange::selection));
            for (const auto& range : *ranges) {
                const auto profile = room_probe_opaque_.assets[range.handle].profile;
                report.room_probe_blended_draws += room_probe_straight_alpha(profile);
                report.room_probe_animated_draws += profile == RoomProbeOpaqueProfile::proc_grass;
            }
        }
        room_probe_scene_cycle_.recorded(*work);
    }
    report.room_probe_atlas_ready |= room_probe_scene_cycle_.active_slot(room).has_value();
}
