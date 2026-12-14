#include "live_capture.h"

#include <barrier>
#include <cstdlib>
#include <thread>

using native_capture::U;
using namespace native_capture::live;

void require(bool ok) {
    if (!ok) std::abort();
}

int main() {
    constexpr U frame_id = 200, manager = 17, node = 0x10000;
    constexpr U next_id = frame_id + FrameRing::capacity;
    const Key key{manager, node};
    const SourceSlot hint{node, 0, 8};
    const Placement ground{1, {2}, &base_ground_model};

    FrameRing ring;
    auto pass = ring.acquire(frame_id);
    auto worker = ring.acquire(frame_id);
    require(pass && worker && pass.operator->() == worker.operator->());
    require(worker->store(key, hint, ground));
    require(worker->store({manager, node + node_stride}, {node, 1, 8}, ground));
    worker->producers.add(frame_id, true, Clock::now());
    pass->accept(key, false);
    pass->sealed.store(true, std::memory_order_relaxed);
    const auto* layout = pass->indexed.load();
    require(pass->instances().size() == 1 && pass->producers.total().dense == 1);
    pass = {};
    require(!ring.acquire(next_id));
    worker = {};

    auto next = ring.acquire(next_id);
    require(next && !ring.acquire(frame_id));
    require(next->instances().empty() && next->producers.total().dense == 0);
    require(!next->view && !next->sealed.load());
    require(next->store(key, hint, ground));
    require(next->indexed.load() == layout);
    next->producers.add(next_id, true, Clock::now());
    next->accept(key, false);
    require(next->instances().size() == 1 && next->producers.total().dense == 1);
    next->accept({manager, node + node_stride}, false);
    require(next->failed && next->instances().size() == 1);
    next = {};
    require(!ring.acquire(next_id + FrameRing::capacity));
    auto late_pass = ring.acquire(next_id);
    late_pass->sealed.store(true, std::memory_order_relaxed);
    late_pass = {};

    for (U id = 401; id < 501; ++id) {
        std::array<std::thread, 4> producers;
        std::barrier ready(producers.size() + 1);
        for (U index = 0; index < producers.size(); ++index)
            producers[index] = std::thread([&, index] {
                ready.arrive_and_wait();
                auto lease = ring.acquire(id);
                require(bool(lease));
                Placement placement = ground;
                placement.model[0] = float(id + index);
                require(lease->store({manager, node + index * node_stride}, {node, index, 8}, placement));
                lease->producers.add(id, true, Clock::now());
            });
        ready.arrive_and_wait();
        for (auto& producer : producers) producer.join();
        auto select = ring.acquire(id);
        require(select && select->producers.total().dense == 4);
        for (U index = 0; index < producers.size(); ++index)
            select->accept({manager, node + index * node_stride}, false);
        const auto instances = select->instances();
        require(instances.size() == producers.size());
        for (U index = 0; index < instances.size(); ++index)
            require(instances[index].model[0] == float(id + index));
        select->sealed.store(true, std::memory_order_relaxed);
    }
}
