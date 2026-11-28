namespace {
bool visible_bytes(uint64_t base) {
#include "visible_guard.inc"
}

const char* visible_mode() {
    static const char* mode = std::getenv("NX_VISIBLE_GROUP");
    return mode;
}

}

VisibleGuestEmitter::VisibleGuestEmitter(uint64_t main_base) : base(main_base) {
    const char* mode = visible_mode();
    if (!mode || std::strcmp(mode, "1") != 0) return;
    static const bool valid = visible_bytes(main_base);
    static const bool debug = std::getenv("NX_TRACE_RECORD") || std::getenv("NX_GPU_PROFILE") ||
                              std::getenv("NX_TRACE_SKINLISTS") || std::getenv("NX_SAMPLE") ||
                              std::getenv("NX_TRACE_TIMELINE") || std::getenv("NX_TRACE_SUBMITS");
    enabled = valid && !debug && acnh_amd_phoenix() && call_table_on() &&
              !skin_lists_on() && !parallel_plan_on() && !parallel_replay_on() && !g_trace;
}

bool VisibleGuestEmitter::bind(CPU& c, uint64_t target) {
    if (!enabled || target != base + 0x380e16c || c.x[2] != 0 || c.x[3] != 1 || c.x[5] != 192)
        return false;
    static const uint64_t bind_thunk = hle_address("nvnCommandBufferBindUniformBuffer");
    static const uint64_t call_thunk = hle_address("nvnCommandBufferCallCommands");
    const uint64_t slot = ld<uint64_t>(base + 0x4acf2e8);
    if (slot != base + 0x4b62890 || ld<uint64_t>(slot) != bind_thunk) return false;
    expected_call = call_thunk;
    auto* cb = get<CommandBuffer>(c.x[1]);
    if (!cb) return false;
    {
        std::lock_guard lock(cb->lock);
        flush_pending_visible(*cb);
        cb->pending_visible_address = c.x[4];
        cb->pending_visible = true;
    }
    // The original main+0x380e16c is a pure tail adaptor to the verified HLE.
    c.x[0] = c.x[1];
    c.x[1] = uint32_t(c.x[2]);
    c.x[2] = uint32_t(c.x[3]);
    c.x[3] = c.x[4];
    c.x[4] = c.x[5];
    c.x[6] = bind_thunk;
    c.x[8] = slot;
    return true;
}

bool VisibleGuestEmitter::call(CPU& c, uint64_t target) {
    if (!enabled || !expected_call || target != expected_call || c.x[1] != 1 || !c.x[2])
        return false;
    auto* cb = get<CommandBuffer>(c.x[0]);
    if (!cb) return false;
    std::lock_guard lock(cb->lock);
    if (!cb->pending_visible) return false;
    const uint64_t handle = ld<uint64_t>(c.x[2]);
    append_visible_group(cb->recording, handle, cb->pending_visible_address);
    cb->pending_visible = false;
    ++g_calls;
    return true;
}
