# Live terrain probe

The Windows Vulkan DLL consumes copied camera and instance data while the reference game is running. Its worker owns the device and render targets. It loads geometry once, accepts a bounded queue of owned frames, and writes timings. Image mode also writes the completed frames. The reference executable can load it through an explicit diagnostic option.

```powershell
$build = 'private/native-terrain-proof/live-build'
cmake -S tools/native_scene -B $build -G 'Visual Studio 17 2022' -A x64 -DNATIVE_SCENE_BUILD_TESTS=ON -DNATIVE_SCENE_BUILD_LIVE_PROBE=ON
cmake --build $build --config Release --parallel 4
ctest --test-dir $build -C Release

$pilot = 'private/native-terrain-capture/live-pilot'
py -m tools.native_scene.reference_capture.live_assets private/game/romfs "$build/base-ground.nxs"
py -m tools.native_scene.reference_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --output "$pilot/overlay" --live-base-ground --worker-timeline
py private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$pilot/overlay/mapping.json" --output "$pilot/native-terrain-live-reference.exe"
py -m tools.native_scene.reference_capture.run --player "$pilot/native-terrain-live-reference.exe" --case "$pilot/check-1380" --live-renderer "$build/Release/native_scene_live.dll" --live-assets "$build/base-ground.nxs" --walk-before 30
py -m tools.native_scene.reference_capture.verify_live "$pilot/check-1380" private/game/romfs "$build/Release/native_scene_renderer.exe"
py -m tools.native_scene.reference_capture.run --player "$pilot/native-terrain-live-reference.exe" --case "$pilot/live-only-1380" --live-renderer "$build/Release/native_scene_live.dll" --live-assets "$build/base-ground.nxs" --walk-before 30 --live-only
```

Producer callbacks copy the same-frame pre-encoding terrain transforms into three bounded frame records. The pinned enqueue site gives the manager, node base and index for `0x38`-byte entries. The first verified layout in each frame gets up to 16,384 indexed slots. Each slot publishes its copied transform independently, and other manager or node addresses go through a keyed lookup. Model classification is cached per producer thread for the frame. Camera callbacks copy the selected view and projection matrices. The main color-only pass resolves each accepted `FldUnit/Base_0` instance against its earlier producer record and seals the frame in acceptance order. A repeated accept must still match the first accepted resource and transform. The DLL copies the Vulkan clip matrix and instances before returning, then uses the one position and index mesh in `base-ground.nxs`.

The paired capture retains the raw scene and reference image for independent comparison. The `--live-only` mode waits for the same three native images and timing rows. Both modes run the reference game's ordinary drawing path.

On the same scripted walk, the original keyed overlay and the indexed overlay each drew 371, 373, and 373 Base_0 instances at frames 1379–1381. Their images matched byte for byte in paired and live-only mode. The indexed paired images also matched the independent snapshots rendered from the raw capture. The indexed live-only run wrote no raw scene or reference image. Both indexed runs handled 4,554, 4,592, and 4,592 producer callbacks with zero keyed fallbacks. The original runs are under `private/native-terrain-capture/typed-live/` and the indexed runs are under `private/native-terrain-capture/typed-dense/`.

`native_scene_live.tsv` reports submission and pass timing. The reference player's `stdout.log` records producer, camera, accept, seal, and enqueue costs. These CPU callback medians cover three frames per run. Producer times sum callback elapsed durations, which can overlap across threads.

| Mode | Keyed producer | Indexed producer | Keyed accept | Indexed accept |
| --- | ---: | ---: | ---: | ---: |
| Paired | 2.354 ms | 0.618 ms | 0.265 ms | 0.158 ms |
| Live only | 2.454 ms | 0.687 ms | 0.235 ms | 0.147 ms |

The probe draws to its own offscreen target. Replacing the game's color draw requires the separate in-pass attachment work.

## Opaque terrain catalog

The default remains `Base_0`. The catalog adds the locally decoded single-mesh `mGrass` and `mCliff` sections in `FldUnit`, `FldUnitCliff`, and `FldUnitRiver`, using the offline terrain palette. The generated lookup table binds exact archive and model names to stable resident mesh slots. The runner checks the entire flat NXS1 asset snapshot against those local assets, and the player checks the catalog fingerprint before opening the DLL.

```powershell
$catalog = 'private/native-terrain-capture/live-terrain-catalog'
$python = 'private/venv/Scripts/python.exe'
& $python -m tools.native_scene.reference_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --output "$catalog/overlay" --worker-timeline --live-terrain-romfs private/game/romfs
& $python -m tools.native_scene.reference_capture.live_assets private/game/romfs "$catalog/terrain.nxs" --terrain
& $python private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$catalog/overlay/mapping.json" --output "$catalog/native-terrain-catalog.exe"
& $python -m tools.native_scene.reference_capture.run --player "$catalog/native-terrain-catalog.exe" --case "$catalog/check-1380" --live-renderer "$build/Release/native_scene_live.dll" --live-assets "$catalog/terrain.nxs" --walk-before 30 --live-terrain
& $python -m tools.native_scene.reference_capture.verify_live "$catalog/check-1380" private/game/romfs "$build/Release/native_scene_renderer.exe" --terrain
& $python -m tools.native_scene.reference_capture.run --player "$catalog/native-terrain-catalog.exe" --case "$catalog/live-only-1380" --live-renderer "$build/Release/native_scene_live.dll" --live-assets "$catalog/terrain.nxs" --walk-before 30 --live-terrain --live-only
```

In catalog mode, the live pass considers every accepted selector inside the verified outdoor color pass. Each node contributes its original BFRES section order at the first acceptance, and a later resource or transform conflict omits that node's placements. The paired verifier uses exact archive and model pointer paths from the independent raw capture while ignoring unrelated candidate strings, then runs the offline selector and normalizer on the same frame. The native timing table reports resident mesh and instance counts, the player log adds active mesh counts, and paired verification writes per-mesh counts under `native-check/`.

The local catalog contains 177 meshes, including 1 ground, 132 cliff, and 44 river-bank meshes. Each paired walking image matched the independent offline reconstruction and the live-only image byte for byte. The same player reproduced the three previous Base_0 images in default mode. The runs are under `private/native-terrain-capture/live-terrain-catalog/`.

| Frame | Active meshes | Instances | Draws |
| ---: | ---: | ---: | ---: |
| 1379 | 14 | 1,755 | 230 |
| 1380 | 14 | 1,755 | 230 |
| 1381 | 14 | 1,752 | 230 |

## Continuous stats-only capture

`--live-stats-only` uses the stats entry point and skips color readback, PPM output, and the paired reference capture. Add `--live-frames COUNT` to start an exact range at `--frame`. The runner requires every timing row in order and extends scripted walking through the selected interval. Without a count, the timing range is still the three frames around `--frame`.

The producer retains at most four frame slots. A callback holds its frame generation until it returns, and the outdoor pass holds that generation through submission. A slot can retire only after the pass seals it and every callback releases it. Dense placement storage can then be reused for a different generation. The runner reads the growing timing file incrementally.

```powershell
& $python -m tools.native_scene.reference_capture.run --player "$catalog/native-terrain-catalog.exe" --case "$catalog/stats-walking-120" --live-renderer "$build/Release/native_scene_live.dll" --live-assets "$catalog/terrain.nxs" --frame 1380 --walk-before 18 --live-terrain --live-drum --live-stats-only --live-frames 120
```

The tested walk produced all 120 ordered timing rows for frames 1380–1499, each with the authored Drum parameters and 177 resident meshes. Instance counts ranged from 1,639 to 1,766. The renderer reported median submission and GPU render times of 0.067 ms and 0.087 ms. The native output folder contained only `native_scene_live.tsv`. A separate paired run matched the previous Drum images and independent reconstruction byte for byte across frames 1379–1381. Both runs are under `private/native-terrain-capture/live-stream/`.
