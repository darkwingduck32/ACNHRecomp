#pragma once

#include "nvn.h"
#include "live_window.h"
#include "present_feed.h"

namespace nx::nvn {
std::shared_ptr<CmdList> peek_list(uint64_t handle);
}

namespace native_presentation {

struct SubmitAudit {
    uint64_t commands{}, draws{}, dispatches{}, counters{}, counter_type0{}, uniform_updates{};
    uint64_t copy_to_cpu{}, copy_from_cpu{}, texture_copy{}, unresolved{};

    void scan(const nx::nvn::CmdList& list, unsigned depth = 0) {
        using nx::nvn::Cmd;
        commands += list.cmds.size();
        if (list.compacted_commands) ++unresolved;
        for (const Cmd& command : list.cmds) {
            switch (command.op) {
                case Cmd::CallList: {
                    const auto child = depth < 8 ? nx::nvn::peek_list(command.a[0]) : nullptr;
                    if (child)
                        scan(*child, depth + 1);
                    else
                        ++unresolved;
                    break;
                }
                case Cmd::DrawElements:
                case Cmd::DrawArrays:
                    ++draws;
                    break;
                case Cmd::DispatchCompute:
                    ++dispatches;
                    break;
                case Cmd::ReportCounter:
                    ++counters;
                    counter_type0 += command.n == 0;
                    break;
                case Cmd::UpdateUniformBuffer:
                    ++uniform_updates;
                    break;
                case Cmd::CopyTextureToBuffer:
                    ++copy_to_cpu;
                    break;
                case Cmd::CopyBufferToTexture:
                    ++copy_from_cpu;
                    break;
                case Cmd::CopyTextureToTexture:
                    ++texture_copy;
                    break;
                default:
                    break;
            }
        }
    }
};

inline void audit_submit(const std::vector<std::shared_ptr<nx::nvn::CmdList>>& lists) {
    using native_capture::live::FrameWindow;
    static const auto window = [] {
        const auto* trace = std::getenv("NX_NATIVE_SCENE_PRESENT_SUBMITS");
        const auto& source = native_capture::live::frame_window();
        if (!enabled() || !trace || std::string_view(trace) != "1" || !source.first) return FrameWindow{};
        const uint64_t delay = prepare_before_replay() ? 1 : 0;
        return FrameWindow{source.first + delay, source.last + delay};
    }();
    const uint64_t frame = nx::g_frame.load(std::memory_order_relaxed);
    if (!window.contains(frame))
        return;
    SubmitAudit audit;
    for (const auto& list : lists)
        audit.scan(*list);
    using Word = unsigned long long;
    const bool scene_ready = prepared_frame.load(std::memory_order_acquire) == frame;
    nx::log("native scene submit audit %llu %d %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu",
            Word(frame), int(scene_ready), Word(lists.size()), Word(audit.commands), Word(audit.draws),
            Word(audit.dispatches), Word(audit.counters), Word(audit.counter_type0), Word(audit.uniform_updates),
            Word(audit.copy_to_cpu), Word(audit.copy_from_cpu), Word(audit.texture_copy), Word(audit.unresolved));
}

}  // namespace native_presentation
