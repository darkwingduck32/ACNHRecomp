#pragma once

bool native_ao::record_pair(U frame, Node node, const RecordedPair& pair, const Model& owned_model) {
    using namespace nx::nvn;
    auto* buffer = get<CommandBuffer>(pair.buffer);
    if (!buffer || skin_lists_on()) return false;
    const auto leaf = peek_list(pair.child);
    if (!leaf || !recorded_leaf(*leaf)) return false;
    Model observed{};
    const auto* bytes = replay::guest_bytes(pair.uniform);
    if (!bytes || !native_capture::read_metadata(observed.data(), reinterpret_cast<U>(bytes), sizeof observed) ||
            observed != owned_model) return false;

    const std::lock_guard lock(buffer->lock);
    if (buffer->visible_bind) return false;
    auto& list = *buffer->recording;
    const RecordedIdentity identity{frame, pair.child, leaf->epoch, leaf_fingerprint(leaf->cmds.front())};
    const Cmd* previous = list.cmds.empty() ? nullptr : &list.cmds.back();
    const bool extend = previous && recorded_marker(*previous) &&
                        can_extend_recorded(recorded_identity(*previous), identity, previous->n, buffer->visible_boundary);
    const bool scanned = list.scanned_size == list.cmds.size();
    append_visible_call(list, pair.child, pair.uniform, extend);
    Cmd& marker = list.cmds.back();
    if (!extend) {
        marker.a[2] = marker_tag;
        marker.a[3] = identity.fingerprint;
        marker.a[4] = identity.epoch;
        marker.a[5] = identity.frame;
    }
    if (scanned) {
        list.calls.push_back(pair.child);
        list.scanned_size = list.cmds.size();
    }
    buffer->visible_boundary = false;
    ++g_calls;
    native_capture::Row row{83, 7, frame, pair.buffer, node.manager, node.address, pair.uniform, pair.child,
                            U(list.cmds.size() - 1)};
    row.words[0] = marker.n;
    native_capture::sink().add(row);
    return true;
}

void native_ao::observe_sealed(const nx::nvn::CmdList& list) {
    const U now = native_capture::frame();
    if (!recording_mode() || !list.compacted_commands || (!source_window(now) && !replay_window(now))) return;
    for (size_t ordinal = 0; ordinal < list.cmds.size(); ++ordinal) {
        const Cmd& command = list.cmds[ordinal];
        if (!recorded_marker(command)) continue;
        native_capture::Row row{83, 8, command.a[5], list.handle, ordinal, command.a[0], command.a[4],
                                command.n, U(list.logical_size())};
        row.words[0] = uint32_t(list.cmds.size());
        native_capture::sink().add(row);
    }
}
