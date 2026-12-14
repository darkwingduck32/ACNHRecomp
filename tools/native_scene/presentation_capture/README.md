# Native terrain presentation

This diagnostic presents the direct terrain and Drum stream in the existing game window. The live terrain producer publishes an owned frame to the host. The renderer places its result in a Vulkan image on the window runtime's device and graphics queue. The existing swapchain path blits the native image and presents it.

The option applies to the synchronous Windows SDR path. The stock renderer and simulation services continue running upstream in preview mode. The comparison uses the Vulkan source immediately before the swapchain blit, and the verifier checks the successful presentation result in each requested slot.

```powershell
$base = 'private/native-terrain-capture/native-present'
$build = 'private/native-terrain-proof/handoff-build/Release'
py -m tools.native_scene.reference_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --output "$base/overlay" --live-terrain-romfs private/game/romfs
py -m tools.native_scene.presentation_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --terrain-overlay "$base/overlay"
py private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$base/overlay/mapping.json" --output "$base/native-present.exe"
py -m tools.native_scene.presentation_capture.run --player "$base/native-present.exe" --dll "$build/native_scene_live.dll" --renderer "$build/native_scene_renderer.exe" --assets private/native-terrain-capture/live-terrain-catalog/terrain.nxs --case "$base/walking-1380"
```

The local walking run presented guest frames 1379–1381 in real presentation slots 1380–1382. The middle source image matched its standalone reconstruction byte for byte at 1280 × 720. It contained 1,734 terrain instances and 12,266 triangles.

## Prepare from live island sources

The early path prepares a source frame before the corresponding stock replay, one guest tick after scene publication. In the walking proof, source frames 1379–1381 lined up with replay slots 1380–1382 and presentation slots 1381–1383. The guarded color cut requires both the correct source ID and a completed native Vulkan image. Its forced-stock control restores the original leaf order, handles and buffer addresses. [Guarded terrain cut](../terrain_bypass/README.md)

Build a catalog from the local ROMFS and a paired resident capture. The arguments below include the ordinary river tiles, mature oaks, season-dependent ground, and coast and ocean from the same copied save. `scene_overlay` installs the corresponding typed sources and the independent reference observers in a private mapping.

```powershell
$base = 'private/native-island-window'
$build = 'private/native-terrain-proof/grass-build/Release'
$untiler = 'private/perf-dec10/checks/tiling_test.exe'
$canopy = 'private/native-tree-affine/camera-oak.zs'
py -m tools.native_scene.player_capture.live_assets private/native-player-face/orbit-1380/scene.raw private/game/romfs $untiler "$base/catalog" --river --oak-canopy $canopy --grass --shoreline-from private/perf-save/dense-fixture
py -m tools.native_scene.presentation_capture.scene_overlay --catalog "$base/catalog" --output "$base/overlay"
py private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$base/overlay/mapping.json" --output "$base/native-island.exe"
py -m tools.native_scene.presentation_capture.run --player "$base/native-island.exe" --dll "$build/native_scene_live.dll" --renderer "$build/native_scene_renderer.exe" --assets "$base/catalog/live-player-assets.nxs" --case "$base/paired" --resident --untiler $untiler --river --oak-canopy $canopy --grass --shoreline --early --audit-submits
```

Use `--live-only --frame 1378 --frames 121` for a run without raw rows or image readback. `--measure-prepare` records the time from scene publication to Vulkan preparation and the time spent preparing the image. The result lists the first preparation separately from later frames.

`--background` can start the next source's native render after the preceding successful present. In two 301-frame runs it prepared all 301 sources before their replay slots. Median publication wait was 7.4 and 7.1 ms, versus 24.3 and 24.4 ms in the synchronous runs. Whole-frame pacing varied across runs.

Add `--house-from private/perf-save/dense-fixture` when building the catalog and `--house` when running it. The catalog needs a resident capture that includes the typed house matrix and closed-door observations. The paired orbit received the wall, roof, door and knob in all three slots and matched the standalone 1280 × 720 image. A 121-frame walk also presented the house profile without raw rows or image readback. [House source](../house_capture/README.md)

Build and run with `--river-bed --terrain-albedo` to include opaque riverbank and bed sections with the authored base texture, alongside the authored cliff albedo. The paired orbit gained 100 riverbank and bed placements and filled the visible gap on the far riverbank. The source image matched its independently reconstructed 327-mesh, 1,593-instance frame.

Use `--export-stream` with a resident catalog to write `native-scene.nxf` into the case. It stores the exact source IDs, camera, instance transforms, terrain parameters, bone palettes, foliage grades and sprites at the scene publication boundary. The header pins the matching immutable catalog SHA-256. The file is published once the selected consecutive source window completes. The export is a scene-input capture and is outside the pacing measurements.

## Standalone live viewer

Use a player linked from the current `scene_overlay` with a composed resident catalog. Start the viewer with that exact catalog and an unused local channel name, then run the copied-save source with the same name. Supply the scene options used to build the chosen catalog. This example uses the catalog in the preceding commands.

```powershell
$name = 'island-walk'
$assets = "$base/catalog/live-player-assets.nxs"
native_scene_viewer.exe $assets --follow $name
```

```powershell
py -m tools.native_scene.presentation_capture.run --player "$base/native-island.exe" --assets $assets --case "$base/standalone-live" --resident --river --oak-canopy $canopy --grass --shoreline --early --live-only --frame 1378 --frames 121 --external-channel $name --headless-source
```

The Windows transport holds one complete typed frame in a local shared memory slot. A reader copies the frame before releasing the slot and validates its source ID, dimensions and catalog digest. The producer can skip a publication while the reader is copying. A slower viewer receives the latest available source, and swapchain retries retain the already converted frame. The viewer logs each displayed source ID and exits after the source closes the channel or the configured viewer limit is reached.

In both a headless-source run and a separate two-window run, the channel published all 121 walking frames and the viewer presented each source ID from 1378 through 1498 with Vulkan synchronization validation enabled. The headless game exposed no game swapchain and the independent viewer supplied the display. The source game still executed its original upstream graphics commands. Optional `--export-stream` writes an offline copy of the exact scene inputs from the same publication boundary.

Build an edge-enabled catalog with `--grass-edge` alongside its grass profile, then pass `--grass-edge` to the external-channel runner. The typed protocol carries the eye and environment blend for each source. The desktop presented all frames in the 601-frame daytime and 121-frame evening walks, with zero busy publications and Vulkan synchronization validation enabled. The longer sources created no scene capture or stream file. The viewer exited when a source completed while its window stayed minimized. In a separate run it resumed at the current source after restore and presented all 532 remaining frames. [Ground material evidence](../terrain_material/README.md#base_0-edge-color)

The desktop walking proof used this catalog configuration. It requires the paired resident, mouth, and eye captures and the same copied exterior save. Rebuilding it produced SHA-256 `52c81db6f92ee13b22a896f85bec919725e4c9cb3d36444e58f39d667097d943`.

```powershell
$base = 'private/native-island-grass-edge'
$romfs = 'private/game/romfs'
$save = 'private/perf-save/dense-fixture'
$canopy = 'private/native-tree-affine/camera-oak.zs'
$untiler = 'private/perf-dec10/checks/tiling_test.exe'
$scene = 'private/native-island-minimap-geography/paired-visible/scene.raw'
$mouth = 'private/native-island-mouth/paired-visible/scene.raw'
$eye = 'private/native-island-eye/paired-visible/scene.raw'
py -m tools.native_scene.player_capture.live_assets $scene $romfs $untiler "$base/catalog" --frame 1381 `
    --river --river-bed --terrain-albedo --oak-canopy $canopy --oak-color --grass-shapes --grass-edge `
    --shoreline-from $save --house-from $save --minimap-from $save --minimap-geography --clock-hud `
    --skin-base --mouth-from $mouth --eye-from $eye --eye-frame 1381
```

Relink the player with the resulting catalog using `scene_overlay`. For headless playback, add `--river --river-bed --terrain-albedo --oak-color --grass-shapes --grass-edge --shoreline --house --clock-hud --minimap --minimap-geography --mouth-base --eye-base` to the external-channel run in place of its smaller scene selection. The walking proof used `--yaw 24 --pitch 12 --zoom 1.2 --walk-before 18 --frame 1378 --frames 601`. The shorter evening proof used 121 frames with `--clock 2026-11-22T19:30:00`.

## Native-only outdoor handoff

This proof starts the copied save with stock graphics in synchronous headless mode. After the game publishes source frame 1378 to the independent Vulkan viewer, it stops storing guest graphics commands and bypasses guest GPU command submission from frame 1379 onward. Command buffers retain logical memory accounting, and the source writes host-generated counter values directly to the game's mapped CPU addresses. The viewer renders and presents from the typed scene catalog, transforms, palettes and other live inputs.

The desktop run verified 600 consecutive exclusive source frames and measurable horizontal movement of the resident from the world-space skin palette. The proof counted 13,074,885 omitted command records, 600 bypassed submissions, zero unexpected command appends and zero unmapped counter addresses. The live viewer presented all 601 source frames, including the handoff, with Vulkan synchronization validation enabled. The scene export also contains the full sequence.

With `--from-launch`, the source starts with guest recording and replay disabled and uses a fresh game-process pipeline cache. In the original desktop run, the scripted title and loading sequence reached the same outdoor walk. Source frames 0 through 1978 bypassed all 1,979 submissions and appended zero commands. That run started scene capture at the outdoor walk and presented all 601 outdoor frames. Counter values are generated as the game calls the counter API.

A paired desktop comparison used the same player binary, copied save, camera, scene catalog, viewer and input script with guest graphics enabled for the control. Both viewers presented 601 frames. Over 540 outdoor frame intervals, game-process CPU time fell from 51.5 to 37.7 ms per frame and frame-time p95 from 36.4 to 33.5 ms at the 30 FPS cap. These CPU measurements cover the game process. The independent viewer ran in both cases.

Generate a private player overlay using the prepared `replay-retire-v2` mapping, then link it against the pinned static build. Run the harness with the existing copied save, resident catalog, standalone viewer, local validation layer and Python capture dependencies, including `cryptography` for the copied save. It writes the complete scene stream, source traces and `exclusive-proof.json` to the new case.

```powershell
$base = 'private/native-exclusive-repro'
$python = 'private/venv/Scripts/python.exe'
& $python -m tools.native_scene.presentation_capture.exclusive_overlay --output $base
& $python private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$base/mapping.json" --output "$base/native-exclusive.exe"
& $python -m tools.native_scene.presentation_capture.exclusive_run --case "$base/outdoor-walk" --player "$base/native-exclusive.exe" --frames 601 --from-launch
```

The optional `--auxiliary-passes 1` trial retires three follow-up scene callbacks after the native viewer channel accepts the same source frame. A matching 3.0.3 call site and primary scene selector are required for each callback. The game continues through the dispatcher's follow-up logic. Use `--auxiliary-passes 0` for the paired control, with the same `--guest-pass` setting in both runs. The verifier checks each retired callback against a successful frame publication and reports coverage by stage.

Use `--depth-traversal 1` to bypass the primary view's guest depth draw list before the typed scene is published. The launch-exclusive overlay checks the pinned 3.0.3 caller and callback, active source frame, and producer-only terrain profile. The game still runs the surrounding depth pass and its completion callback. Use `--depth-traversal 0` for a paired run on the same binary and catalog. The harness reports the number of matching depth traversals and verifies the native scene stream and viewer independently.

Two desktop comparisons ran the same evening orbit script in opposite trial orders with the primary and auxiliary guest passes retired in every run. Each run displayed all 601 source frames through a 550° sweep. The depth bypass cut logical guest graphics calls by approximately 83%, from about 3,865 to 653 per frame. Game-process CPU time fell by 2.95 ms per frame in one pair and rose by 0.14 ms in the other, with pacing at the 30 FPS cap. The house round trip displayed 595 gameplay frames with the trial enabled, including 390 indoor frames. The game process opened no Vulkan device and accessed no legacy command lists. The trial remains opt-in. The comparison and rendered examples are in `private/native-room-route/proof/depth-traversal`.

Use `--from-launch --no-handles` to run the producer-only source with empty command handles. The guest still receives its existing CPU-side command and control memory estimates and counter completions. Finalization returns an empty result, and the source audits the handle arguments to nested calls and submit requests. The isolation check requires zero issued or submitted handles and zero legacy list accesses. For the copied-house route, set `NX_NATIVE_SCENE_NO_HANDLES=1` in the player environment and use `verify_room --require-no-handles`.

The handle-free source presented all 601 frames of the evening orbit and 595 gameplay frames in the house round trip on the desktop. The house route resumed outdoor rendering after 389 indoor frames. A daytime orbit with the guest traversals enabled presented all 301 frames and audited zero nonempty handles. The same-binary evening control issued 111,409 handles by frame 1920. The handle-free run issued zero and completed 112,920 finalization calls. This pair measured 33.0 ms of game-process CPU time per frame in the control and 34.0 ms in handle-free mode, with both at the 30 FPS cap. The report is in `private/native-room-route/proof/no-command-handles`.

Add `--account-only` to the handle-free launch to route the reviewed NVN draw, bind, state, compute and copy calls directly to CPU command-memory accounting. The runtime preserves the command counts for bulk binds and clears, and completes counter writes through the mapped guest memory pools. The verifier checks the legacy recorder, handles, Vulkan and the typed scene channel from launch. Set `NX_NATIVE_SCENE_ACCOUNT_ONLY=1` alongside `NX_NATIVE_SCENE_NO_HANDLES=1` for a copied-house run and pass `--require-account-only` to `verify_room`.

Two desktop comparisons exercised the full guest traversals with about 30,923 logical graphics calls per frame. All four runs presented 601 evening island frames at 30 FPS, and the accounting runs entered the legacy recorder zero times. Mean game-process CPU time was 35.75 ms per frame in the control and 36.89 ms with direct accounting. The house round trip combined direct accounting with the earlier guest pass bypasses and presented 593 frames, including 389 indoors, before resuming the island. The comparison is in `private/native-room-route/proof/direct-command-accounting`.

Add `--skip-terrain-staging` to an accounting-only launch to bypass guest uniform and draw-list preparation for catalogued terrain. The source reserves the original manager slot and copies the placement before retiring the staging. It performs the original model reset and runs the full guest path when the call requests additional model state updates or the dense placement capture fails. The frame verifier reports how many placements reached the native stream through the bypass.

The paired daytime orbit exercised the remaining guest passes with the earlier pass bypasses disabled. The terrain bypass lowered logical graphics calls from 32,590 to 17,183 per frame and game-process CPU time from 36.72 to 33.40 ms per frame. Both runs displayed all 301 typed frames at 30 FPS. In the evening comparisons with the earlier bypasses enabled, every catalogued terrain placement skipped staging and the CPU timings varied between pairs. All four evening runs began with the same 4,491 terrain instances. The house round trip presented 595 frames and resumed terrain rendering on the return to the island. The report and daytime frame are in `private/native-room-route/proof/terrain-staging`.

Build the resident catalog with `--field-grass` to include authored field grass clumps from `FldProcGrass`. The standalone renderer uses their live placement matrices and the shared seasonal grass material. `scene_overlay` and the exclusive runner use the field grass slots from the selected catalog. When `--skip-terrain-staging` is enabled, the catalogued clumps use the same ownership check and bypass as the rest of the terrain.

The desktop catalog added 25 field grass meshes and the daytime orbit published up to 3,909 clumps in a frame. Both runs displayed all 601 source frames at 30 FPS. With staging bypassed, logical graphics calls averaged 13,140 per frame against 33,650 in the control, and game-process CPU time was 35.97 ms per frame against 37.12 ms. The input script matched across the runs and resident movement varied. The house round trip displayed 595 frames with zero legacy recorder entries. The paired images and measurements are in `private/native-room-route/proof/field-grass`. The clumps use the native seasonal material and terrain deformation. Stock wind animation remains open.

Build the resident catalog with `--waterfalls` and use the standalone renderer from the same revision. The catalog includes the authored waterfall faces, cliffs and grassy banks from `FldUnitFall`. The renderer animates the waterfall surface from the source frame and uses the live outdoor lighting. Flow and foam use native shading, and the translucent wet-bank overlay is still open.

The copied-island waterfall route displayed all 301 frames at 30 FPS, with up to 18 waterfall surfaces in a source frame. Bypassing guest staging reduced logical graphics calls from 21,235 to 10,489 per frame in the paired desktop runs, with game-process CPU time near 32.4 ms per frame. The house round trip displayed 594 frames with zero legacy recorder entries. The report, original live-camera image and reframed view of the same scene are in `private/native-room-route/proof/waterfalls`.

## Native directional shadows

Add `--shadows` to the exclusive runner with an updated viewer. The native depth pass fits the directional light to the source scene, including off-camera casters. It applies the same terrain deformation and resident pose as the color pass and samples authored opacity for cutout materials. A second subpass shades world pixels before screen sprites. Scenes without outdoor lighting skip the shadow draw.

The wide daytime walk from source frames 1378 through 1978 presented every frame at 30 FPS with the guest passes and terrain staging bypassed. The source reported zero legacy recording entries and zero command handles. Vulkan synchronization validation reported no issues. The same typed frames measured median offscreen Vulkan time of 0.13 ms with shadows disabled and 0.29 ms with shadows enabled on the desktop RTX 4090. Shadow preparation on the CPU took a median 0.63 ms. A captured evening frame also showed directional shadows. The room frame matched byte for byte in both modes. The paired images and measurements are in `private/native-room-route/proof/directional-shadows`.

The depth pass covers catalogued native geometry. The shadow composite approximates direct-light attenuation in display color, with one shared 2,048 × 2,048 map. Shadow enablement is explicit while coverage and material parity expand.

## Play from the standalone window

Use `python -m tools.native_scene.presentation_capture.play` on Windows with a player linked by the current `exclusive_overlay`, a matching resident catalog and the built viewer. The launcher pairs the catalog with the player before starting either process. The session keeps its own save, settings and run logs in `--session`. Use `--save` with a copied device save when creating the session. To reopen the same session, use the same arguments and omit `--save` and `--clock`.

```powershell
& $python -m tools.native_scene.presentation_capture.play `
  --game private/game --save $copiedDeviceSave --session $sessionDirectory `
  --player $nativePlayer --viewer $nativeViewer --assets $residentCatalog
```

The viewer's close button and Escape request the game's normal desktop shutdown. Game audio uses the default playback device. Add `--mute` for a silent session. Add `--deadline-trace` to record timing files in that run's log directory. The viewer uses the game's preselected account from the copied account configuration.

The managed desktop test went from launch through the announcement to outdoor movement, then closed the viewer and reopened the same copied session. Both runs used the normal game shutdown path and reported zero guest recorder entries, command handles or legacy list accesses. The source save remained byte-identical and the launcher refused a second simultaneous launch of the same copy. [Managed desktop session report](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/managed-session/desktop-managed-session.json)

For harnesses that manage their own processes, start the viewer with `--follow <channel> --input` and set `NX_NATIVE_SCENE_INPUT=1` on the launch-exclusive game process. Use the same `NX_NATIVE_SCENE_CHANNEL` name for both processes. The game reads held keys through its existing player-one HID path. Focus loss and viewer exit release the keys. `NX_INPUT_TRACE=1` logs changes by game frame.

Managed play runs at 30 fps and presents the camera and terrain deformation supplied by each game frame. `--camera-trace <file>` records the camera matrix for each successful scene presentation submission.

**Shelved experiment.** Frame interpolation is on hold. The desktop camera trial reached 72 updates per second with about 37 ms of camera buffering and 35 late game frames on the live route. The measurements are available for a later revisit. [Camera motion report](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/camera-pan/camera-motion.json) · [Deadline report](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/camera-pan/desktop-evening-30fps.json)

| Controls | Game input |
| --- | --- |
| WASD · IJKL | Left stick · right stick |
| Space · Shift · X · F | A · B · X · Y |
| Q · E · Z · C | L · R · ZL · ZR |
| Arrow keys | D-pad |
| Enter · Backspace | Plus · Minus |
| Escape | Close the viewer |

When starting the source directly, clear `NX_INPUT` and set `NX_NATIVE_TERRAIN_FRAME=2` with `NX_NATIVE_SCENE_LIVE_FRAMES` large enough to cover startup and play. The managed launcher sets these automatically. The viewer shows a startup card until the live island backdrop arrives. The pinned 3.0.3 source observes the evaluated title layout and the viewer adds its Continue prompt over the backdrop. Let the title animation settle, then press Space in the viewer.

The source reports a loading gap after four frames without an offered scene. The viewer draws a loading card during the gap and resumes the live scene when published. A busy scene mailbox counts as an offered scene. The startup and loading cards use the Vulkan sprite pass and are excluded from scene-frame counts. The title prompt is drawn over the typed backdrop and shares its scene frame.

The desktop walkthrough presented 3,683 scene frames from the title backdrop through the morning announcement and outdoor movement. Two offered frames found the channel busy. A single viewer Space press advanced the title with the game input script disabled. The game bypassed 4,451 submissions and reported zero guest recorder entries, command handles or legacy list accesses. [Native title screenshot](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/native-title/native-title.png) · [Desktop route report](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/native-title/native-title.json)

## Guest scene preparation trial

The launch-exclusive overlay can retire the original primary scene preparation callback after the current source frame reaches the native channel. The trial checks the pinned caller, pass selector, source frame number and publication receipt. A failed or busy publication leaves the guest callback available for that frame.

Set `NX_NATIVE_SCENE_SKIP_GUEST_PASS=1` to retire eligible callbacks. Set it to `0` on the same executable to measure eligible guest callbacks as the control. Both modes report the callback interval and keep the existing viewer, input, game clock and scene publication settings. The copied-house driver accepts the equivalent `--guest-pass` switch. The trial is opt-in while additional routes and render states are investigated.

Two paired desktop walkthroughs used the same player, copied save, viewer and curtain interaction. Across source frame intervals 1380–2100, game-process CPU averaged 29.09 ms per frame in the control and 25.94 ms with the callback retired. Mean p95 frame time was 33.49 ms and 33.51 ms, respectively. The outbound island segment dropped from about 20,439 to 6,012 logical guest graphics operations per frame. Both trial runs presented 694 gameplay frames and verified the curtain interaction, return to the island, Vulkan isolation and zero legacy command-list access. An earlier control missed two display frames and was rerun. The comparison and raw traces are in `private/native-room-route/proof/guest-scene-pass`.

`exclusive_run` also accepts `--guest-pass`, `--viewer`, `--yaw`, `--pitch`, `--zoom`, `--orbit` and `--clock`. Pair `--guest-pass 0` and `--guest-pass 1` with `--from-launch` and the same player, catalog and camera settings. The wider runs used `--frame 1378 --frames 601 --orbit`. The day preset used `--yaw 24 --pitch 30 --zoom 3 --clock 2026-11-22T10:00:00`. The evening preset used `--yaw=-35 --pitch 18 --zoom 2.5 --clock 2026-11-22T19:30:00`.

Add `--deadline-trace` to a launch-exclusive run with a rebuilt player and viewer. The source records the pacer's scheduled deadline, when the game reaches the pacing wait and when pacing releases it. The viewer records when it receives each typed frame and when present has been queued and the Vulkan transfer fence has signaled. The report joins both traces on the source frame ID and uses the later completion to calculate pipeline slack. Positive slack is time remaining before the deadline. The p01 slack and p99 deficit describe the slow tail. Ready offsets start at the previous pacing release. Game work can start before that release, so these offsets describe when the frame was ready on the pacer's timeline. The report also includes paced frame time, viewer work time, missed deadlines and missing viewer frames. These measurements end before display scanout.

An instrumented desktop run measured 601 outdoor frames each in daylight and evening at 1280 × 720 with Vulkan synchronization validation enabled. The p99 paced frame intervals were 33.50 ms and 33.43 ms. The p99 deadline deficits were 0.36 ms and 2.76 ms, with seven and ten late frames. The viewer received every scored frame. Both routes exercised the expanded field grid and terrain staging bypass while the game recorded zero guest graphics commands. [Desktop deadline report](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/deadline-slack/desktop-30fps.json)

Each of the four desktop runs displayed all 601 native source frames and recorded a 550° camera sweep. Daytime game-process CPU averaged 39.99 ms per frame in the control and 35.21 ms with the callback retired. The evening pair averaged 36.95 and 33.30 ms. Across the four scored windows, p95 pacing was 33.46–33.49 ms. The wider day frame peaked at 5,890 terrain instances. Every cut followed a same-frame channel receipt, and all four games ran without a Vulkan loader or legacy command-list accesses. The evening timing used the frozen evening game clock with the current native lighting profile. The reports and rendered examples are in `private/native-room-route/proof/wide-guest-pass`.

## Rigid foreground objects

Add `--foreground` to the resident catalog build. It joins game-authored foreground IDs to BFRES models and compiles the rigid mesh sections and authored material maps once. The same live observer publishes registered placement matrices for all included IDs. The catalog covers trees, stumps, weeds, holly, vines, crop stages and stone variants. Material gradients use a fixed preview row. Seasonal or color variants without an exact model mapping, animated attachments and unsupported material sections are outside this profile.

Generate a new `scene_overlay` with the expanded catalog, pass that overlay to `exclusive_overlay --scene`, and relink its mapping as above. Pass the expanded `live-player-assets.nxs` to `exclusive_run --assets`. The proof report records the number of outdoor frames containing these objects and the peak number registered in a frame.

The desktop catalog contained 105 foreground variants and 182 mesh sections. With guest commands disabled from startup, the walking route observed mature cedars and palms. The source published added foreground objects on all 601 frames, with up to 26 added objects in one frame. The independent viewer presented every source frame under Vulkan synchronization validation.

## In-player preparation and scene coverage

`--prewarm` uploads the catalog up to 30 source frames before the selected window. In one paired orbit the upload took 76.6 ms and the first native image took 2.1 ms to prepare, compared with 73.7 ms when the upload happened in the first preparation. Independent pacing runs should include the earlier upload if startup latency matters. `--frustum-cull` enables conservative bounds for rigid native instances.

`--queue-ordered` returns after the native Vulkan submit reaches the caller's graphics queue. The synchronous swapchain path submits its transfer read on the same queue and waits before the native renderer reuses the image. The borrowed-device regression exercises both modes under Vulkan synchronization validation. The copied-save orbit reproduced the blocking path's image exactly with queue ordering enabled.

Two 301-frame runs per mode measured median native preparation of 1.18–1.36 ms with blocking submit and about 0.57 ms with queue ordering. All frames had a prepared native image in their expected slot. Overall pacing remained near 30 FPS in both modes.

Build and run with `--oak-color` alongside `--oak-canopy` to sample the captured per-tree grade on the authored trunk and canopy textures. Build and run with `--clock-hud` to include the localized clock atlas and to observe outdoor clock visibility every frame. The stationary orbit composed 22 clock sprites in one draw. The walking control recorded zero clock sprites. Each paired image matched the independently assembled native frame. [Oak material](../tree_capture/OAK_COLOR.md) · [Clock HUD](../hud_capture/README.md)

Terrain, the animated resident, river, mature oaks and the ground atlas reached 121 consecutive local presentation slots without a raw capture. The paired orbit at 24° yaw, 12° pitch and 1.2× zoom also included 97 static coast and ocean instances from the copied save. Its middle source matched the independent native render byte for byte at 1,487 instances and 100,698 triangles.

The C++ handoff test opens its own Vulkan device, renders two frames through the native backend, and copies their GPU images on the caller's queue. It also checks that the caller's device remains usable after the renderer closes. Use `-DNATIVE_SCENE_BUILD_TESTS=ON` with the standalone Vulkan build to run this check.
