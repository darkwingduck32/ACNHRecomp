#include "live_capture.h"

#include <cstdlib>
#include <stdexcept>

using native_capture::U;
using namespace native_capture::live;

namespace nx {
std::atomic<uint64_t> g_frame{1380};
}

void require(bool ok) {
    if (!ok) std::abort();
}

template<class Attempt>
void require_rejected(Attempt attempt) {
    try {
        attempt();
    } catch (const std::runtime_error&) {
        return;
    }
    std::abort();
}

int main() {
    constexpr U manager = 17, base = 0x10000;
    const Placement plain{1, {1}, &base_ground_model};
    const Placement omitted{2, {2}, nullptr};
    const Placement later{3, {3}, &base_ground_model};
    Frame frame;
    require(frame.store({manager, base + 2 * node_stride}, {base, 2, 8}, later, true));
    require(frame.store({manager, base + node_stride}, {base, 1, 8}, omitted, true));
    require(frame.store({manager, base}, {base, 0, 8}, plain, true));
    const auto batch = frame.producer_batch({base, 8, 3}, {3, 0, 0.0});
    require(batch.catalog_nodes == 2 && batch.instances.size() == 2);
    require(batch.instances[0].model[0] == 1 && batch.instances[1].model[0] == 3);
    require(frame.accepts.calls == 0 && frame.instances().empty());
    require_rejected([&] { frame.producer_batch({base, 8, 3}, {4, 0, 0.0}); });
    require_rejected([&] { frame.producer_batch({base, 8, 3}, {3, 1, 0.0}); });
    require_rejected([&] { frame.producer_batch({base + 1, 8, 3}, {3, 0, 0.0}); });
    require_rejected([&] { frame.producer_batch({base, 8, 9}, {9, 0, 0.0}); });
    require(!frame.store({manager, base}, {base + 1, 0, 8}, plain, true));
    require(frame.store({manager, base}, {base + 1, 0, 8}, plain));

    Frame incomplete;
    require(incomplete.store({manager, base + node_stride}, {base, 1, 8}, plain, true));
    require_rejected([&] { incomplete.producer_batch({base, 8, 2}, {2, 0, 0.0}); });

    Frame keyed;
    require(!keyed.store({manager, base}, {base + 1, 0, 8}, plain, true));
    require_rejected([&] { keyed.producer_batch({base, 8, 1}, {0, 1, 0.0}); });

    require(_wputenv_s(L"NX_NATIVE_SCENE_LIVE_LIBRARY", L"projection-test") == 0);
    require(_putenv_s("NX_NATIVE_TERRAIN_FRAME", "1380") == 0);
    alignas(float) std::array<uint8_t, 0xb4> object{};
    const float clip_far = 100000, aspect = 16.0f / 9;
    std::memcpy(object.data() + 0x9c, &clip_far, sizeof(clip_far));
    std::memcpy(object.data() + 0xb0, &aspect, sizeof(aspect));
    const Mat44 matrix{1.0f};
    auto projection_frame = frame_data(1380);
    project(reinterpret_cast<U>(object.data()), reinterpret_cast<U>(matrix.data()), 0x3883ab0);
    require(projection_frame->projections.size() == 1 && projection_frame->projections[0].sources == 1);
    project(reinterpret_cast<U>(object.data()), reinterpret_cast<U>(matrix.data()), 0x37e567c);
    require(projection_frame->projections.size() == 1 && projection_frame->projections[0].sources == 3);
}
