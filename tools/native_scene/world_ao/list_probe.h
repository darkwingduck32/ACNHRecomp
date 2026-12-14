#pragma once

#include "nvn_draw_state.h"
#include "splice_source.h"

namespace native_ao {

inline void observe_recorded(const nx::nvn::Targets& targets, const nx::nvn::CmdList& list, size_t ordinal,
                             int depth, const nx::nvn::Cmd& command) {
    using namespace nx::nvn;
    const U now = native_capture::frame();
    if (mode() != Mode::stock || !replay_window(now) || targets.color_count != 1) return;
    const auto* color = get<Texture>(targets.colors[0]);
    if (!color || color->width != 386 || color->height != 386 || color->format != 0x29) return;
    native_capture::Row row{84, uint32_t(command.op), now, list.handle, list.epoch, ordinal, U(depth),
                            targets.colors[0], (*replay::g_stats).total};
    std::memcpy(row.words.data(), command.a, 2 * sizeof(U));
    row.words[4] = command.n;
    row.words[5] = command.mask;
    std::memcpy(row.words.data() + 6, command.i, sizeof command.i);
    row.words[10] = uint32_t(list.cmds.size());
    native_capture::sink().add(row);
}

}  // namespace native_ao
