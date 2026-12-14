#include "nvn_visible_run.h"

#include <cstdlib>

using namespace nx::nvn;

namespace {
void check(bool condition) {
    if (!condition) std::abort();
}

}  // namespace

int main() {
    CmdList list;
    append_visible_call(list, 7, 0x1000);
    append_visible_call(list, 7, 0x2000);
    append_visible_call(list, 8, 0x3000);
    list.cmds.push_back(Cmd{Cmd::DispatchCompute});
    append_visible_call(list, 8, 0x3000);
    list.cmds.push_back(Cmd{Cmd::ReportCounter});
    append_visible_call(list, 8, 0x4000);
    list.cmds.push_back(Cmd{Cmd::SetRenderTargets});
    append_visible_call(list, 8, 0x5000);

    check(list.cmds.size() == 8);
    check(list.compacted_commands == 7);
    check(list.logical_size() == 15);
    const uint64_t handles[] = {7, 8, 8, 8, 8};
    const uint64_t expected_addresses[] = {0x1000, 0x2000, 0x3000, 0x3000, 0x4000, 0x5000};
    size_t group = 0, instance = 0;
    for (const Cmd& cmd : list.cmds) {
        if (!visible_call(cmd)) continue;
        check(cmd.a[0] == handles[group++]);
        for (uint64_t address : visible_addresses(list, cmd)) {
            const Cmd uniform = visible_uniform(address);
            check(uniform.op == Cmd::BindUniformBuffer && uniform.i[0] == 0 && uniform.i[1] == 1);
            check(uniform.a[0] == expected_addresses[instance++] && uniform.a[1] == 192);
        }
    }
    check(group == 5 && instance == 6);

    // Memory-query boundaries do not emit an NVN command but close a run.
    append_visible_call(list, 8, 0x6000, false);
    check(list.cmds.size() == 9 && list.logical_size() == 17);
    check(visible_addresses(list, list.cmds.back()).front() == 0x6000);
}
