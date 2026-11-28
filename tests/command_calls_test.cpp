#include "nvn.h"
#include "nvn_cmd_storage.h"
#include "../tools/experiments/acnh_visible_groups/visible_group.h"
#include <array>
#include <vector>

int main() {
    using namespace nx::nvn;
    CmdList list;
    list.append_calls(nullptr, 0);
    if (list.command_count() || !list.cmds.empty()) return 1;
    std::array<uint64_t, 3> handles{41, 17, 41};
    list.append_calls(handles.data(), 1);
    list.append_calls(handles.data() + 1, 2);
    list.cmds.emplace_back(Cmd::SetRenderTargets);
    list.cmds.emplace_back(Cmd::CallList).a[0] = 9;
    list.calls.push_back(9);
    list.append_calls(handles.data(), 2);
    handles.fill(0);

    const CmdList snapshot = list;
    if (snapshot.command_count() != 7 || snapshot.cmds.size() != 4 ||
        snapshot.cmds[1].op != Cmd::SetRenderTargets) return 2;
    std::vector<uint64_t> expanded;
    for (const Cmd& cmd : snapshot.cmds) {
        if (cmd.op != Cmd::CallList) continue;
        auto calls = snapshot.called_handles(cmd);
        expanded.insert(expanded.end(), calls.begin(), calls.end());
    }
    const std::vector<uint64_t> expected{41, 17, 41, 9, 41, 17};
    if (expanded != expected || snapshot.calls != expected) return 3;

    CmdList mixed;
    auto bind_call = [&](uint64_t address, int bank, uint64_t size, uint64_t handle) {
        Cmd& u = mixed.cmds.emplace_back(Cmd::BindUniformBuffer);
        u.i[1] = bank;
        u.a[0] = address;
        u.a[1] = size;
        mixed.append_calls(&handle, 1, true);
    };
    bind_call(300, 7, 128, 9);
    bind_call(11, 7, 128, 9);
    bind_call(0, 2, 128, 9);
    bind_call(360, 2, 0, 9);
    bind_call(400, 2, 0, 0);
    uint64_t ordinary[2] = {4, 5};
    mixed.append_calls(ordinary, 2, true);
    bind_call(2, 2, uint64_t(1) << 35, 9);
    if (mixed.command_count() != 14 || mixed.cmds.size() != 7) return 4;
    const CmdList copied = mixed;
    const std::vector<uint64_t> addresses{300, 11, 0, 360, 400};
    const std::vector<uint64_t> mixed_handles{9, 9, 9, 9, 0, 4, 5, 9};
    if (copied.uniform_addresses != addresses || copied.calls != mixed_handles) return 5;
    const auto first = copied.call_uniform_addresses(copied.cmds.front());
    if (first.size() != 2 || first[0] != 300 || first[1] != 11) return 6;
    if (!copied.call_uniform_addresses(copied.cmds[4]).empty() ||
        copied.cmds[5].op != Cmd::BindUniformBuffer || copied.cmds[5].a[1] != (uint64_t(1) << 35)) return 7;
    CmdList stages;
    for (int stage : {0, 1}) {
        auto& u = stages.cmds.emplace_back(Cmd::BindUniformBuffer);
        u.i[0] = stage;
        u.a[1] = 64;
        stages.append_calls(ordinary, 1, true);
    }
    stages.append_calls(ordinary, 1, false);
    if (stages.command_count() != 5 || stages.cmds.size() != 3 ||
        stages.cmds[0].i[0] != 0 || stages.cmds[1].i[0] != 1 ||
        !stages.call_uniform_addresses(stages.cmds[2]).empty()) return 8;
    CommandStorage spare;
    std::vector<Cmd> recording;
    recording.reserve(4096);
    recording.emplace_back(Cmd::SetViewport);
    const auto published = recording;
    spare.retain(1, recording);
    if (recording.size() != 1) return 9;
    recording.clear();
    const auto allocation = recording.data();
    spare.retain(1, recording);
    if (recording.capacity()) return 10;
    spare.restore(2, recording);
    if (recording.capacity()) return 11;
    spare.restore(1, recording);
    if (!recording.empty() || recording.data() != allocation) return 12;
    recording.emplace_back(Cmd::CallList);
    if (published[0].op != Cmd::SetViewport) return 13;
    std::vector<Cmd> small;
    small.reserve(8);
    spare.retain(1, small);
    if (!small.capacity()) return 14;
    recording.clear();
    spare.retain(1, recording);
    spare.restore(1, small);
    if (small.capacity() >= 4096) return 15;
    spare.restore(1, recording);
    if (recording.data() != allocation) return 16;

    CmdList visible;
    append_visible_group(visible, 41, 0x100);
    append_visible_group(visible, 41, 0x300);
    append_visible_group(visible, 17, 0x500);
    visible.cmds.emplace_back(Cmd::DispatchCompute);
    append_visible_group(visible, 17, 0x700);
    visible.append_calls(ordinary, 2, true);
    flush_visible_uniform(visible, 0x900);
    const CmdList submitted = visible;
    visible = {};
    if (submitted.command_count() != 12 || submitted.cmds.size() != 6 ||
        submitted.calls != std::vector<uint64_t>{4, 5} ||
        submitted.cmds[2].op != Cmd::DispatchCompute || submitted.cmds[5].a[0] != 0x900) return 17;
    expanded.clear();
    std::vector<uint64_t> instance_addresses;
    for (const auto& cmd : submitted.cmds) {
        if (cmd.op != Cmd::CallList) continue;
        visit_group_calls(submitted, cmd, [&](uint64_t handle) { expanded.push_back(handle); });
        if (visible_group(cmd)) {
            const auto span = visible_uniform_addresses(submitted, cmd);
            instance_addresses.insert(instance_addresses.end(), span.begin(), span.end());
        }
    }
    if (expanded != std::vector<uint64_t>{41, 41, 17, 17, 4, 5} ||
        instance_addresses != std::vector<uint64_t>{0x100, 0x300, 0x500, 0x700}) return 18;
    return 0;
}
