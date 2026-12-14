# Native frame-clock compatibility for ACNH 3.0.3

This plan covers main build `FF1D1C05670DB6021C85B624A710B963` and the regular outdoor frame path. It uses the 12-frame `walking-counter-origins` capture and the stock, repeated stock and color-cut runs under `trim-composition/sync-walking-*`. The four traces gave 116 exact address-and-timestamp reader joins. All four readers at the first captured frame in each run used timestamps written before the window. `counter-clock-audit.json` records the joins, pool generations and ordering against the existing guest-present records.

## Guest timing contracts

| Producer return site | Reader return site | Meaning and consumer |
| --- | --- | --- |
| `main+0x37b8e3c`, report type 16 | `main+0x3b0efcc` | Outer frame begin. Framework buffer base `[this+0x198]`. The reader passes the timestamp through `nn::os::ConvertToTick(TimeSpan)`. The next timestamp call overwrites that result without a use. Preserve this marker for the initial compatibility test and account for the two sibling readers at `0x37b99ac/0x37b99c8` before removing it globally. |
| `main+0x3a03ecc`, type 0, phase 0 | `main+0x389c700` | Scene render begin. Phase 0 loads the counter destination from the current timer record `+0x28` and sets report bit 1. The separate phase-0 type-16 report at `0x3a03e74` uses record `+0x10`. None of the four measured readers consumes that separate report. |
| `main+0x3a03ecc`, type 0, phase 1 | `main+0x389c664` | Scene render end. Phase 1 loads record `+0x40` and sets report bit 2. `0x389c5dc` requires both bits. `0x389c734` subtracts begin from end as an unsigned duration. It records microseconds and a percentage of `16,666.666` microseconds in the timer/history updated by `0x389c57c`. The adaptive render controller at `0x38cd8e4/0x38cd930` reads the current or historical budget percentage and compares it to its configured target at `0x38cd93c`. |
| `main+0x37b8f64`, type 0 | `main+0x3b0efe8` | Outer frame end. Destination is the framework buffer base plus `0x10`. `0x3b0efec..0x3b0f000` computes `max(this->cpu_elapsed_ticks, ConvertToTick(end_ns) - this->frame_anchor_ticks)` and writes framework `+0x130` if the second term is larger. `0x37b8cc4` supplies the CPU elapsed value from `GetSystemTick` minus framework `+0xf8`. `0x37b8b5c` and `0x37b8d10` author that anchor. This is frame-budget telemetry with pacing implications. The current fixed-30 capture does not demonstrate a direct interval decision from `+0x130`. |

All four HLE readers use the second word of the 16-byte report record at `CounterData+8`. The first word is a synthetic monotonically increasing report ordinal in the current replay, including for type 16. No measured call consumes the first word. Direct arbitrary guest loads lie outside this observer. Scope any replacement by the exact reader site and destination owner so it cannot change unknown counter or synchronization behavior.

The scene producer explicitly registers a callback named `Perf` at `0x3a02be8..0x3a02c24`, with callback function `0x3a03d80`. `0x3a02c50` and `0x3a02c6c` install that callback in scene render object fields `+0xbf8` and `+0xc00`. The ordinary scene path calls the former with phase 0 at `0x386dd68`, before scene work starting at `0x386dd90/0x386ddbc`. It calls the latter with phase 1 at `0x386e1d8`, after the measured render phases and before further scene-object work. A second path uses the same phase contract at `0x386ec2c` and `0x386edb4`. These are concrete scope anchors for the native observer. The draw entry in the terrain overlay is later inside the scene, so it measures a narrower stage.

`main+0x3f030c0` resolves to `nn::os::GetSystemTick`. Its runtime override gets 19.2 MHz ticks from `nx::plat::monotonic_ns()`. `main+0x3f05790` resolves to the imported `nn::os::ConvertToTick(TimeSpan)`, whose pinned SDK implementation at `sdk+0x142250` is pure integer conversion. The implementation rounds positive nanoseconds up to 19.2 MHz ticks. Use the same absolute `nx::plat::monotonic_ns()` epoch as the current replay and tick implementation. A raw Vulkan device clock, relative GPU duration, steady clock epoch from a different runtime, or zero timestamp would give the framework a different absolute-time relation. The scene pair also requires a nonnegative same-generation duration.

## Exact observed ordering

In every complete write frame `F`, the runtime writes these timestamps in order.

1. Outer begin at the opening of the framework GPU scope, after the initial acquire and sync waits.
2. Scene begin immediately before the measured scene draw scope.
3. Scene end immediately after the measured scene draw scope.
4. Outer end after the remaining framework render work and before the guest's frame fence at `0x37b9260` and `QueuePresentTexture` entry.

The outer reports were encoded in guest frame `F`. The scene reports were encoded in `F-1`, and their two phase commands appeared in reverse order at encode time. The replay lists made their timestamps correctly ordered. All four reports were read in frame `F+1`. The framework pair was read early after acquire and sync waits, before the next framework report requests. The scene end and scene begin were read later in the same consumer frame, in that order. Neither request order nor reader order can substitute for measured execution stage order. Preserve separate source, replay/present and reader epochs.

The ordinary walking run's median outer and scene spans were 12.825 ms and 12.740 ms. The median outer-begin to scene-begin lead was 29.4 µs and scene-end to outer-end lag was 52.7 µs. Outer end preceded guest present entry by 0.101–0.196 ms in that run and by 2.754–21.542 ms across the synchronous captures. The replay implementation samples host monotonic time when it processes each report. This can include intermediate split-submit work, but is not the outer fence, swapchain submit, panel present or display acknowledgement. Equating outer end to present moves the guest budget measurement.

## Native stage correspondence

Use a four-stamp record owned by the execution coordinator for one native frame. Key it by frame execution ID and record the typed source ID separately. With the existing early native handoff a scene sealed at guest frame `F-1` is the one displayed through the execution/present path of `F`. A worker can prepare it earlier than the corresponding framework scope, so neither producer sealing nor background preparation start by itself is a valid outer or scene stamp.

| Native coordinator stage | Legacy marker to compare |
| --- | --- |
| Begin the accepted frame's render envelope after logical acquire and synchronization gates | `0x37b8e3c` |
| Begin native scene work for the exact accepted source generation inside the envelope | `0x3a03ecc` phase 0 |
| Finish consuming the native scene workload, including all passes inside the scope, before outer completion | `0x3a03ecc` phase 1 |
| Finish outer render/composition work before fence and present requests | `0x37b8f64` |

Measure the native render timing at these host stages. Use actual native fence/image readiness as an independent availability gate. Moving a stage stamp to the fence signal changes its timing meaning, and using a background worker's start with the coordinator's end can include queue delays that the original scene measurement excludes. Decide where native deferral falls relative to the four stages in the first read-only comparison. The current terrain replacement only covers part of the measured scene scope. Keep the stock timestamps in this mixed path until the shadow trace shows a complete native frame envelope.

A bounded per-frame clock can publish a complete immutable record after all four stamps exist and the source generation is accepted. Fence/image lifetime and guest pacing remain separate. Publish before the earliest read next frame, with release/acquire ownership across CPU threads and no slot reuse while either consumer retains its generation. Rebase neither the framework tick anchor nor the guest present scheduler. Refuse incomplete, reversed, stale, mixed-clock or mismatched owner data. Require a complete handoff at launch, loss or restore and handle the two different source lags explicitly. The capture's warm-up proves why missing pre-window samples cannot be represented as zero.

## Host compatibility component

`frame_clock.h` gives the accepted execution coordinator a four-stage `StageStamps` builder. Each event must match the exact session, typed scene generation, execution generation and reserved reader generation. A generation contains both its frame sequence and an incarnation token. `TimePoint` identifies the runtime's absolute monotonic clock and its epoch. A wrong generation, reordered or duplicate phase, reversed time, or mixed clock invalidates the builder. The guarded outdoor path uses scene `F−1`, execution `F` and reader `F+1`. The outer stages belong to execution `F` while the inner stages time rendering the accepted scene `F−1`.

The publication store holds four records and uses a mutex at the publication and reader boundaries. It admits a complete record only with an independently supplied availability event for the same generation. Its publication time must follow both readiness and outer completion. The reader makes one decision at its synchronization gate, using the verified owners, allocation incarnation and both report addresses for each pair. Missing, late, stale, mixed-clock and owner-mismatched records select legacy timing for the whole reader frame. A successful reader gets an immutable copy of both pairs, so reuse of the store cannot change an in-progress read. Device loss or reinitialization clears pending records with a new session token. The coordinator still needs to drain any already admitted reader before retiring its original objects.

The component recognizes only the four audited caller offsets and includes the exact positive nanosecond-to-tick integer conversion. The CPU capture replay exercises it, while the existing guest getters continue serving live reads. The standalone viewer's Vulkan queries have a different clock domain, and the existing terrain and preparation timers cover narrower work than the full scene and outer scopes. Before connecting live readers, the coordinator needs scope anchors for all four stages and an authoritative reader gate that knows both owners before either pair is consumed.

The CPU capture replay validates all 116 exact timestamps across the 29 complete recorded frames. It retains the original execution and reader times, using the last observed stock write as the fixture's availability bound. The trace carries a pool GPU base and the observed CPU address for each report. The fixture uses case-local object and incarnation tokens for them. Live code must provide the actual object and allocation incarnation and a real native-image readiness event. Missing pre-window generations remain fallback.

The guest still owns acquire and sync waits, the queue/fence and frame presentation order, scene report flags, the frame-anchor tick calculation, and the budget consumers. Album/copy transfers, other counter read sites, and direct guest loads keep their current synchronization. The host store supplies timestamps at an already-qualified reader gate, with those operations providing the original ordering.

```powershell
$root = 'private/native-render-feedback'
$python = 'private/venv/Scripts/python.exe'
& $python -m tools.native_scene.feedback.clock_fixture "$root/frame-clock.fixture" "$root/walking-counter-origins" "$root/trim-composition/sync-walking-stock" "$root/trim-composition/sync-walking-stock-repeat" "$root/trim-composition/sync-walking-cut"
# From a Visual Studio developer prompt.
$build = "$root/frame-clock-build"
New-Item -ItemType Directory -Path $build -Force | Out-Null
clang-cl /std:c++20 /EHsc /W4 /WX "/Fe:$build/test.exe" "/Fo$build/test.obj" tools/native_scene/feedback/frame_clock_test.cpp
& "$build/test.exe" "$root/frame-clock.fixture"
```

## Read-only next proof

Pin a short shadow observer to the exact main build, callbacks, and active-module instruction words. Record at most one tuple per stage and reader per frame and retain the existing timestamps and frame interval. Derive phase 0/1 from `[x1]` at callback entry (`w8` after `0x3a03d98`) and the timer destination before `0x3a03ec8`. Both phase reports share the same LR. Record the absolute phase stamp, typed source and execution IDs and ready signal separately. Use before or after stage hooks that already execute in the native code even with command list production disabled. They can run in shadow alongside the unmodified stock path first.

At `0x37b8cc4`, `0x3b0efec` and `0x3b0f004`, record the framework owner, anchor, initial CPU duration, converted end, chosen duration and whether the renderer term won. At `0x389c734/0x389c768` and `0x38cd8e4/0x38cd930`, record the two operands, flags, written budget result and whether the adaptive controller read the current or historical value. Check requested versus effective Window present interval and fixed-30 simulation/present cadence as separate events. Capture cold handoff, held and walking frames, and inspect any observed sibling readers before using a replacement in gameplay. A future compatibility test can substitute only the matched timestamp reads, with whole-pair fallback in mixed mode. The four legacy getter paths continue to supply unchanged timing until that test.

## Reproduce the local audit

```powershell
$root = 'private/native-render-feedback'
& private/venv/Scripts/python.exe -m tools.native_scene.feedback.clock_report "$root/counter-clock-audit.json" "$root/walking-counter-origins" "$root/trim-composition/sync-walking-stock" "$root/trim-composition/sync-walking-stock-repeat" "$root/trim-composition/sync-walking-cut"
```
