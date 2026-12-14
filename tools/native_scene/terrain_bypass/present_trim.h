#pragma once

#include "native_bypass_runtime.h"
#include <string>

namespace native_trim {
using namespace nx::nvn;
using namespace nx::vk;
using native_bypass::Row;
using native_bypass::U;

enum class Outcome : uint32_t { skipped, frame, missing_image, forced_stock, child, state, target, source };

#ifdef NX_NATIVE_TERRAIN_PRESENT_LIVE_WINDOW
struct SubmitStats {
    static inline thread_local SubmitStats* active = nullptr;
    static constexpr size_t shape_count = native_bypass::color_shapes.size() + 1;
    SubmitStats* previous = nullptr;
    U replay = native_bypass::frame();
    U ready = 0, source = 0, spans = 0, leaves = 0, direct = 0, omitted = 0, fallback_draws = 0;
    std::array<U, 8> decisions{};
    std::array<U, shape_count> shape_leaves{};
    std::array<U, shape_count> shape_omitted{};
    bool measured = native_bypass::present_trim_live_only() && native_bypass::present_trim_frame(replay);

    SubmitStats() {
        if (!measured) return;
        previous = std::exchange(active, this);
        ready = native_presentation::prepared_frame.load(std::memory_order_acquire);
        if (ready) source = native_presentation::prepared_source.load(std::memory_order_relaxed);
    }

    void record(Outcome outcome, const Cmd& marker) {
        ++spans;
        leaves += marker.n;
        direct += U(marker.i[0]);
        decisions[size_t(outcome)] += 1;
        if (marker.mask < shape_leaves.size()) {
            shape_leaves[marker.mask] += marker.n;
            if (outcome == Outcome::skipped) shape_omitted[marker.mask] += marker.n;
        }
        if (outcome == Outcome::skipped) omitted += marker.n;
    }

    ~SubmitStats() {
        if (!measured) return;
        active = previous;
        using Word = unsigned long long;
        std::string shapes;
        const size_t slots = native_bypass::present_trim_expand_requested() ? shape_leaves.size() : 1;
        for (size_t slot = 0; slot < slots; ++slot)
            shapes += ' ' + std::to_string(shape_leaves[slot]) + ' ' + std::to_string(shape_omitted[slot]);
        nx::log("native terrain trim live %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu%s",
                Word(replay), Word(ready), Word(source), Word(spans), Word(leaves), Word(direct), Word(omitted),
                Word(decisions[0]), Word(decisions[1]), Word(decisions[2]), Word(decisions[3]),
                Word(decisions[4]), Word(decisions[5]), Word(decisions[6]), Word(decisions[7]),
                Word(fallback_draws), shapes.c_str());
    }
};
#endif

inline bool measure_fallback() {
#ifdef NX_NATIVE_TERRAIN_PRESENT_LIVE_WINDOW
    return SubmitStats::active != nullptr;
#else
    return false;
#endif
}

inline void note_fallback_draws(U actual) {
#ifdef NX_NATIVE_TERRAIN_PRESENT_LIVE_WINDOW
    SubmitStats::active->fallback_draws += actual;
#endif
}

inline bool try_span(const Targets& targets, const CmdList& list, const Cmd& marker, bool child_ok) {
#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
    if (!native_bypass::present_trim_enabled()) return false;
    const U now = native_bypass::frame();
    const U prepared = native_presentation::prepared_frame.load(std::memory_order_acquire);
    const U source = prepared ? native_presentation::prepared_source.load(std::memory_order_relaxed) : 0;
    const auto report = [&](Outcome outcome) {
#ifdef NX_NATIVE_TERRAIN_PRESENT_LIVE_WINDOW
        if (auto* stats = SubmitStats::active) stats->record(outcome, marker);
#endif
        if (!native_bypass::enabled()) return outcome == Outcome::skipped;
        const auto& state = *replay::g_state;
        Row row{66, uint32_t(outcome), now, marker.a[8], list.handle, marker.a[5], prepared, marker.n, marker.a[0]};
        row.words[0] = state.depth.depth_func;
        row.words[1] = state.depth.depth_test | (state.depth.depth_write << 1) | (state.depth.stencil_test << 2);
        row.words[2] = uint32_t(state.mask.mask[0]);
        row.words[3] = uint32_t(source);
        row.words[4] = uint32_t(source >> 32);
        row.words[5] = marker.mask;
        native_bypass::sink().add(row);
        return outcome == Outcome::skipped;
    };
    if (!native_bypass::present_trim_frame(now) || marker.a[5] + 1 != now) return report(Outcome::frame);
    if (const auto* flag = std::getenv("NX_NATIVE_TERRAIN_PRESENT_TRIM_FORCE_STOCK"); flag && !std::strcmp(flag, "1"))
        return report(Outcome::forced_stock);
    if (!prepared || prepared != now) return report(Outcome::missing_image);
    if (source != marker.a[5] || prepared != native_presentation::prepared_frame.load(std::memory_order_acquire))
        return report(Outcome::source);
    if (!child_ok || !marker.n || marker.n > 358) return report(Outcome::child);

    const auto& state = *replay::g_state;
    if (!native_bypass::program_is_main_color(state.program) || !state.depth.depth_test || state.depth.depth_write ||
            state.depth.stencil_test || state.depth.depth_func != 3 || state.color.blend_enable[0] ||
            state.mask.mask[0] != 15 || !state.render_enable || state.rasterizer_discard || state.alpha_to_coverage ||
            state.depth_bounds || state.depth_clamp || state.polygon.mode != 2 || state.polygon.cull != 2 ||
            state.depth_near != 0 || state.depth_far != 1 || std::getenv("NX_EQUAL_ALWAYS"))
        return report(Outcome::state);

    if (targets.color_count != 1 || !pass_open_on(targets) || targets.views.level[0] || targets.views.layer[0] ||
            targets.views.level[8] || targets.views.layer[8]) return report(Outcome::target);
    const auto* color = image_of(targets.colors[0]);
    const auto* depth = image_of(targets.depth);
    const auto extent = pass_extent();
    if (!color || !depth || color->nvn_format != 63 ||
            view_format(*color, targets.views.format[0]) != VK_FORMAT_R16G16B16A16_SFLOAT ||
            depth->format != VK_FORMAT_D32_SFLOAT || extent.width != 1280 || extent.height != 720)
        return report(Outcome::target);
    const auto full_rect = [&](const int32_t (&rect)[4]) {
        return rect[0] == 0 && rect[1] == 0 && rect[2] == int32_t(extent.width) && rect[3] == int32_t(extent.height);
    };
    if ((state.has_viewport && !full_rect(state.viewport)) || (state.has_scissor && !full_rect(state.scissor)))
        return report(Outcome::state);
    return report(Outcome::skipped);
#else
    return false;
#endif
}

}  // namespace native_trim
