# Reducing sustained CPU cost in Project Dodo

**Goal.** Investigate and improve runtime performance until low-powered hardware can sustain 30 real game frames per second. Address underlying causes in CPU work, renderer behavior and asset processing while preserving gameplay and visual fidelity. Use Sol subagents for the bulk of the work to minimize token use, with concise handoffs and shared benchmark results. The development PC is high-powered. The user has authorized full access for this investigation.

The proposed first target is a low-power device sustaining 30 real game frames per second with the same island, simulation, sound and image quality. Use the documented Snapdragon 865 daylight scene as the reference if that device is available. Use the local Windows dense-island fixture as a repeatable development control. Record the exact device used. Desktop results alone cannot establish mobile savings.

## 1. Establish where the CPU time goes

- [ ] Use a release build, a copied save, fixed in-game time, graphics settings, audio effects enabled and frame generation off. Capture a stationary daylight island, the same scripted walk, and a quiet menu. Measure one cold launch and first scene entry separately from warmed gameplay. Reuse the route in `tools/play/bench_walk.sh` or the Windows fixture under `private/perf-save`. Verify scene and route endpoints.
- [ ] Run the warmed route three times from comparable device temperatures. Include a ten-minute sustained run. Record build, device, clocks or thermal throttling where available, and cache state. Report total process CPU milliseconds divided by real game frames, CPU milliseconds per second, per-thread CPU time, median and p95/p99 frame interval, and missed 33.3 ms deadlines. CPU time sums across cores and can exceed the elapsed frame interval.
- [ ] In a separate diagnostic run collect whole-process on-CPU samples and scheduler wakeups using the target OS profiler. Attribute time to game simulation, recompiled SDK/audio, command recording and replay, driver, background services and remaining threads. Distinguish runnable, running and blocked time. Correlate with GPU timestamps. The runtime sampler in `runtime/src/cpu_profile.cpp` covers registered threads only. Use unprofiled runs for the acceptance comparison.

## 2. Test competing explanations

| Investigation order before the baseline | Evidence and first experiment | Candidate structural change if confirmed |
|---|---|---|
| NVN command replay and resource traffic | Historical S20 FE daylight capture measured 31–34 ms CPU replay at roughly 4,900 draws. Count descriptor resolutions, repeated copies of identical ranges, bytes uploaded and invalidations per pass on the current build. Compare with the existing zero-copy path in `runtime/src/nvn/nvn_zero_copy.cpp`. | Reuse stable resource bindings or GPU-visible data over their proven lifetime. Invalidate when guest writes or pool reuse change the resource. Test updates, aliasing and readback. |
| Audio DSP and recompiled game code | An earlier 3D profile attributed about 20% of CPU samples to I3DL2 reverb. Register caching subsequently reduced its microbenchmark from 9.7 to 4.1–4.7 microseconds per call. Measure current mixer CPU per second, calls per audio block and the hottest guest stacks with effects enabled. | If the cost is shared across hot guest functions, fix the emitted instruction or register traffic in the recompiler. If concentrated in one DSP kernel, optimize that kernel and compare its output and state across consecutive blocks with the reference. Check audio deadlines. |
| Guest waits and background services | `runtime/src/kernel.cpp` records yield and tick loops. Profile wakeups and on-CPU stacks in both the quiet menu and on the island. Identify the guest caller and the event it awaits. | Where the event is known, signal the waiter on the actual state change. Verify timeout, wake ordering, input responsiveness and thread shutdown. Promote this to first place if it burns a core across scenes. |
| First-use stalls | A November Windows capture recorded a 194.7 ms present interval with 55 pipelines built, 65 shader modules created and 186 textures uploaded. Replay and submit occupied 111.4 ms of that interval. | Reproduce cold and warm entry. Identify repeated creation, decoding or upload, then correct the responsible cache identity or resource lifetime if confirmed. Verify the first rendered frame and account for any work moved into startup. |

## 3. Choose and verify the first change

- [ ] Rank candidates by recoverable whole-process CPU ms/frame on the target device, frequency in play, confidence and implementation risk. Estimate the recoverable portion from a counter, trace or isolated experiment. Track one-off stalls separately in milliseconds per occurrence. Add any larger subsystem revealed by the profile.
- [ ] Implement one change with a test for the relevant behavior. Alternate baseline and candidate builds on the same route. Require a repeatable reduction larger than baseline run-to-run variation, stable game speed, equivalent output, and no material regression in p99 pacing or sustained thermal behavior. Record CPU time as well as elapsed time for parallel work.
- [ ] Repeat the whole-process profile after each accepted change and rank again. Keep the measurements and route with the change so a later regression can be reproduced.

Evidence in this checkout includes `docs/PARALLEL_REPLAY.md`, `docs/ANDROID.md`, `docs/STATUS.md`, `private/perf-save/findings.json` and `private/performance-captures/20261119-230800-ud7ul793/runtime.log`. These measurements predate this review. The investigation order is provisional until the current-build baseline exists.

## Results from the Windows investigation

The current-build comparison uses ACNH 3.0.3, an isolated dense-island save, four physical Ryzen 9 5950X cores, an RTX 4090, a 1600×900 window, native 30 fps, full reverb and frame generation off. The clock is held at 10 a.m. Six alternating runs use the same save and input. At replay present boundaries a measurement build records monotonic time, with whole-process CPU counters every 60 presents. The scored stationary and walking windows each start after the preceding screenshot capture. These are replay-present intervals; they do not measure input latency, panel scanout or mobile thermal behavior.

| Finding | Measurement and scope |
|---|---|
| Upload reuse | The moving scene issued 261,570 reads and 1,104 writes in eight frames. Replaying that access pattern reduced CPU time spent in upload reuse from 0.693 to 0.420 ms per frame. Upload byte counts and checksums matched. Long-range overlap tests also reproduced and fixed stale uploads beyond the previous 64 MiB scan bound. |
| Kernel wakes | Audio and display signals previously woke unrelated guest object waiters. The change preserves event aliases, wait ordering, cancellation and timeouts. A recorded ROG Ally window had three matching wake requests out of 1,823 potential broadcast requests. The new focused test exercises these semantics and detects the old broadcast behavior. |
| Packed assets | Building the index of 103,400 real files took 78.02 ms before and 59.53 ms after in interleaved warm-index trials. File ranges and directory listings matched. This saves time on the first packed filesystem access. The Windows walking fixture uses loose assets. |
| Replacement models | Across 138 archived replacement models, index counts rose 12.1% while material and shape counts held constant. The increase was concentrated in 21 archives. These optional assets were absent from the measured stock route. A catalog count alone cannot establish how many triangles a frame renders. |

The captured upload workload and comparison are under `private/renderer-perf/`. The reproducible Windows player builds, copied fixtures, screenshots, exact settings, raw timing records and paired summaries are under `private/perf-dec10/`. Game data stays local.

### Whole-game CPU comparison

These runs include the kernel wake and upload-cache changes. Each comparison uses 600 stationary intervals and 720 walking intervals with a copied, older driver-cache seed. The seed's driver UUID was later found to differ from the installed driver.

| Pair | Stationary CPU ms/frame, before → after | Walking CPU ms/frame, before → after | Screenshot verification |
|---|---:|---:|---|
| 1 | 36.98 → 36.54 | 37.67 → 37.24 | Both outdoors at the same house and both completed the route. |
| 2 | 40.83 → 39.87 | 38.78 → 37.67 | Same route and endpoints. Nearby villagers differed. |
| 3 | Excluded | Excluded | The original player remained in a conversation with Daisy Mae. The candidate walked the route. |

The closest scene match saved 1.2% of process CPU while walking. The second valid route also used less CPU, with a scene difference large enough to limit attribution. Walking p99 moved in opposite directions in the two pairs. Marker positions, screenshots and raw traces are in `private/perf-dec10/runs/paired-island/`.

Across the second pair, the guest thread observed updating the audio renderer used about 1.02 ms of CPU per present before and 0.20–0.21 ms after. Both changes were active during that comparison. An independent trial shortening Windows' final timer spin from 500 to 250 microseconds worsened 60 Hz p99 interval error from 118 to 268 microseconds, so the existing timer behavior is retained.

### Vulkan cache and sustained pacing

The old driver cache occupied 93,406,835 bytes. Its header matched the GPU vendor and device but identified a different driver pipeline cache UUID. The runtime previously used the file length as its threshold for saving the next cache. It could repeatedly discard all the new driver's work at exit. The repair checks the header and uses the size the driver actually retained. The fixed player replaced the stale file with 43,387,087 bytes. The next launch supplied and retained those bytes.

The warm diagnostic player completed 18,000 walking presents in 600.24 seconds on the four-core desktop test. Median interval was 33.35 ms, p95 was 37.89 ms and p99 was 41.17 ms. Four intervals reached 50 ms or more, including 176 ms and 163 ms intervals at first use of compute pipelines. The two expensive compute pipelines took approximately 140 ms and 129 ms to create even with a compatible cache. Driver feedback reported misses. Six focused tests passed in the uninstrumented Release build, covering kernel waits, upload reuse and four driver-cache cases.

This run establishes sustained average cadence of 29.99 replay presents per second on the desktop proxy. The slow frames remain visible, and measurements on representative low-power hardware are still outstanding.

Two private shader copies were tested to check whether unnecessarily large prepared assets drove the first-use stalls. A standard SPIR-V local-variable promotion pass reduced instruction counts from 12,899 to 9,680 and from 6,707 to 5,444. Reflection, descriptor layouts and validation matched before and after runtime patching. Across four alternating fresh-process driver trials, median compilation times fell from 147.4 to 137.1 ms and from 127.5 to 124.1 ms respectively. This left most of each hitch in place. The production asset pipeline and original game files are untouched.

### Preparing compute pipelines ahead of first use

Set `NX_COMPUTE_PREWARM=1` when launching the player to try learned compute pipeline preparation. The first session records shader keys for successful compute dispatches. Later sessions can use the regular pipeline warmup and worker pool to prepare matching pipelines once their shaders are available. Dispatch always waits for a usable pipeline. Previously unseen pipelines retain synchronous first-use behavior. This experiment is opt-in.

With identical learned keys, cache seed, player executable and input, both players first dispatched the same shader at present 4091. Synchronous creation took 149.9 ms and the present interval reached 187.8 ms. With prewarming, the worker finished that pipeline by present 278 and the first-use interval was 31.7 ms. Three learned driver calls occupied 531.9 ms on the replay thread in the control and 537.2 ms on workers with prewarming. Time from launch through the first 60 presents measured 8.65 and 8.85 seconds respectively. An unseen shader still caused a hitch. Both runs passed the visual checks. The final uninstrumented Release build passed seven focused tests covering waits, upload reuse, cache recovery and compute key persistence.

Absolute process CPU cost changed between benchmark series. The ordinary candidate executable later used 101.2 ms per held present with compute profiling off. Two persistent NVIDIA threads accounted for 33.7 ms of that, compared with essentially zero in an earlier comparison. The difference also included unattributed CPU time and short-lived driver threads. The cause of the host or driver behavior is unresolved. Comparisons above use matched runs within a series.

The final prewarm-enabled walk completed 18,000 presents in 599.999 seconds on the same four physical cores. Its 95th and 99th percentile intervals were 38.06 and 40.57 ms. One interval reached 52.38 ms, with no pipeline creation or texture upload recorded at that point. Seven of 300 two-second windows fell below 29.9 fps. The learned first-movement interval measured 37.36 ms. Four learned pipelines were prepared in advance, taking a summed 689 ms of worker time; the route used three. All screenshot checks passed. The two long walks encountered different effects. The strongest direct evidence for removing the compilation hitch is the matched first dispatch at present 4091 in the shorter on/off comparison.

The broader Windows test run recorded six failures in unchanged launcher, importer, driver-file and recompiler tests plus two dependent tests that did not run. These are separate from the seven passing performance regression tests. The retained results establish desktop component and gameplay behavior. They do not establish sustained pacing or power consumption on a low-power machine.

### Replay CPU attribution on Windows

Earlier Windows logs always printed 0.00 ms for replay CPU because the timer had no Windows implementation. The replay diagnostic now measures kernel and user CPU time on the calling thread with `GetThreadTimes`. A failed measurement is reported as unavailable. The diagnostic is separate from the clock used by the thermal governor. On this host the counter is quantized, so interpret the existing 60-present averages and avoid using it to attribute an individual hitch.

A short copied-save run with verified island and walking screenshots measured 13.28–14.06 ms of replay-thread CPU per held frame over three consecutive windows. The corresponding elapsed replay values were 15.45–16.01 ms. Walking windows measured 11.98–16.67 ms of replay CPU, with about 0.01 ms of fence waiting per frame. Thread CPU includes work on split submissions; the elapsed replay metric excludes some submission work. These readings establish replay as a material CPU cost on this Windows host. Desktop traces can rank further implementation work. Validation of the low-power frame-rate target requires a representative device.

### Ranking work with desktop traces

The recorded workloads can test algorithmic costs even at the frame cap. Command-list IDs increase by one, but the lookup table discarded the low four bits before hashing. Across 188,430 real island lookups, hashing the full ID reduced average probes from 2.47 to 1.01 (p99 from eight to two). The isolated lookup workload fell from 0.0955 to 0.0738 ms per submit with matching results. The changed runtime completed the island route and all four visual checks.

Counting scheduling calls also bounded their importance. On the island the game read the clock about 985–1,042 times and yielded 89–106 times per present. Removing unused diagnostic bookkeeping and redundant timestamp reads is projected to save 0.008–0.009 ms per gameplay present. The estimate uses measured call counts and microbenchmarks. The final sampled replay-thread window ranked temporal motion processing higher: `temporal_motion_draw` was the leaf in 7.1% of 4,221 wall samples. This measurement includes sleeping samples and is specific to the tested temporal rendering mode.

Twelve captured Windows DLAA frames contained 860,636 uniform-block address visits. A 64-entry per-thread hint now reuses the current block's counter and its eligibility for object matching. Every lookup still checks the complete address, and hints are cleared before the maps rotate. Across alternating component trials using the production implementation, median time fell from 0.892 to 0.417 ms per captured frame. Outcomes matched the reference lookup on every visit. The updated Release build passed eight targeted tests, and a copied-save gameplay run passed all four visual checks. This work applies to Windows temporal rendering; Android's spatial FSR path does not execute it. A separate AddressSanitizer check also verified the fix for reading an index-range entry after its cache was cleared at the capacity boundary.
