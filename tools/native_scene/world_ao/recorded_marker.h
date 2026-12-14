#pragma once

#include "nvn_visible_run.h"
#include "ao_stock.h"
#include "record_source.h"

namespace native_ao {

using namespace nx::nvn;

constexpr U marker_tag = 0x414F5350414E3031ull;

inline bool recorded_marker(const Cmd& command) {
    return visible_call(command) && command.a[2] == marker_tag;
}

inline RecordedIdentity recorded_identity(const Cmd& command) {
    return {command.a[5], command.a[0], command.a[4], command.a[3]};
}

inline U leaf_fingerprint(const Cmd& command) {
    U digest = 14695981039346656037ull;
    const auto hash = [&digest](const auto& value) {
        for (std::byte byte : std::as_bytes(std::span(&value, 1)))
            digest = (digest ^ std::to_integer<uint8_t>(byte)) * 1099511628211ull;
    };
    hash(command.op);
    hash(command.n);
    hash(command.mask);
    hash(command.a);
    hash(command.f);
    hash(command.i);
    hash(command.blob);
    return digest;
}

inline bool recorded_leaf(const CmdList& leaf) {
    return leaf.handle && leaf.cmds.size() == 1 && leaf.logical_size() == 1 && leaf.blobs.empty() &&
           leaf.calls.empty() && !leaf.own_dispatches && quad(leaf.cmds.front()) &&
           stock_index_digest(leaf.cmds.front().a[0]) == owned_index_digest;
}

void observe_sealed(const CmdList& list);

}  // namespace native_ao
