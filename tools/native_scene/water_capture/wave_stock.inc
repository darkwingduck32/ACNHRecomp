// Private attachment witness for the two full water-field passes.
struct WaveWitness {
    GpuImage* output = nullptr;
    uint64_t tag = 0;
};

struct WaveDraw {
    GpuImage* output = nullptr;
    std::array<GpuImage*, 2> inputs{};
    std::array<const ResolvedTexture*, 2> bindings{};
    std::array<uint32_t, 8> uniforms{};
    uint64_t uniform_address = 0;
    uint64_t uniform_size = 0;
    bool height = false;
};

static bool wave_image(const GpuImage* img, VkFormat format) {
    return img && img->image && img->format == format && img->width == 256 && img->height == 256 &&
           img->levels == 1 && img->layers == 1 && img->layout != VK_IMAGE_LAYOUT_UNDEFINED;
}

static void wave_seed(VkCommandBuffer cb, GpuImage& power, GpuImage& history) {
    static const auto* seed = std::getenv("NX_NATIVE_RIVER_WAVE_NONZERO");
    if (!seed || std::strcmp(seed, "1")) return;
    constexpr uint32_t side = 256;
    constexpr uint32_t pixels = side * side;
    constexpr std::array<uint16_t, 8> values{0, 0x3000, 0xb500, 0x3900, 0xbc00, 0x2400, 0x2b00, 0xb100};
    const auto upload = staging_alloc(pixels * 3 * sizeof(uint16_t));
    if (!upload.buffer || !upload.ptr) return;
    auto* texels = reinterpret_cast<uint16_t*>(upload.ptr);
    for (uint32_t y = 0; y < side; ++y) {
        for (uint32_t x = 0; x < side; ++x) {
            const uint32_t at = y * side + x;
            texels[at] = (x + y) % 5 ? 0 : values[(x ^ y) & 7];
            texels[pixels + at * 2] = values[(x + y * 3) & 7];
            texels[pixels + at * 2 + 1] = values[(x * 5 + y * 2) & 7];
        }
    }
    for (auto* image : {&power, &history}) {
        const auto back = image->layout;
        transition(cb, *image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.bufferOffset = upload.offset + (image == &power ? 0 : pixels * sizeof(uint16_t));
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {side, side, 1};
        p_vkCmdCopyBufferToImage(cb, upload.buffer, image->image, image->layout, 1, &copy);
        transition(cb, *image, back);
    }
    log("river-wave synthetic-input %u %u", side, side);
}

static WaveDraw wave_draw(const Targets& targets, const ShaderInfo* vs, const ShaderInfo* fs) {
    if (!vs || !fs || vs->hash != "0868ddfdd7d84d1f" || !river_material_frame() ||
        parallel_replay_on() || replay_slot() != 0 ||
        nx::g_frame.load(std::memory_order_relaxed) != river_material_frame() + 1 ||
        targets.color_count != 1 || targets.depth) return {};
    const bool height = fs->hash == "8ca03f9518cdc39c";
    if (!height && fs->hash != "08d77ec4d58136e4") return {};
    auto* output = image_of(targets.colors[0]);
    if (!wave_image(output, VK_FORMAT_R16G16_SFLOAT)) return {};

    const Range* uniform = nullptr;
    for (const auto& entry : fs->refl.bindings) {
        if (entry.set == 0 && entry.binding == 22 && entry.nvn.source == NvnSource::UniformBlock &&
            entry.nvn.index >= 0 && entry.nvn.index < 18) {
            uniform = &(*g_state).uniforms[1][entry.nvn.index];
            break;
        }
    }
    WaveDraw draw{};
    draw.output = output;
    draw.height = height;
    const auto* source = uniform && uniform->size >= sizeof(draw.uniforms)
        ? river_gpu_bytes(uniform->address, sizeof(draw.uniforms)) : nullptr;
    if (!source) return {};
    std::memcpy(draw.uniforms.data(), source, sizeof(draw.uniforms));
    draw.uniform_address = uniform->address;
    draw.uniform_size = uniform->size;

    const auto& samples = *g_textures;
    for (size_t i = 0; i < samples.bindings.size(); ++i) {
        const auto [shader, descriptor] = samples.bindings[i];
        if (shader != fs || descriptor->binding < 128 || descriptor->binding > (height ? 129u : 128u))
            continue;
        const auto index = descriptor->binding - 128;
        if (draw.bindings[index]) return {};
        const auto& sampled = samples.resolved[i];
        if (sampled.view.base_level || sampled.view.min_layer || sampled.view.swizzle) return {};
        auto* image = image_of(sampled.texture);
        const auto format = height && index == 0 ? VK_FORMAT_R16_SFLOAT : VK_FORMAT_R16G16_SFLOAT;
        if (!wave_image(image, format) || image == output) return {};
        draw.bindings[index] = &sampled;
        draw.inputs[index] = image;
    }
    return draw.inputs[0] && (!height || draw.inputs[1]) ? draw : WaveDraw{};
}

static WaveWitness wave_before(VkCommandBuffer cb, const Targets& targets,
                               const ShaderInfo* vs, const ShaderInfo* fs) {
    static const auto* enabled = std::getenv("NX_NATIVE_RIVER_WAVE_WITNESS");
    if (!enabled || std::strcmp(enabled, "1")) return {};
    const auto draw = wave_draw(targets, vs, fs);
    if (!draw.output) return {};
    const bool height = draw.height;
    const auto& words = draw.uniforms;
    static std::array<bool, 2> captured{};
    if (captured[height]) return {};
    captured[height] = true;
    constexpr uint64_t tag = 0xD4000000ull;
    const uint64_t index = height ? tag : tag + 4;
    const auto word = static_cast<unsigned long long>(index);
    draw_end_rendering(cb, 6);
    if (height) wave_seed(cb, *draw.inputs[0], *draw.inputs[1]);
    debug_snapshot(cb, *draw.inputs[0], index + 1);
    if (height) debug_snapshot(cb, *draw.inputs[1], index + 2);
    log("river-wave stage %llx %s %s %llx %x %x %x %x %x %x %x %x", word, vs->hash.c_str(),
        fs->hash.c_str(), static_cast<unsigned long long>(targets.colors[0]), words[0], words[1], words[2],
        words[3], words[4], words[5], words[6], words[7]);
    log("river-wave uniform %llx %llx %llu", word, static_cast<unsigned long long>(draw.uniform_address),
        static_cast<unsigned long long>(draw.uniform_size));
    for (size_t i = 0; i < (height ? 2u : 1u); ++i) {
        const auto& sampler = draw.bindings[i]->sampler;
        log("river-wave sample %llx %zu %llx %u %u %u %u %u", word, i,
            static_cast<unsigned long long>(draw.bindings[i]->texture), sampler.wrap[0], sampler.wrap[1],
            sampler.min_filter, sampler.mag_filter, sampler.compare_mode);
    }
    return {draw.output, index + 3};
}

static void wave_after(VkCommandBuffer cb, const WaveWitness& witness) {
    if (!witness.output) return;
    draw_end_rendering(cb, 6);
    debug_snapshot(cb, *witness.output, witness.tag);
}
