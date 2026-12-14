#pragma once

// Included only by the copied stock replay unit in the comparison player.
namespace grass_observe {

inline void stock_reference(const nx::nvn::Cmd& command, const nx::nvn::CmdList& parent) {
    using namespace nx::nvn;
    using namespace nx::vk;
    const U now = frame();
    if (!native_bypass::tagged(command) || !sink().range(now) || now != sink().start + 1) return;
    static std::atomic<bool> recorded{false};
    if (recorded.load(std::memory_order_relaxed)) return;
    const auto& state = *replay::g_state;
    if (!native_bypass::program_is_main_color(state.program)) return;

    Row row{row_kind, 4, now, parent.handle, command.a[8], state.program};
    auto read = [&](unsigned stage, unsigned bank, size_t offset, size_t count, unsigned first) {
        const auto& slot = state.uniforms[stage][bank];
        const size_t bytes = count * sizeof(float);
        if (!slot.address || offset > slot.size || bytes > slot.size - offset) return false;
        const auto* memory = replay::guest_bytes(slot.address);
        return memory && read_metadata(row.words.data() + first, reinterpret_cast<U>(memory + offset), bytes);
    };
    if (!read(1, 4, 0x374, 1, 0) || !read(0, 5, 0x280, 8, 1) ||
        !read(0, 4, 0x10, 16, 9) || !read(0, 5, 0x2d0, 4, 25))
        return;
    row.d = state.uniforms[1][4].address;
    row.e = state.uniforms[0][5].address;
    row.f = state.uniforms[0][4].address;
    if (!recorded.exchange(true, std::memory_order_relaxed)) sink().add(row);
}

}  // namespace grass_observe
