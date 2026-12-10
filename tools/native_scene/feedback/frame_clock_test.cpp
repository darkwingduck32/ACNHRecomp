#include "frame_clock.h"

#include <barrier>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

using namespace native_feedback::frame_clock;

void check(bool value, std::string_view label) {
    if (!value) throw std::runtime_error(std::string(label));
}

constexpr ClockEpoch epoch{ClockSource::runtime_monotonic, 7};
constexpr Owners bindings{{1, 10, 21, 0x1000, 0x1010}, {2, 12, 22, 0x2000, 0x2010}};

TimePoint at(std::uint64_t ns) { return {epoch, ns}; }

FrameKey key(std::uint64_t execution, std::uint64_t session = 1) {
    return {session, {execution - 1, 31 + execution}, {execution, 54 + execution}, {execution + 1, 76 + execution}};
}

StageStamps complete(const FrameKey& frame, const Owners& owners = bindings) {
    StageStamps stamps(frame, owners, epoch);
    check(stamps.stamp(frame, Stage::outer_begin, at(1000)), "outer begin");
    check(stamps.stamp(frame, Stage::scene_begin, at(1020)), "scene begin");
    check(stamps.stamp(frame, Stage::scene_end, at(1500)), "scene end");
    check(stamps.stamp(frame, Stage::outer_end, at(1530)), "outer end");
    return stamps;
}

void rejections() {
    FrameClock clock(1, epoch);
    const auto frame = key(1380);
    auto record = complete(frame);
    auto other = frame;
    ++other.scene.incarnation;
    const TimePoint foreign{{ClockSource::device, epoch.token}, 1600};
    check(!clock.publish(record, {other, at(1500)}, at(1600)), "reject foreign image generation");
    check(!clock.publish(record, {frame, foreign}, at(1600)), "reject foreign ready clock");
    check(!clock.publish(record, {frame, at(1660)}, at(1600)), "reject publication before image ready");
    check(!clock.publish(record, {frame, at(1500)}, at(1520)), "reject publication before outer end");

    StageStamps mixed(frame, bindings, epoch);
    check(mixed.stamp(frame, Stage::outer_begin, at(1000)), "valid first phase before poisoning");
    check(!mixed.stamp(other, Stage::scene_begin, at(1020)), "reject stamp from a different source incarnation");
    check(!mixed.stamp(frame, Stage::scene_begin, at(1020)), "reject a poisoned timeline");
    check(!clock.publish(mixed, {frame, at(1500)}, at(1600)), "reject an incomplete timeline");

    StageStamps reversed(frame, bindings, epoch);
    check(!reversed.stamp(frame, Stage::scene_begin, at(1000)), "reject scene before outer begin");
    StageStamps backward(frame, bindings, epoch);
    check(backward.stamp(frame, Stage::outer_begin, at(1000)), "valid first stamp");
    check(!backward.stamp(frame, Stage::scene_begin, at(999)), "reject reversed timestamp");
    StageStamps duplicate(frame, bindings, epoch);
    check(duplicate.stamp(frame, Stage::outer_begin, at(1000)), "valid first stage");
    check(!duplicate.stamp(frame, Stage::outer_begin, at(1001)), "reject duplicate stage");
    StageStamps alien(frame, bindings, epoch);
    check(!alien.stamp(frame, Stage::outer_begin, foreign), "reject device time as an outer stamp");

    check(clock.publish(record, {frame, at(1500)}, at(1600)), "publish a qualified timeline");
    check(!clock.publish(record, {frame, at(1500)}, at(1600)), "reject a second publication for the same generation");
    auto wrong_owner = bindings;
    ++wrong_owner.scene.incarnation;
    check(!clock.acquire_once(frame, wrong_owner, at(1610)), "reject recycled CounterData allocation");
    check(!clock.acquire_once(frame, bindings, at(1615)), "keep fallback latched after a rejected owner");

    const auto late = key(1381);
    check(!clock.acquire_once(late, bindings, at(1620)), "fall back for an unpublished record");
    check(!clock.publish(complete(late), {late, at(1520)}, at(1630)), "reject a late publication for that reader");

    const auto next = key(1382);
    check(clock.publish(complete(next), {next, at(1510)}, at(1640)), "publish next record");
    auto wrong_reader = next;
    ++wrong_reader.reader.incarnation;
    check(!clock.acquire_once(wrong_reader, bindings, at(1650)), "reject wrong reader generation");
    check(!clock.acquire_once(next, bindings, at(1651)), "keep the whole reader on stock after rejection");

    const auto before_ready = key(1383);
    check(clock.publish(complete(before_ready), {before_ready, at(1700)}, at(1701)), "publish known later availability");
    check(!clock.acquire_once(before_ready, bindings, at(1699)), "reject data unavailable at the reader boundary");
    check(!clock.acquire_once(before_ready, bindings, at(1702)), "late availability never changes the fallback decision");

    auto bad_frame_lag = key(1384);
    --bad_frame_lag.scene.frame;
    StageStamps wrong_lag(bad_frame_lag, bindings, epoch);
    check(!wrong_lag.stamp(bad_frame_lag, Stage::outer_begin, at(1000)), "reject source outside the observed lag");
    auto overlap = bindings;
    overlap.scene.begin_address = bindings.outer.end_address;
    overlap.scene.end_address = overlap.scene.begin_address + 16;
    StageStamps aliased(key(1384), overlap, epoch);
    check(!aliased.stamp(key(1384), Stage::outer_begin, at(1000)), "reject overlapping report records");
}

void lifetime() {
    FrameClock clock(1, epoch);
    const auto first = key(1380);
    const auto wrapped = key(1380 + FrameClock::capacity);
    const auto put = [&](const FrameKey& frame) { return clock.publish(complete(frame), {frame, at(1500)}, at(1600)); };
    check(put(first), "first slot publication");
    check(!put(wrapped), "never replace an unread generation on collision");
    const auto reader = clock.acquire_once(first, bindings, at(1610));
    check(reader.has_value(), "admit exact source and reader generations");
    check(reader->timestamp(0x3b0efcc) == 1000 && reader->timestamp(0x389c700) == 1020 &&
          reader->timestamp(0x389c664) == 1500 && reader->timestamp(0x3b0efe8) == 1530,
          "reader site maps to the matching ordered stage");
    check(!reader->timestamp(0x37b99ac), "never answer an unaudited sibling reader");
    check(put(wrapped), "reuse the slot after the reader made a whole-frame decision");
    check(reader->timestamp(0x3b0efe8) == 1530, "reader copy survives slot reuse");
    check(!clock.acquire_once(first, bindings, at(1620)), "reject an old reader frame");
    check(clock.reset(2, epoch), "invalidate state on a fresh session");
    check(!clock.reset(2, epoch) && !put(wrapped), "reject stale generation after reset");
    auto fresh = key(1380, 2);
    check(put(fresh) && clock.acquire_once(fresh, bindings, at(1610)).has_value(), "fresh session admits frame reuse");
}

void concurrent_reader_gate() {
    FrameClock clock(1, epoch);
    for (std::uint64_t execution = 1380; execution < 1412; ++execution) {
        const auto frame = key(execution);
        const auto stamps = complete(frame);
        std::barrier start(3);
        bool published = false;
        std::optional<ReaderSnapshot> reader;
        std::thread producer([&] {
            start.arrive_and_wait();
            published = clock.publish(stamps, {frame, at(1500)}, at(1600));
        });
        std::thread consumer([&] {
            start.arrive_and_wait();
            reader = clock.acquire_once(frame, bindings, at(1610));
        });
        start.arrive_and_wait();
        producer.join();
        consumer.join();
        check(published == reader.has_value(), "publish and reader gate agree on the winning order");
        check(!clock.acquire_once(frame, bindings, at(1620)), "the simultaneous attempt made one reader decision");
        check(!clock.publish(stamps, {frame, at(1500)}, at(1630)), "reject repeat or late publication after the gate");
    }
}

void fixture(const char* path) {
    std::ifstream input(path);
    check(bool(input), "open capture fixture");
    FrameClock clock(1, epoch);
    std::uint64_t session = 1;
    unsigned frames = 0;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        std::uint64_t run, scene, execution, reader, outer, timer, outer_pool, timer_pool;
        std::uint64_t first, second, third, fourth, published, read;
        check(bool(fields >> run >> scene >> execution >> reader >> outer >> timer >> outer_pool >> timer_pool
                          >> first >> second >> third >> fourth >> published >> read), "complete fixture row");
        check((fields >> std::ws).eof(), "unexpected trailing fixture data");
        if (run != session) {
            check(clock.reset(run, epoch), "new capture session");
            session = run;
        }
        const auto frame = key(execution, session);
        check(frame.scene.frame == scene && frame.reader.frame == reader, "fixture preserves observed frame lags");
        const Owners owners{{outer, outer_pool, session, outer, outer + 16},
                            {timer, timer_pool, session, timer, timer + 16}};
        StageStamps stamps(frame, owners, epoch);
        check(stamps.stamp(frame, Stage::outer_begin, at(first)) && stamps.stamp(frame, Stage::scene_begin, at(second)) &&
              stamps.stamp(frame, Stage::scene_end, at(third)) && stamps.stamp(frame, Stage::outer_end, at(fourth)),
              "accept stock execution order from capture");
        check(clock.publish(stamps, {frame, at(published)}, at(published)), "publish observed complete capture");
        const auto snapshot = clock.acquire_once(frame, owners, at(read));
        check(snapshot && snapshot->timestamp(0x3b0efcc) == first && snapshot->timestamp(0x389c700) == second &&
              snapshot->timestamp(0x389c664) == third && snapshot->timestamp(0x3b0efe8) == fourth,
              "reader preserves exact captured timestamp bytes");
        ++frames;
    }
    check(input.eof() && frames >= 1, "capture fixture includes complete records");
    std::cout << "Replayed " << frames << " clock records and " << frames * 4 << " observed timestamps\n";
}

}  // namespace

int main(int argc, char** argv) {
    try {
        rejections();
        lifetime();
        concurrent_reader_gate();
        check(convert_to_tick(1) == 1 && convert_to_tick(625) == 12 && convert_to_tick(626) == 13 &&
              convert_to_tick(1'000'000'000) == 19'200'000, "exact 19.2 MHz ceiling conversion");
        if (argc == 2) fixture(argv[1]);
        std::cout << "Frame-clock tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
