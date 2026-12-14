#pragma once

#include "native_capture.h"

namespace native_ao {

inline bool quad(const nx::nvn::Cmd& command) {
    return command.op == nx::nvn::Cmd::DrawElements && command.n == 4 && command.mask == 1 && command.i[0] == 6 &&
           !command.i[1] && !command.i[2] && command.i[3] == 1;
}

inline bool stock_signature(const nx::nvn::Targets& targets, bool indexed, const nx::nvn::Cmd& command,
                            const auto* vertex, const auto* fragment) {
    return indexed && quad(command) && targets.color_count == 1 && vertex && fragment &&
           vertex->hash == "395365e711e54f6f" && fragment->hash == "4bd11c4581afa25c";
}

inline bool stock_block(void* result, unsigned stage, unsigned bank, size_t offset, size_t size) {
    using namespace nx::nvn;
    const auto& slot = (*replay::g_state).uniforms[stage][bank];
    if (!slot.address || offset > slot.size || size > slot.size - offset) return false;
    const auto* address = replay::guest_bytes(slot.address);
    return address && native_capture::read_metadata(result, reinterpret_cast<native_capture::U>(address + offset), size);
}

inline native_capture::U stock_index_digest(native_capture::U address) {
    const auto* index = nx::nvn::replay::guest_bytes(address);
    std::array<uint8_t, 12> bytes{};
    if (!index || !native_capture::read_metadata(bytes.data(), reinterpret_cast<native_capture::U>(index), bytes.size()))
        return 0;
    native_capture::U digest = 14695981039346656037ull;
    for (const auto byte : bytes) digest = (digest ^ byte) * 1099511628211ull;
    return digest;
}

// Called at the ordinary draw issue point. This diagnostic only copies inputs.
inline void observe_stock(const nx::nvn::Targets& targets, bool indexed, const nx::nvn::Cmd& command,
                          const auto* vertex, const auto* fragment, const VkViewport& viewport,
                          const VkRect2D& scissor) {
    using namespace nx::nvn;
    using namespace native_capture;
    const auto now = frame();
    if (!sink().range(now) || !stock_signature(targets, indexed, command, vertex, fragment)) return;
    const auto* color = get<Texture>(targets.colors[0]);
    const auto* depth = get<Texture>(targets.depth);
    if (!color || !depth || color->width != 386 || color->height != 386 || depth->width != 386 || depth->height != 386)
        return;

    const auto& state = *replay::g_state;
    auto read = [&](Row& row, size_t first, unsigned stage, unsigned bank, size_t offset, size_t words) {
        return stock_block(row.words.data() + first, stage, bank, offset, words * sizeof(uint32_t));
    };
    const U digest = stock_index_digest(command.a[0]);
    if (!digest) return;

    Row row{83, 2, now, targets.colors[0], targets.depth, command.a[0], digest, (*replay::g_stats).total,
            state.program};
    if (!read(row, 0, 0, 1, 0, 12) || !read(row, 12, 0, 5, 0x2d0, 7) ||
        !read(row, 19, 1, 4, 0x44, 1)) return;
    row.words[20] = color->format;
    row.words[21] = depth->format;
    row.words[22] = state.depth.depth_func;
    row.words[23] = uint32_t(state.depth.depth_test) | (uint32_t(state.depth.depth_write) << 1) |
                    (uint32_t(state.depth.stencil_test) << 2) | (uint32_t(state.color.blend_enable[0]) << 3);
    row.words[24] = state.mask.mask[0];
    row.words[25] = uint32_t(state.polygon.cull);
    row.words[26] = uint32_t(state.polygon.front);
    row.words[27] = uint32_t(state.polygon.mode);
    std::memcpy(row.words.data() + 28, &viewport, 4 * sizeof(float));
    if (scissor.offset.x || scissor.offset.y || scissor.extent.width != 386 || scissor.extent.height != 386 ||
        color->samples || depth->samples || targets.views.level[0] || targets.views.layer[0] ||
        targets.views.level[8] || targets.views.layer[8]) row.subtype = 4;

    Row camera{83, 3, now, targets.colors[0], targets.depth, state.program};
    if (!read(camera, 0, 0, 0, 0, 12) || !read(camera, 12, 0, 0, 112, 16)) return;
    static thread_local Row previous;
    if (camera.frame != previous.frame || camera.a != previous.a || camera.b != previous.b ||
        camera.c != previous.c || camera.words != previous.words) {
        sink().add(camera);
        previous = camera;
    }
    sink().add(row);
}

}  // namespace native_ao
