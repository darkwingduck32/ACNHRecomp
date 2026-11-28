# ACNH simulation and rendering on the ROG Ally

**The full-range 30 fps goal is open.** On the Z1 Extreme, the ordered-replay baseline reached the 30 fps threshold in 74 of 86 measured gameplay windows (86.0%). The target is at least 78 of these 86 windows, with comparable gameplay coverage, the full 360° camera and the full 3× zoom range. These routes sample gameplay on one island. A different save, game event, heading or host can change the workload.

## Start on another host

A Windows experiment now carries visible instance groups directly from ACNH 3.0.3's model traversal to ordered replay. In two 2× on-panel comparisons it saved 1.01 ms of game-thread CPU per frame, with little change in mean frame period. The separate player can be built from the regular local Release build. [Visible-group implementation, timings and launch instructions](../tools/experiments/acnh_visible_groups/README.md)

`perf/rog-ally-x` now caps outdoor zoom-out at 2× as a frame-drop workaround. Full rotation and the 0.25× close limit are retained. The 74/86 result below describes the earlier 3× build. The engine investigation branch starts from that baseline and retains 3× for comparison. The capped Release reached 29/32 by day and 49/54 by evening, or **78/86 (90.7%)** on the same two scripted routes. Both runs used the installed executable and all window endpoints were present. Peak observed zoom was 2× on both routes. All four pitched daytime windows passed. The five evening windows with simultaneous orbit and movement measured 23.94–27.66 fps. Daytime headings differed by up to 25° from the 3× run, so these scores describe each configuration as played. [2× window durations](benchmarks/ally/zoom-cap-2x.csv)

The playable baseline is on `perf/rog-ally-x`. Continue the investigation on `investigation/acnh-simulation-render-rate`. Build ACNH 3.0.3 from your own game folder using the setup instructions in the README. On Windows the Ally build command is:

```powershell
py tools/setup_acnh.py --game C:\ACNH-game --no-nvidia-optimizations
```

Use the generated Release player with its adjacent SDL3.dll. The measured game build ID was `FF1D1C05670DB6021C85B624A710B963`. Keep ordered replay, frame generation off, handheld mode, native resolution, balanced FSR, camera enabled and reduced fog. Use a separate copy of the save and warm pipelines on the host under test. Record the display refresh rate, power mode, settings, game time and route. Keep game files, saves and driver caches local. The public route files are sufficient to replay the inputs. A matching save and starting location are required to reproduce the scene.

The PE sections of the two Windows players differed in two instruction operand bytes that select the profiling counters for pool finalization and invalidation.

## Reproduce the comparison

| Gameplay route | Windows at or above 29.9 fps | Main misses |
| --- | ---: | --- |
| Day, 10:00 | 26 / 32 | Walking orbit, full-zoom orbit, pitched full-zoom run |
| Evening, 19:00 | 48 / 54 | Wide orbit, simultaneous orbit and walk |

The day run used the installed player. The evening run used a separate Release link of the same optimization pass. Each used a save copy and a warm pipeline cache. The scripted local date was November 22, 2026. The original runs used a process-local `NX_TIME_OFFSET` in seconds. Keep that offset fixed during a run.

The route directory contains the literal `NX_INPUT` strings, scene boundaries and all 86 reference durations. Set `NX_FREECAMERA_TRACE=1` to record pose and `NX_FRAME_PROFILE=1` to investigate waits. The Windows capture tool prepares a save copy and records a runtime log. For cadence, record the monotonic timestamp at entry to `QueuePresentTexture` indexed by its present number. For each nonoverlapping 60-present window, compute `60e9 / (end_ns - start_ns)`. Count a window when the result is at least 29.9. Report missing endpoints separately. Inventory is exercised but excluded from the gameplay score. This historical measure describes guest present cadence. Measuring independent simulation and display cadence requires additional counters. [Route inputs, windows and measurements](benchmarks/ally/) · [Windows capture tool](../tools/capture_performance.py)

The camera integrates stick movement using elapsed time. Identical frame-indexed inputs can end at different headings. Compare yaw, pitch and zoom in moving runs, and use a stationary matched pose to isolate rendering cost. In the slow pitched 3× view, ordered replay consumed about 40 ms of CPU time per frame on a single thread. The final fixed-view culling trial measured 21.32 fps with the existing bound and 21.56 fps with a tighter bound. Its estimated advantage was 0.52 ms per frame with a paired 95% interval from −0.47 to 1.51 ms. The large-geometry upload cache also showed no reliable gain. Parallel replay produced a one-frame image pulse. These trials remain outside the baseline. Resume replay optimization only if a profile identifies a specific cost large enough to change a failing gameplay window.

## Current game-thread profile on the Ally

The November 29 3× diagnostic used the evening route on the Ally's internal panel. It sampled every fourth framework iteration through a light view, orbit/walk, and a final fixed pose. The table uses actual parent-child timestamps on the framework thread. Each actor-manager measurement is included in SceneMgr and each Large recorder measurement is included in PostCalc. The times include instrumentation.

| Game-thread task | Orbit/walk and settling, wall / CPU ms (45 samples) | Held view, wall / CPU ms (300 samples) |
| --- | ---: | ---: |
| Framework | 37.17 / 31.60 | 35.49 / 28.65 |
| SceneMgr | 15.86 / 10.76 | 15.01 / 10.73 |
| ↳ ActorMultiCalc and actor lifecycle | 10.70 / 9.72 | 10.13 / 9.11 |
| PostCalc | 18.35 / 17.71 | 17.79 / 16.77 |
| ↳ Large mode-0 recorder | 16.04 / 14.93 | 15.64 / 14.84 |

The Large recorder's 15.64 ms elapsed time divides into 4.01 ms of instance traversal, 3.13 ms of material handling, 7.66 ms elsewhere in the layer recorder, and 0.84 ms outside those regions. The layer recorder at `main+0x386d190` walks draw buckets and calls setup, per-item and teardown methods. Its 7.66 ms includes callbacks plus profiling overhead. A serial optimization should target repeated work within an identified callback. Sampling before general recompiler changes also matters. In an independent 1,484-stack capture, indirect dispatch outside the already addressed visibility traversal accounted for 46 game-thread samples.

The Large recorder occupied 15.64 ms of a 15.65 ms final PostCalc drain. Other mode-0 jobs overlapped the drain by 0.88 ms in the held view and 0.33 ms during orbit. Moving the whole recorder behind the same join would leave the dependency intact. The parallel experiment with plausible scope is to prepare independent layer inputs on workers, with private output per job, then submit them in guest order. Establish which passes share uniforms, callbacks or compute-written data before choosing a batch.

### Optimization priorities

1. **Specialize the expensive layer callback.** In a separate exact-symbol 2× capture, 146 main-thread stacks contained the layer recorder after excluding the known instance and material functions. All 146 returned through the call at `main+0x386d42c`, and 93 passed through target `main+0x39052e0`. Of those 93 stacks, 72 contained its descendant `main+0x38eec04`. Start there and test any specialization against the ordered guest stream. The target's share of those stacks does not measure its milliseconds in the 3× capture.
2. **Split the actor manager's serial callback loop by actor type and effect.** A separate 3× run timed the original actor scheduler without the broader callback probe. In 129 held-view manager invocations, mean manager time was 9.87 ms. Building the actor list took 0.12 ms. The ordered interphase callbacks took 2.51 ms. Inspect the callees reached through `main+0x5faa20` from this loop. CPU-only work with immutable inputs and disjoint outputs is a candidate for worker execution followed by an ordered commit. Guest callbacks that acquire locks or mutate shared actors require their existing ordering until their dependencies are established.
3. **Test parallel rendering preparation at a boundary with owned data.** The layer recorder has considerably more measured work than the standalone dispatch wrappers. Measure overlap from input publication to the final join. Keep target changes and compute writes in original order, compare the recorded stream and touched memory, then measure frame period on the moving route.

The existing actor phases already issue work to two peers and the framework thread. For held-view phases 0, 2 and 3, the mean times from first to last participant arrival at the final barrier were 0.016, 0.007 and 0.027 ms, over 129, 116 and 111 complete groups respectively. Each group processed about 334 actors. Intermediate dependency waits still occurred. Changing final-barrier load balance has little measured upside in this scene. A counter that attributed 42.87 ms of CPU per frame to all non-main guest workers in a separate 2× play run measures overlapping CPU consumption, not a serial delay.

## First investigation on the engine branch

1. **Find a guest simulation tick on 3.0.3.** Trace a candidate top-level field update with a monotonic timestamp, guest call site, thread and sequence number. Correlate it with player movement, animation advance and input sampling in the field. Repeat indoors and in a menu. Verify each candidate's meaning under a pause, transition and render stall. The older native-60 work documents changes to multiple subsystems and version-specific addresses. Verify every hook against this game's build ID and instruction words. [Native 60 Hz investigation](NATIVE60.md)
2. **Measure three independent rates.** Log verified guest update completions, guest present requests and actual displayed images against the same clock. Tag repeated or generated images separately. Include NVN submission and replay completion, present-slot waits and the VI tick. Currently `QueuePresentTexture` waits on a two-slot replay queue, schedules `gpu_present`, applies pacing and increments `g_frame`. Several camera and scripted-input paths consume that counter. VI also has its own display ticks. Trace the order through a stall before assigning any of these counters to simulation. [NVN queue](../runtime/src/nvn/nvn_queue.cpp) · [VI pacing](../runtime/src/hle_vi.cpp) · [Camera input](../runtime/src/features/camera/freecamera.cpp) · [Scripted input](../runtime/src/input_script.cpp)
3. **Run a controlled render-delay experiment.** On a save copy, capture a fixed-duration input sequence at baseline, then introduce a bounded delay on the rendering side. Measure updates per wall-clock second, distance travelled, animation period, input-to-update delay, audio underruns, and queue depth. Identify the first boundary where a late render delays an update. For the new experiment, index input by monotonic time or a verified tick. Keep the historical frame-indexed routes for baseline comparisons.
4. **Prototype at the measured boundary.** Start with the game's normal simulation step and give rendering a separately paced, completed state to consume. Establish ownership and lifetime of that state before allowing the guest to advance past it. Preserve the order of GPU writes, readbacks and synchronization the guest observes. Bound queued work and report what happens to late render requests. Test 30 Hz updates against several render rates on the Ally and on a second host.
5. **Check gameplay and display independently.** Verify real-time movement, camera response through the full orbit and zoom, animation, audio, clock-triggered events, indoor/outdoor transitions, save/reload and pause/resume. Compare consecutive rendered images for flicker. Publish simulation ticks/s, distinct rendered frames/s, display intervals and input latency alongside the historical route score. A stable simulation at a lower rendering rate is a useful milestone. The 30 fps rendering goal remains open until measured on representative gameplay.
