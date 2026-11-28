// Object wait registration and notifications. Mutex, address and condition-variable
// arbitration use their own waiter queues in kernel.cpp.
#include "kernel_state.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <set>

namespace nx {

using namespace kstate;

namespace {
struct SyncWaiter;
std::vector<SyncWaiter*> g_sync_waiters;

struct SyncWaiter {
    KThread* thread;
    const std::vector<std::shared_ptr<KObject>>& objects;

    SyncWaiter(KThread* thread, const std::vector<std::shared_ptr<KObject>>& objects)
        : thread(thread), objects(objects) {
        g_sync_waiters.push_back(this);
    }
    SyncWaiter(const SyncWaiter&) = delete;
    SyncWaiter& operator=(const SyncWaiter&) = delete;
    ~SyncWaiter() { std::erase(g_sync_waiters, this); }
};

// The caller holds g_k, so registration and the object state change cannot cross.
void notify_sync_object(const void* identity) {
    for (const SyncWaiter* waiter : g_sync_waiters) {
        const auto& objects = waiter->objects;
        if (std::any_of(objects.begin(), objects.end(), [identity](const auto& object) {
                return object->wait_identity() == identity;
            }))
            waiter->thread->cv.notify_one();
    }
}

}  // namespace

void kstate::cancel_sync_wait(KThread& thread) {
    std::lock_guard lk(g_k);
    thread.cancel = true;
    for (const SyncWaiter* waiter : g_sync_waiters) {
        if (waiter->thread != &thread) continue;
        thread.cv.notify_one();
        break;
    }
}

void kstate::signal_thread_exit(KThread& thread) {
    std::lock_guard lk(g_k);
    thread.exited = true;
    notify_sync_object(thread.wait_identity());
}

// Some service producers report a state change without identifying the waitable object.
void notify_all() {
    std::lock_guard lk(g_k);
    for (const SyncWaiter* waiter : g_sync_waiters) waiter->thread->cv.notify_one();
}

void signal_event(EventState& event) {
    std::lock_guard lk(g_k);
    event.signaled = true;
    notify_sync_object(&event);
}

uint32_t kstate::wait_synchronization(CPU& c, uint64_t handles, int32_t count, int64_t timeout) {
    std::unique_lock lk(g_k);
    std::vector<std::shared_ptr<KObject>> objs;
    for (int i = 0; i < count; i++) {
        auto o = handle_get(ld<uint32_t>(handles + 4 * i));
        if (!o) {  // invalid handle: usually an event a stubbed service command never handed out
            static std::set<uint32_t> seen;
            if (seen.insert(ld<uint32_t>(handles + 4 * i)).second)
            {
                log("svcWaitSynchronization: invalid handle %x (lr %s)", ld<uint32_t>(handles + 4 * i),
                    describe(c.x[30]).c_str());
                backtrace(c);
            }
            return 0xE401;
        }
        objs.push_back(o);
    }
    auto ready = [&]() -> int {
        for (int i = 0; i < count; i++)
            if (objs[i]->signaled()) return i;
        return -1;
    };
    auto until = std::chrono::steady_clock::now() + std::chrono::nanoseconds(timeout < 0 ? 0 : timeout);
    // A CancelSynchronization that came before this wait is kept until a wait consumes it, in KSynchronizationObject::
    // Wait's order: a signaled object first, then a zero timeout, then the pending cancel. nn::os::MultiWait (WaitAny
    // over os::Events) is woken this way when an event is signaled; clearing the flag on entry lost the wakeups that
    // raced the wait, and the waiter slept with its event set (ACNH's movie player stalled at a random frame).
    KThread* self = t_self;
    std::optional<SyncWaiter> waiter;
    for (;;) {
        int i = ready();
        if (i >= 0) {
            c.x[1] = uint32_t(i);
            objs[i]->consume();
            return 0;
        }
        if (timeout == 0) return 0xEA01;
        if (self->cancel) {
            self->cancel = false;
            return 0xEC01;
        }
        if (!waiter) waiter.emplace(self, objs);
        if (timeout < 0)
            self->cv.wait(lk);
        else if (self->cv.wait_until(lk, until) == std::cv_status::timeout && ready() < 0)
            return 0xEA01;
    }
}

}  // namespace nx
