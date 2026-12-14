#pragma once

#include <span>

#include "nvn.h"

namespace nx::nvn {

// ACNH 3.0.3 visibility-loop pairs, represented as one call and an ordered
// list of vertex bank 1 addresses. Uniform bytes stay live until replay.
inline bool visible_call(const Cmd& cmd) { return cmd.op == Cmd::CallList && cmd.n != 0; }

inline std::span<const uint64_t> visible_addresses(const CmdList& list, const Cmd& call) {
    return std::span(list.visible_addresses).subspan(size_t(call.a[1]), call.n);
}

inline Cmd visible_uniform(uint64_t address) {
    Cmd bind{Cmd::BindUniformBuffer};
    bind.i[1] = 1;
    bind.a[0] = address;
    bind.a[1] = 192;
    return bind;
}

inline void append_visible_call(CmdList& list, uint64_t handle, uint64_t address, bool extend = true) {
    const size_t offset = list.visible_addresses.size();
    list.visible_addresses.push_back(address);
    if (extend && !list.cmds.empty()) {
        Cmd& last = list.cmds.back();
        if (visible_call(last) && last.a[0] == handle && last.n != UINT32_MAX) {
            ++last.n;
            list.compacted_commands += 2;
            return;
        }
    }
    Cmd call{Cmd::CallList};
    call.a[0] = handle;
    call.a[1] = offset;
    call.n = 1;
    list.cmds.push_back(call);
    ++list.compacted_commands;
}

}  // namespace nx::nvn
