// Included beside draw_issue() in the private stock replay comparison only.
struct OakSectionWitness {
    const char* material;
    const char* vs;
    const char* fs;
    uint32_t index_count, vertex_bytes;
    uint64_t index_hash, vertex_hash;
};

constexpr OakSectionWitness oak_sections[] = {
    {"trunk", "354a057803bb2272", "0e872b593b4e0918", 2442, 21396,
     0x7edfcd27b20efa4dull, 0xe732c59628b482fdull},
    {"front", "bebac26ee1cafb03", "8bef664a0f83d73d", 1788, 11592,
     0x6f862376ac1b1d0eull, 0x4042b603e7d67f02ull},
    {"back", "bebac26ee1cafb03", "8bef664a0f83d73d", 459, 2544,
     0x0aa4502d8a20d94bull, 0xe970790a8d382696ull},
    {"camera-front", "bebac26ee1cafb03", "8bef664a0f83d73d", 7338, 47544,
     0x69cf46d7268c6985ull, 0x586681fdccc11e4aull},
};

const uint8_t* oak_physical_bytes(uint64_t address, uint64_t bytes) {
    uint64_t offset = 0;
    const auto* pool = pool_at_gpu(address, &offset);
    if (!pool || !pool->memory || !bytes || offset > pool->size || bytes > pool->size - offset)
        return nullptr;
    return reinterpret_cast<const uint8_t*>(pool->memory + offset);
}

uint64_t oak_fingerprint(uint64_t address, uint64_t bytes) {
    const auto* p = oak_physical_bytes(address, bytes);
    if (!p) return 0;
    const uint64_t width = std::min<uint64_t>(32, bytes);
    uint64_t hash = 14695981039346656037ull;
    for (uint64_t offset : {0ull, (bytes - width) / 2, bytes - width})
        for (uint64_t i = 0; i < width; ++i)
            hash = (hash ^ p[offset + i]) * 1099511628211ull;
    return hash;
}

bool oak_uniform(const Range& range, uint64_t offset, void* words, uint64_t bytes) {
    if (!range.address || offset > range.size || bytes > range.size - offset) return false;
    const auto* base = oak_physical_bytes(range.address, range.size);
    if (!base) return false;
    std::memcpy(words, base + offset, bytes);
    return true;
}

void oak_sample(uint64_t frame, uint64_t draw, const State& state, unsigned slot) {
    uint64_t object = 0;
    ViewInfo view;
    SamplerInfo sampler;
    texture_for(state.textures[1][slot], object, sampler, &view);
    const auto* texture = get<Texture>(object);
    if (!texture) {
        log("oak-color missing-sampler %llu %llu %u", frame, draw, slot);
        return;
    }
    const auto digest = oak_fingerprint(texture->gpu, texture->storage_size);
    log("oak-color sampler %llu %llu %u %llx %u %u %u %x %llu %016llx %u %u %u %u %u %x %x",
        frame, draw, slot, object, texture->width, texture->height, texture->levels,
        view.format ? view.format : texture->format, texture->storage_size, digest,
        sampler.wrap[0], sampler.wrap[1], sampler.min_filter, sampler.mag_filter,
        view.base_level, view.swizzle, texture->pool_swizzle.load(std::memory_order_relaxed));
}

void oak_color_reference(const Targets& targets, const Cmd& command, const ShaderInfo* vs, const ShaderInfo* fs) {
    static const uint64_t center = []() -> uint64_t {
        const char* enabled = std::getenv("NX_NATIVE_OAK_COLOR_WITNESS");
        const char* value = std::getenv("NX_NATIVE_TERRAIN_FRAME");
        if (!enabled || std::strcmp(enabled, "1") || !value || !*value || *value == '-') return 0;
        char* end = nullptr;
        const auto frame = std::strtoull(value, &end, 10);
        return !*end && frame > 1 && frame < 10000000 ? frame : 0;
    }();
    const uint64_t frame = nx::g_frame.load(std::memory_order_relaxed);
    if (!center || frame < center - 1 || frame > center + 1 || !vs || !fs ||
        replay_slot() != 0 || parallel_replay_on()) return;
    if (targets.color_count != 1 || !targets.depth || !(*g_state).mask.mask[0] ||
        command.i[1] != 0 || command.i[2] != 0 || command.i[3] > 1 || index_size(command.mask) != 2) return;
    const auto* color = get<Texture>(targets.colors[0]);
    if (!color || !((color->width == 1280 && color->height == 720) ||
                    (color->width == 1600 && color->height == 900))) return;

    const State& state = *g_state;
    const Range& vertices = state.vertex_buffers[0];
    const OakSectionWitness* section = nullptr;
    for (const auto& candidate : oak_sections) {
        if (uint32_t(command.i[0]) != candidate.index_count || vertices.size != candidate.vertex_bytes ||
            vs->hash != candidate.vs || fs->hash != candidate.fs) continue;
        if (oak_fingerprint(command.a[0], candidate.index_count * 2) == candidate.index_hash &&
            oak_fingerprint(vertices.address, vertices.size) == candidate.vertex_hash) section = &candidate;
    }
    if (!section) return;
    static uint64_t last_frame = 0;
    static unsigned count = 0;
    if (last_frame != frame) last_frame = frame, count = 0;
    if (count++ >= 128) {
        if (count == 129) log("oak-color frame-limit %llu", frame);
        return;
    }
    const auto draw = (*g_stats).total;
    const Range& shape_vs = state.uniforms[0][1];
    const Range& shape_fs = state.uniforms[1][1];
    const Range& material_vs = state.uniforms[0][4];
    const Range& material_fs = state.uniforms[1][3];
    std::array<uint32_t, 12> world{};
    std::array<uint32_t, 4> shape_params{};
    std::array<uint32_t, 8> srt{};
    std::array<uint32_t, 2> alpha{};
    if (!oak_uniform(shape_vs, 0x0, world.data(), sizeof world) ||
        !oak_uniform(shape_fs, 0x80, shape_params.data(), sizeof shape_params) ||
        !oak_uniform(material_vs, 0x10, srt.data(), sizeof srt) ||
        !oak_uniform(material_fs, 0xc8, alpha.data(), sizeof alpha)) {
        log("oak-color missing-uniform %llu %llu %s %llx %llu %llx %llu %llx %llu %llx %llu",
            frame, draw, section->material, shape_vs.address, shape_vs.size, shape_fs.address, shape_fs.size,
            material_vs.address, material_vs.size, material_fs.address, material_fs.size);
        return;
    }
    log("oak-color draw %llu %llu %s %s %s %llx %llx %u %u %llx %llx %llx %llx",
        frame, draw, section->material, section->vs, section->fs, targets.colors[0], targets.depth,
        color->width, color->height, shape_vs.address, shape_fs.address, material_vs.address, material_fs.address);
    log("oak-color params %llu %llu %08x %08x %08x %08x %08x %08x",
        frame, draw, shape_params[0], shape_params[1], shape_params[2], shape_params[3], alpha[0], alpha[1]);
    log("oak-color world %llu %llu %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x",
        frame, draw, world[0], world[1], world[2], world[3], world[4], world[5], world[6], world[7],
        world[8], world[9], world[10], world[11]);
    log("oak-color srt %llu %llu %08x %08x %08x %08x %08x %08x %08x %08x",
        frame, draw, srt[0], srt[1], srt[2], srt[3], srt[4], srt[5], srt[6], srt[7]);
    oak_sample(frame, draw, state, 0);
    oak_sample(frame, draw, state, 5);
    if (section->index_count != 2442) oak_sample(frame, draw, state, 4);
}
