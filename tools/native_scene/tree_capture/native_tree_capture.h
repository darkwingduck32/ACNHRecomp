#pragma once
#include "native_foreground.h"

namespace native_tree_capture {
using native_capture::U;

struct Publisher {
    U component = 0;
    U root = 0;
};
inline thread_local Publisher publisher;

struct PublisherScope {
    Publisher previous;
    PublisherScope(U component, U root) : previous(publisher) {
        publisher = {component, root};
    }
    ~PublisherScope() { publisher = previous; }
};

inline void static_root(U model) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame)) return;
    // G3D ModelObj is embedded at +0xd8. Its first member is the ResModel.
    const U resource = nx::ld<U>(model + 0xd8);
    if (!resource || nx::ld<uint32_t>(resource) != 0x4c444d46u) return; // FMDL
    const U name = nx::ld<U>(resource + 8);
    if (!name) return;
    const auto length = nx::ld<uint16_t>(name);
    if (length != 11 && length != 13) return;
    std::array<char, 14> label{};
    native_capture::copy(label.data(), name + 2, length + 1);
    if (label[length] || label[length - 1] < '0' || label[length - 1] > '4') return;
    if (length == 11 ? std::memcmp(label.data(), "PltTreeOak", 10) != 0 :
                       std::memcmp(label.data(), "PltTreeCedar", 12) != 0) return;
    const U skeleton = nx::ld<U>(model + 0x110);
    if (!skeleton || nx::ld<uint16_t>(skeleton + 0x50) != 1) return;
    const U matrices = nx::ld<U>(skeleton + 0x20);
    if (!matrices) return;

    std::lock_guard guard(sink.lock);
    static std::array<unsigned, 3> counts{};
    auto& count = counts[frame + 1 - sink.start];
    if (count > 4096) return;
    if (count++ == 4096) {
        sink.add_locked({61, 0, frame});
        return;
    }
    native_capture::Row row{60, publisher.root ? 1u : 0u, frame, model, resource, skeleton,
                            0x38d6dac, publisher.component, publisher.root};
    native_capture::copy(row.words.data(), matrices, 64);
    std::memcpy(row.words.data() + 16, label.data(), length);
    sink.add_locked(row);
}

inline bool tree_field_item(uint16_t id) {
    return id == 60000 || (id >= 60005 && id <= 60009) ||
           (id >= 60085 && id <= 60088);
}

inline void foreground(U owner, U stack) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!owner || !sink.range(frame)) return;
    const auto pool = native_foreground::open(owner, stack);
    if (!pool.pool) return;
    std::lock_guard guard(sink.lock);
    static std::array<U, 3> last_owner{};
    U& seen = last_owner[frame + 1 - sink.start];
    if (seen == owner) return;
    if (seen != 0) {
        if (seen != U(-1)) sink.add_locked({63, 0, frame, 0, 0, 0, 0x10d79e0});
        seen = U(-1);
        return;
    }
    seen = owner;
    native_foreground::visit(pool, tree_field_item, [&](const auto& item) {
        const auto [record, slot, id, index, state] = item;
        native_capture::Row row{62, 0, frame, record, slot, id, 0x10d79e0, index, state};
        native_capture::copy(row.words.data(), record + 0x18, 36);
        native_capture::copy(row.words.data() + 9, slot + 0xb8, 52);
        sink.add_locked(row);
        native_capture::Row pose{64, 0, frame, record, slot, id, 0x10d79e0, index, state};
        native_capture::copy(pose.words.data(), slot + 8, 48);
        native_capture::copy(pose.words.data() + 12, slot + 0xec, 4);
        sink.add_locked(pose);
    });
}
}
