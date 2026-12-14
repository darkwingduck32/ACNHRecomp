# Local 3.0.3 reference capture

The Windows capture player uses five generated guest translation units with
read-only hooks. The producer records the instance transform and resource as
the terrain node is enqueued. The selector records accepts inside the pass-four
scope. The matrix hooks copy the calculated view and projection before guest
graphics encoding. The existing runtime readback supplies only the reference
image.

From the repository root, use the ACNH 3.0.3 data and the staged camera build
used for the private `held-four` fixture. The overlay verifies the main build
ID, selected instructions, and unique generated insertion markers. The
relinker needs the existing static Release Ninja build, its generated sources,
and the matching local clang-cl and MSVC environment. The runner needs Python
with Pillow and the private benchmark fixture and resources configured by
`private/perf-dec10/run_game.py`.

```powershell
py tools/native_scene/reference_capture/overlay.py --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --output private/native-terrain-capture/source-port/overlay
py private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping private/native-terrain-capture/source-port/overlay/mapping.json --output private/native-terrain-capture/source-port/native-terrain-reference.exe
py tools/native_scene/reference_capture/run.py --player private/native-terrain-capture/source-port/native-terrain-reference.exe --case private/native-terrain-capture/source-port/reference-1380
```

The runner uses a fresh copied save, a neutral camera by default, and a frozen
local time of 10 a.m. on November 22, 2026. Optional `--yaw` and `--pitch`
set the initial camera offsets in degrees. `--zoom` sets the zoom scale.
`--walk-before` starts scripted walking a specified number of frames before the capture.
The runner starts the player and read-only identity
resolver and checks the original save manifest at exit. Use a free local desktop
and GPU. Generated guest code, executables, scene rows, resource addresses,
save files, and images belong under `private/`.

The default records guest frame 1380 and its two neighbors. The middle frame
is presented as 1381 in the inline path. `scene.raw` is read by
`tools/native_scene/capture.py`. `scene.raw.identity.json` provides runtime
name candidates or reachable BFRES headers, which still need to be matched
against decoded resources. `reference.png` is the active top-left portion of
the texture from `frames/01381.ppm`. `reference.json` gives the guest pass
extent, texture extent, active rectangle, and source image hash.

In the verified fixture the guest pass was 1280×720, the source texture was
1600×900, and the active rectangle was 1067×600. Use normalized image
coordinates for comparison. The matching outdoor view call sites were
`main+0x374b944` and `main+0x292cb0c`. The 31° field projection recorded at
`main+0x3883ab0` has a far plane of 100,000 and an aspect matching the terrain
pass. The temporary perspective from `main+0x39af850` has a 34° vertical
field of view and places several terrain landmarks visibly farther from the
reference. Orthographic context rows describe a separate pass. Probe and
framebuffer readback work can affect the captured frames'
timings, so use an uninstrumented run for performance comparisons.

Generate the overlay with `--worker-timeline` to add diagnostic worker and
consumer ordering. Kind 30 records a scheduler enqueue, final dispatch entry,
return from the worker join, or return from layer setup at subtypes 0 through 3.
The enqueue and accepted terrain records also include a host thread ID in
payload word 30. The join event is on the edge after the actual worker call,
which is skipped when the scheduler pointer is absent.

```powershell
py -m tools.native_scene.reference_capture.worker_timeline private/<case>/scene.raw
```

The combined orbit capture matched all 6,188 scoped accepts to preceding enqueues. Its three producer threads had finished enqueueing before the observed pass. The final scheduler join returned after those accepts, so that return is too late to supply data to a draw issued inside the pass.

Apply the Drum extension to the generated reference overlay to capture the outdoor Drum manager during the selected terrain pass. On the pinned build, the resulting kind 51 record holds angle, offset, intensity and radius base. The authoring helper reads the field wave tuple from the local `StaticParam.pack` and writes a new private capture with both sources in kind 50. The raw reference capture stays intact.

```powershell
py -m tools.native_scene.reference_capture.drum_overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --terrain-overlay private/<new-overlay>
# Relink and run the augmented reference player before deriving the combined row.
py -m tools.native_scene.terrain_bypass.authored_config private/<case>/scene.raw private/<case>/scene-drums.raw
py -m tools.native_scene.terrain_selection private/<case>/scene-drums.raw private/<case>/scene.raw.identity.json private/game/romfs private/<case>/manifest.json --drum --projection-caller 0x3883ab0 --projection-far 100000
```
