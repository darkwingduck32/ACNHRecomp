#include "kernel_state.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

using namespace std::chrono_literals;

namespace nx {
namespace kstate {
std::recursive_mutex g_k;
std::unordered_map<uint32_t, std::shared_ptr<KObject>> g_handles;
thread_local KThread* t_self = nullptr;
}

std::shared_ptr<KObject> handle_get(uint32_t id) {
    const auto found = kstate::g_handles.find(id);
    return found == kstate::g_handles.end() ? nullptr : found->second;
}
void log(const char*, ...) {}
std::string describe(uint64_t) { return {}; }
void backtrace(CPU&) {}
}

namespace {
void check(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::exit(1);
}

struct ProbeEvent : nx::KEvent {
    mutable std::atomic<int> checks{0};
    bool signaled() const override {
        ++checks;
        return KEvent::signaled();
    }
};

template<class Pred>
void eventually(Pred pred) {
    const auto deadline = std::chrono::steady_clock::now() + 1s;
    while (!pred()) {
        check(std::chrono::steady_clock::now() < deadline, "waiter failed to check its event");
        std::this_thread::yield();
    }
}

auto add_event(uint32_t handle, std::shared_ptr<nx::EventState> state = std::make_shared<nx::EventState>()) {
    auto event = std::make_shared<ProbeEvent>();
    event->state = std::move(state);
    nx::kstate::g_handles.emplace(handle, event);
    return event;
}

auto start(nx::KThread& thread, std::vector<uint32_t> handles, uint32_t result, uint64_t index = 0) {
    return std::thread([&thread, handles = std::move(handles), result, index] {
        nx::kstate::t_self = &thread;
        nx::CPU cpu{};
        check(nx::kstate::wait_synchronization(cpu, reinterpret_cast<uint64_t>(handles.data()),
                                              int32_t(handles.size()), 2'000'000'000) == result,
              "unexpected wait result");
        if (result == 0) check(cpu.x[1] == index, "wrong ready object index");
    });
}
}

int main() {
    auto event = add_event(1);
    auto alias = add_event(2, event->state);
    auto other = add_event(3);
    auto unused = add_event(4);
    auto exit_target = std::make_shared<nx::KThread>();
    nx::kstate::g_handles.emplace(5, exit_target);

    nx::KThread matching, unrelated, exiting;
    auto a = start(matching, {4, 2, 2}, 0, 1);
    auto b = start(unrelated, {3}, 0);
    auto c = start(exiting, {4, 5}, 0, 1);
    eventually([&] { return alias->checks >= 1 && other->checks >= 1 && unused->checks >= 2; });
    nx::signal_event(*event->state);
    a.join();

    // A fallback broadcast must still wake the unrelated wait. An event-specific
    // signal should avoid those extra checks even when another waiter is active.
    const int before = other->checks;
    for (int i = 0; i < 20; ++i) {
        nx::signal_event(*event->state);
        std::this_thread::sleep_for(1ms);
    }
    check(other->checks - before <= 2, "event-specific signal repeatedly woke an unrelated waiter");
    const int before_broadcast = other->checks;
    nx::notify_all();
    eventually([&] { return other->checks > before_broadcast; });

    nx::kstate::signal_thread_exit(*exit_target);
    c.join();
    nx::signal_event(*other->state);
    b.join();

    auto pending = add_event(6);
    nx::KThread canceled, still_waiting;
    auto d = start(canceled, {6}, 0xEC01);
    auto e = start(still_waiting, {6}, 0);
    eventually([&] { return pending->checks >= 2; });
    nx::kstate::cancel_sync_wait(canceled);
    d.join();
    nx::signal_event(*pending->state);
    e.join();

    nx::kstate::t_self = &canceled;
    nx::CPU cpu{};
    const uint32_t id = 2;
    const auto ptr = reinterpret_cast<uint64_t>(&id);
    nx::kstate::cancel_sync_wait(canceled);
    check(nx::kstate::wait_synchronization(cpu, ptr, 1, 0) == 0, "ready event beats pending cancellation");
    event->state->signaled = false;
    check(nx::kstate::wait_synchronization(cpu, ptr, 1, 0) == 0xEA01, "zero timeout beats pending cancellation");
    check(nx::kstate::wait_synchronization(cpu, ptr, 1, -1) == 0xEC01, "pending cancellation remains observable");
    check(nx::kstate::wait_synchronization(cpu, ptr, 1, 1'000'000) == 0xEA01, "finite timeout");
    nx::signal_event(*event->state);
}
