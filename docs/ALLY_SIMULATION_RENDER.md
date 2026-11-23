# ACNH simulation and rendering on the ROG Ally

**The 30 fps goal is open.** On the Z1 Extreme, the ordered-replay baseline reached the 30 fps threshold in 74 of 86 measured gameplay windows (86.0%). The target is at least 78 of these 86 windows, with comparable gameplay coverage, the full 360° camera and the full 3× zoom range. These routes sample gameplay on one island. A different save, game event, heading or host can change the workload.

## Start on another host

`perf/rog-ally-x` now caps outdoor zoom-out at 2× as a frame-drop workaround. Full rotation and the 0.25× close limit are retained. The 74/86 result below describes the earlier 3× build. The engine investigation branch starts from that baseline and retains 3× for comparison. The capped build has no separate route score yet.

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

## First investigation on the engine branch

1. **Find a guest simulation tick on 3.0.3.** Trace a candidate top-level field update with a monotonic timestamp, guest call site, thread and sequence number. Correlate it with player movement, animation advance and input sampling in the field. Repeat indoors and in a menu. Verify each candidate's meaning under a pause, transition and render stall. The older native-60 work documents changes to multiple subsystems and version-specific addresses. Verify every hook against this game's build ID and instruction words. [Native 60 Hz investigation](NATIVE60.md)
2. **Measure three independent rates.** Log verified guest update completions, guest present requests and actual displayed images against the same clock. Tag repeated or generated images separately. Include NVN submission and replay completion, present-slot waits and the VI tick. Currently `QueuePresentTexture` waits on a two-slot replay queue, schedules `gpu_present`, applies pacing and increments `g_frame`. Several camera and scripted-input paths consume that counter. VI also has its own display ticks. Trace the order through a stall before assigning any of these counters to simulation. [NVN queue](../runtime/src/nvn/nvn_queue.cpp) · [VI pacing](../runtime/src/hle_vi.cpp) · [Camera input](../runtime/src/features/camera/freecamera.cpp) · [Scripted input](../runtime/src/input_script.cpp)
3. **Run a controlled render-delay experiment.** On a save copy, capture a fixed-duration input sequence at baseline, then introduce a bounded delay on the rendering side. Measure updates per wall-clock second, distance travelled, animation period, input-to-update delay, audio underruns, and queue depth. Identify the first boundary where a late render delays an update. For the new experiment, index input by monotonic time or a verified tick. Keep the historical frame-indexed routes for baseline comparisons.
4. **Prototype at the measured boundary.** Start with the game's normal simulation step and give rendering a separately paced, completed state to consume. Establish ownership and lifetime of that state before allowing the guest to advance past it. Preserve the order of GPU writes, readbacks and synchronization the guest observes. Bound queued work and report what happens to late render requests. Test 30 Hz updates against several render rates on the Ally and on a second host.
5. **Check gameplay and display independently.** Verify real-time movement, camera response through the full orbit and zoom, animation, audio, clock-triggered events, indoor/outdoor transitions, save/reload and pause/resume. Compare consecutive rendered images for flicker. Publish simulation ticks/s, distinct rendered frames/s, display intervals and input latency alongside the historical route score. A stable simulation at a lower rendering rate is a useful milestone. The 30 fps rendering goal remains open until measured on representative gameplay.
