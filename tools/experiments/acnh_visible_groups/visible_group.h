#pragma once
#include "nvn.h"

namespace nx::nvn {
inline constexpr uint32_t kVisibleRun = 2;
inline constexpr size_t kVisibleScan = size_t(-1);

inline bool visible_group(const Cmd& command) {
    return command.op == Cmd::CallList && command.mask == kVisibleRun;
}
inline uint64_t visible_handle(const Cmd& command) { return command.a[0]; }
inline std::span<const uint64_t> visible_uniform_addresses(const CmdList& list, const Cmd& command) {
    return std::span(list.uniform_addresses).subspan(size_t(command.a[2]), size_t(command.a[1]));
}

template <class Fn>
inline void visit_group_calls(const CmdList& list, const Cmd& command, Fn fn) {
    if (visible_group(command)) {
        for (uint64_t i = 0; i < command.a[1]; ++i) fn(visible_handle(command));
    } else {
        for (uint64_t handle : list.called_handles(command)) fn(handle);
    }
}

inline void flush_visible_uniform(CmdList& list, uint64_t address) {
    Cmd bind{Cmd::BindUniformBuffer};
    bind.i[0] = 0;
    bind.i[1] = 1;
    bind.a[0] = address;
    bind.a[1] = 192;
    list.cmds.push_back(bind);
}

inline bool append_visible_group(CmdList& list, uint64_t handle, uint64_t address) {
    const size_t next_address = list.uniform_addresses.size();
    list.uniform_addresses.push_back(address);
    if (!list.cmds.empty()) {
        Cmd& last = list.cmds.back();
        if (visible_group(last) && visible_handle(last) == handle && last.a[1] < UINT32_MAX &&
            last.a[2] + last.a[1] == next_address) {
            ++last.a[1];
            list.combined_calls += 2;
            return false;
        }
    }
    Cmd command{Cmd::CallList};
    command.mask = kVisibleRun;
    command.i[0] = 0;
    command.i[1] = 1;
    command.n = 192;
    command.a[0] = handle;
    command.a[1] = 1;
    command.a[2] = next_address;
    list.cmds.push_back(command);
    ++list.combined_calls;
    list.scanned_size = kVisibleScan;
    return true;
}
}
