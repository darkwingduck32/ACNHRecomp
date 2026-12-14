// Read-only witness added to the private stock draw unit.
struct RiverMaterialTag {
    uint64_t source = 0;
    uint64_t index = 0;
    bool conflict = false;
};

std::mutex river_material_lock;
std::array<RiverMaterialTag, 4> river_material_tags;

static uint64_t river_material_frame() {
    static const uint64_t center = [] {
        const auto* enabled = std::getenv("NX_NATIVE_RIVER_MATERIAL_WITNESS");
        const auto* frame = std::getenv("NX_NATIVE_TERRAIN_FRAME");
        if (!enabled || std::strcmp(enabled, "1") || !frame || !*frame) return uint64_t{0};
        char* end = nullptr;
        const auto id = std::strtoull(frame, &end, 10);
        return *end || id < 3 || id > 10000000 ? uint64_t{0} : uint64_t{id};
    }();
    return center;
}

void river_material_note(uint64_t source, uint64_t index) {
    const auto center = river_material_frame();
    if (!center || source + 1 < center || source > center + 1 || !index) return;
    std::lock_guard guard(river_material_lock);
    auto& tag = river_material_tags[source % river_material_tags.size()];
    if (tag.source > source) return;
    if (tag.source == source) {
        tag.conflict |= tag.index != index;
        return;
    }
    tag = {source, index};
    log("river-material source %llu %llx", static_cast<unsigned long long>(source), static_cast<unsigned long long>(index));
}

static const uint8_t* river_gpu_bytes(uint64_t address, uint64_t bytes) {
    uint64_t offset = 0;
    const auto* pool = pool_at_gpu(address, &offset);
    if (!pool || !pool->memory || offset > pool->size || bytes > pool->size - offset) return nullptr;
    return reinterpret_cast<const uint8_t*>(pool->memory + offset);
}

static void river_material_witness(const Targets& targets, const Cmd& command, const ShaderInfo* vs, const ShaderInfo* fs) {
    const uint64_t center = river_material_frame();
    const uint64_t replay = nx::g_frame.load(std::memory_order_relaxed);
    if (!center || replay < center || replay > center + 2 || parallel_replay_on() || replay_slot() != 0 ||
        command.i[0] != 4 || command.i[1] || command.i[2] || command.i[3] > 1 || index_size(command.mask) != 4 ||
        !vs || !fs || !targets.color_count) return;
    const uint64_t source = replay - 1;
    {
        std::lock_guard guard(river_material_lock);
        const auto& tag = river_material_tags[source % river_material_tags.size()];
        if (tag.source != source || tag.index != command.a[0] || tag.conflict) return;
    }
    constexpr std::array<uint32_t, 4> strip{2, 0, 3, 1};
    const auto* words = river_gpu_bytes(command.a[0], sizeof(strip));
    if (!words || std::memcmp(words, strip.data(), sizeof(strip)) != 0) return;
    const auto* color = get<Texture>(targets.colors[0]);
    if (!color) return;
    const auto draw = static_cast<unsigned long long>((*g_stats).done);
    const auto fs_hash = fs->hash.c_str();
    static std::set<std::tuple<uint64_t, uint64_t, std::string, std::string>> recorded;
    if (recorded.size() >= 24 || !recorded.emplace(replay, targets.colors[0], vs->hash, fs->hash).second) return;
    const auto& state = *g_state;
    log("river-material draw %llu %llu %llu %llx %s %s %llx %llx %u %u %x %u %u %u %u",
        static_cast<unsigned long long>(source), static_cast<unsigned long long>(replay), draw,
        static_cast<unsigned long long>(command.a[0]), vs->hash.c_str(), fs_hash,
        static_cast<unsigned long long>(targets.colors[0]), static_cast<unsigned long long>(targets.depth),
        color->width, color->height, color->format, state.mask.mask[0], state.depth.depth_test, state.depth.depth_write,
        state.color.blend_enable[0]);
    for (unsigned stage = 0; stage < 2; ++stage) {
        for (unsigned slot = 0; slot < 18; ++slot) {
            const auto& range = state.uniforms[stage][slot];
            const auto size = std::min<uint64_t>(range.size, 960);
            const auto* data = size ? river_gpu_bytes(range.address, size) : nullptr;
            if (!data) continue;
            std::string hex;
            constexpr char digits[] = "0123456789abcdef";
            hex.reserve(size * 2);
            for (uint64_t offset = 0; offset < size; ++offset) {
                hex.push_back(digits[data[offset] >> 4]);
                hex.push_back(digits[data[offset] & 15]);
            }
            log("river-material uniform %llu %u %u %llx %llu %s", draw, stage, slot,
                static_cast<unsigned long long>(range.address), static_cast<unsigned long long>(range.size), hex.c_str());
        }
        for (unsigned slot = 0; slot < 32; ++slot) {
            if (!state.textures[stage][slot]) continue;
            uint64_t address = 0;
            SamplerInfo sampler;
            ViewInfo view;
            texture_for(state.textures[stage][slot], address, sampler, &view);
            const auto* texture = get<Texture>(address);
            if (!texture) continue;
            log("river-material sampler %llu %u %u %llx %u %u %x %u %u %u %u %u", draw, stage, slot,
                static_cast<unsigned long long>(address), texture->width, texture->height,
                view.format ? view.format : texture->format, texture->levels, sampler.wrap[0], sampler.wrap[1],
                sampler.min_filter, sampler.mag_filter);
        }
    }
}
