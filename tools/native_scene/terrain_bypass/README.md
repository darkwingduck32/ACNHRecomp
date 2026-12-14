# ACNH 3.0.3 native terrain diagnostic

This Windows overlay replaces one verified grass color run with a native Vulkan draw on the game's active attachments. It is scoped to one recording frame on the copied benchmark island. The draw uses the local BFRES mesh, scene producer transforms, the captured camera, and the native scene shaders with a magenta diagnostic material.

The compact recorder stores 358 uniform-bind and draw-call pairs as one marker. The marker retains the original uniform addresses in order and the shared child handle through the normal submit lifetime. If native replay is unavailable, it replays the original bind/call sequence. After a native draw it applies the last original uniform binding before the surrounding commands resume. The stock path handles shadow, depth, feedback, and presentation.

## Build and run

Use the local static build at `private/handoff-camera/static-build`, its staged runtime and generated 3.0.3 main sources, and the same `private/game` and copied benchmark save used by the reference capture. The generator checks the NSO build ID `FF1D1C05670DB6021C85B624A710B963` and the guest opcodes before creating its private overlay. The relink script reads the existing Ninja inputs and compiles the replacement objects outside the base build. The runtime checks the loaded opcodes again when observation is enabled.

From the repository root on Windows:

```powershell
py tools/native_scene/terrain_bypass/test_probe.py
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/overlay.py
py tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping private/native-terrain-bypass/repro/mapping.json --output private/native-terrain-bypass/repro/player/native-terrain-probe.exe

py tools/native_scene/terrain_bypass/run.py compact --hybrid-compact --hybrid-snapshots
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify.py private/native-terrain-bypass/repro/runs/compact
py tools/native_scene/terrain_bypass/run.py fallback --hybrid-compact --force-hybrid-fallback
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify.py private/native-terrain-bypass/repro/runs/fallback --expect-fallback
```

The default runner observes without changing rendering. `--hybrid` keeps the original recording available and substitutes the native draw during replay. `--hybrid-compact` also compacts the recording. `--hybrid-snapshots` reads back the active color attachment around the native draw. `--force-hybrid-fallback` exercises stock replay of the compact marker. `--diagnostic-cut-selector0` is a separate removal control that omits the matched stock color draws for one recording frame. Use `summarize.py CASE` with the private virtual environment to report the observer or removal-control counts. Use a fresh case name each time so the original copied fixture and earlier results remain available.

The build writes generated code, generated shaders, decoded mesh data, binaries and capture results under `private/`. The runner uses synchronous, serial replay and disables the older visibility grouping and shader overrides.

## Observed desktop results

| Frame 1380 recording, frame 1381 replay | Native compact | Forced fallback |
| --- | ---: | ---: |
| Verified guest attempts | 4,360 | 4,360 |
| Physically recorded stock calls at the site | 4,002 | 4,002 |
| Physically recorded native markers | 1 | 1 |
| Physical commands saved | 715 | 715 |
| Stock draws executed at the site | 4,002 | 4,360 |
| Owned draws executed | 1 | 0 |

The compact native run ended 18 lists and accounted for 21,772 logical commands and 21,057 physical commands. The fallback run accounted for 21,654 logical commands and 20,939 physical commands. Both runs reported zero records into unknown command buffers. Fallback replay preserved the order, child handle, child fingerprint and texture epoch for all 358 compacted calls.

The native draw used the active 1280×720 RGBA16F and D32 render attachments, with depth testing and no depth writes. The internal before-and-after comparison found 490,171 changed pixels, all matching the magenta diagnostic color. Every change fell within two pixels of the independently projected owned geometry. The verifier measures coverage and replay behavior. Stock lighting, visual parity and performance are separate milestones.

## Selector-2 depth experiment

The same 358 `FldUnit/Base_0` node keys occur in selectors 2 and 0. Selector 2 runs earlier in the same parent recording and draws each node with six indices as a single instance. Its observed attachments are 1280×720 NVN format 63 color and format 52 depth. Its bound state enables depth tests and depth writes. The observed vertex program is `f6b2598606445ade` and the fragment program is `9defa7b050d05f3b`, which emits constant white. The separate 1536×1536 selector-9 shadow run includes all 358 of these nodes.

The stock observation confirmed `VK_COMPARE_OP_LESS`, depth writes, a zero color write mask, no stencil or depth bias, and full viewport and scissor on single-sample 1280×720 RGBA16F and D32 attachments. All 486,253 measured depth changes moved toward the camera. The stock depth mask extended outside the independently projected owned geometry by 2,626 pixels at the two-pixel tolerance, all within the first 114 image rows.

The optional selector-2 native marker requires the measured compare, format, color mask, raster state and attachment scope. Its native draw writes D32 while leaving the color attachment untouched. Stock selector 0 and selector 9 remain active. The comparison reports each depth mask, their overlap and ULP differences on pixels with matching prior depths. A forced fallback can exercise the original selector-2 calls.

```powershell
py tools/native_scene/terrain_bypass/run.py stock-depth --observe-selector2-depth
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_depth.py private/native-terrain-bypass/repro/runs/stock-depth
py tools/native_scene/terrain_bypass/run.py native-depth --hybrid-compact-depth --hybrid-snapshots
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_depth.py private/native-terrain-bypass/repro/runs/native-depth --native --compare-stock private/native-terrain-bypass/repro/runs/stock-depth
py tools/native_scene/terrain_bypass/run.py fallback-depth --hybrid-compact-depth --force-hybrid-fallback
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify.py private/native-terrain-bypass/repro/runs/fallback-depth --expect-fallback
```

The initial flat native depth test reduced physical commands by 715 and submitted one native draw of 358 instances. It changed 502,579 D32 pixels. Against the stock run, 480,527 changed pixels overlapped, 5,726 were stock-only, and 22,052 were native-only. Among the overlapping pixels with identical prior depths, the median error was 117 ULP and the 95th percentile was 1,156 ULP. The depth option remains experimental.

## Authored terrain deformation

The stock selector-2 vertex program deforms each world-space point before applying view and projection. The equivalent geometric expression uses the authored wave and drum inputs.

```text
p = model × local
W(t) = cos(t)^2 × cos(3t) × cos(5t)
x′ = p.x + 0.5 × waveXAmplitude × W(p.z × waveZFrequency)
z0 = p.z + 0.5 × waveZAmplitude × W(p.x × waveXFrequency)
t = (z0 + DrumOffset) × DrumAngle × (π / 180) / 160
R = RadiusBase / DrumAngle
h = p.y + R
y′ = p.y + DrumIntensity × (h × cos(t) − R − p.y)
z′ = z0 + DrumIntensity × (h × sin(t) − z0)
```

The 1380 source trace matched all three DrumMgr fields to the separate stock uniform reference. It also identified the pre-encoding terrain view at guest caller `0x7a8830`, which matched all 12 stock view components. The older follow-camera hook at `0x374b944` matched ten components. The authored projection at `0x3883ab0` and the first scene-producer model transform matched the corresponding stock matrices exactly.

The scene owner stores `DrumOffset` at `+0x38`, `DrumIntensity` at `+0x3c`, and `DrumAngle` at `+0x40`. The fixed scene radius basis in this build is `9167.32421875`. Kind 51 carries that source observation. FieldUnitModelMgr copies `mFieldWaveParam` from parameter object `+0x2d8` into the graphics scene at `+0x504` through guest site `0x1468b04`. The local `Pack/StaticParam.pack` member `Param/Gfx/FieldUnitModelMgr.byml` supplies the typed four-float vector at group `868b1ac9` and field `8ddcb568`. Kind 50 subtype 0 combines the live vector that matches this configuration with the same-frame DrumMgr fields. Subtype 1 derives the same payload from an existing kind 51 observation and the packaged BYML for offline rendering. Both subtypes carry the four wave floats followed by angle, offset, intensity and radius basis. The stock replay trace serves as a separate comparison.

```powershell
py tools/native_scene/terrain_bypass/run.py drum-source --observe-selector2-depth --trace-authored-world
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_world.py private/native-terrain-bypass/repro/runs/drum-source --require-live
py tools/native_scene/terrain_bypass/run.py drum-native --hybrid-compact-depth-drum --hybrid-snapshots
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_depth.py private/native-terrain-bypass/repro/runs/drum-native --native --compare-stock private/native-terrain-bypass/repro/runs/drum-source
```

Use `authored_config.py SOURCE OUTPUT` to derive a private complete capture from an earlier partial stock capture. Pass its output as `--stock-authored-capture PATH` when comparing against that earlier run. The live depth variant requires consistent same-frame source values and uses the existing stock fallback whenever the scene, camera, pipeline or attachment guards fail. A diagnostic with incomplete wave provenance restored all 358 compacted stock calls in their original order with the same handles, fingerprints and epochs.

The corrected field-wave run recorded one marker for 358 binds and calls, saved 715 physical commands, and issued one native draw. It replayed 4,002 other stock leaves and reported zero unknown command buffers. All 492,483 native D32 mutations moved closer and fell within two pixels of the independently projected owned geometry. On the 491,612 changed pixels with identical incoming D32 in the stock and native runs, the median final-depth difference was 1 ULP, the 95th and 99th percentiles were 2 ULP, and the maximum was 4 ULP. Pixels that changed on only one run had different incoming depth.

## Upstream selector-2 diagnostic

The recorder-only compaction still enters the game's uniform and CallCommands HLE handlers for every member. The upstream option starts at guest site `0x146b324`, after the visibility decision and uniform address calculation. It checks the uniform wrapper and thunk, the single bank-1 bind, the enabled call entry, the matching command buffer and the CallCommands thunk. The observation run predicted all 358 bind addresses and child handles exactly. Each stock call replayed once, and the physical call positions advanced by two throughout the span.

```powershell
py tools/native_scene/terrain_bypass/run.py upstream-observe --observe-selector2-depth --trace-upstream
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_upstream.py private/native-terrain-bypass/repro/runs/upstream-observe
py tools/native_scene/terrain_bypass/run.py upstream-native --hybrid-compact-depth-drum --upstream-depth --hybrid-snapshots
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_upstream.py private/native-terrain-bypass/repro/runs/upstream-native --action
py tools/native_scene/terrain_bypass/run.py upstream-fallback --hybrid-compact-depth-drum --upstream-depth --force-hybrid-fallback
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_upstream.py private/native-terrain-bypass/repro/runs/upstream-fallback --action --forced-fallback
```

The action takes one recorder lock per accepted pair and preserves the logical command and guest memory counts. The compact marker keeps the child reference, the ordered guest uniform addresses and the native transforms. If a recording guard fails, the original two calls run. If native replay is unavailable, the marker replays the original uniform and child call for every member. The native branch restores the last uniform binding before surrounding work resumes. The diagnostic retains the guest visibility traversal, uniform address calculation, command memory accounting and all unowned passes.

| Recording frame 1380, replay frame 1381 | Stock preflight | Upstream native | Upstream forced fallback |
| --- | ---: | ---: | ---: |
| Target uniform HLE entries | 358 | 0 | 0 |
| Target CallCommands HLE entries | 358 | 0 | 0 |
| Physical commands saved | 0 | 715 | 715 |
| Original target uniform addresses applied during replay | 358 | 1 | 358 |
| Stock leaves executed at the site | 4,360 | 4,002 | 4,360 |
| Native draw calls | 0 | 1 | 0 |

Forced fallback verified the 358 uniform addresses, child handles, fingerprints, epochs and original replay order. The upstream native draw changed 498,146 depth pixels, all closer and within two pixels of the owned geometry. Among the 497,861 shared changed pixels with identical incoming depth, final depth differed by 1 ULP at the median, 2 ULP at the 95th percentile and 4 ULP at the maximum. The diagnostic establishes the call-count and depth results for one terrain span on the copied local fixture.

## Additional same-program terrain spans

The stock preflight contains 692 selector-2 leaves using the measured native depth program. Their preceding typed producer identities, index formats and counts, and archive-relative GPU index addresses resolve to 24 local BFRES mesh sections. The stock command positions place them in 24 contiguous spans. Each span starts and ends at its own physical indices, so a future multi-mesh diagnostic can preserve interleaved stock state and draw commands.

The seven largest spans cover 641 stock leaves. They include `Base_0`, three `Cliff5B_0` sections, two `River5B_0` sections, and `River8A_0`. The archived stock-address audit derives one common index pool base across the matching sections of each BFRES archive. An additional observer captures actual index-pool offsets and index bytes at the pre-encoding instruction, along with the original vertex-bank model matrix for comparison against the typed worker transform.

```powershell
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_shape_joins.py private/native-terrain-bypass/repro/runs/upstream-observe
py tools/native_scene/terrain_bypass/run.py upstream-shapes --observe-selector2-depth --trace-upstream-shapes
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_shape_joins.py private/native-terrain-bypass/repro/runs/upstream-shapes --require-live
```

The observer verified all 692 index byte digests and bank-1 matrices against the local BFRES streams and typed worker transforms. All eight upstream guards matched for every leaf. The separate catalog option prepares the seven large spans for native execution, with each mesh independently checked and grouped in stock order. Its fallback replays the original addresses and handles at each marker. The base upstream flag continues to target the original `Base_0` span.

```powershell
$runs = 'private/native-terrain-bypass/repro/runs'
$stock = "$runs/upstream-shapes/selector2-shape-joins.json"
py tools/native_scene/terrain_bypass/run.py catalog-native --hybrid-compact-depth-drum --upstream-depth-catalog --hybrid-snapshots
py tools/native_scene/terrain_bypass/run.py catalog-fallback --hybrid-compact-depth-drum --upstream-depth-catalog --hybrid-snapshots --force-hybrid-fallback
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_catalog.py "$runs/catalog-fallback" $stock --forced-fallback
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_catalog.py "$runs/catalog-native" $stock --compare-fallback "$runs/catalog-fallback"
```

The seven-span local run bypassed 641 vertex-uniform HLE entries and 641 CallCommands HLE entries. It saved 1,275 physical commands and issued seven native depth draws, leaving 3,719 stock leaves. The corresponding forced run restored all 641 ordered vertex uniforms and executed all 4,360 stock leaves. Every native D32 mutation moved closer and stayed within two pixels of the independently projected mesh. Five additional meshes changed depth on this view. `River8A_0` issued its draw and left D32 unchanged in both runs.

For shared changed pixels with identical incoming D32, all six depth-writing meshes were within 2 ULP at the 95th percentile. The maximum difference was 4 ULP for `Base_0` and 3 ULP for each additional mesh. Two `Cliff5B_0/GrassB__mGrass` edge pixels changed only in the native run despite identical incoming depth. The forced-fallback readbacks include spans that begin with the Vulkan render pass closed.

## Selector-2 program and routing audit

The held stock frame contains 1,180 selector-2 leaves. All resolve to one indexed triangle-list draw each and match 45 owned BFRES index ranges in 45 ordered spans. The seven-span catalog covers 641 of the 692 leaves from its tested depth program. The other 51 leaves using that program occupy 17 smaller spans and already have the live mesh and model-transform evidence.

| Vertex program | Leaves | Native input needed |
| --- | ---: | --- |
| `f6b2598606445ade` | 692 | Owned position and index streams, worker model transform, and the authored field deformation |
| `1bbd342f99fc7672` | 316 | Three grass meshes in spans of 108, 108, and 100. The vertex program consumes authored grass wave parameters, a live phase and height-range values, and the BFRES `_c0` alpha weight |
| `1b5e027f5ea24321` | 115 | Cliff, river and fall grass sections with the field deformation, two grass waves, and `_c0` alpha weighting |
| `a5b5b3c45a61444c` | 37 | Sand grass with two authored height-range values and Drum deformation |
| `a7c27976f24f655b` | 16 | Tree and structure grass sections with grass-wave inputs and `_c0` alpha weighting |
| `e23fd31920e429b0` | 4 | Waterfall sections with a different fragment program that discards using vertex alpha and the two material alpha fields |

The first five programs share the constant-white fragment stage. Stock bank-5 observations associate them with the `Model(ZPrePass)` or `Model(ZPrePass/Selectable)` route through `0x3937d38` and the selected item router at `0x38f5b30`. The waterfall route is separate. The layer and item wrappers also update the view and execution flags, schedule queries or conditional state, and can emit a barrier. Preserving those callbacks and their effects keeps this experiment scoped to field draw emission.

`0x146b260` follows the accepted field node’s possible material tracker update and material-bind callback. The following ring alignment getters resolve to `0x380e150`, which returns 256 for the pinned vtable. In the held stock frame the passive observation matched 716 predicted addresses to the actual 192-byte bank-1 binds, with 358 each in selectors 0 and 2. The upstream action validated in the catalog remains at `0x146b324`.

```powershell
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_shape_joins.py private/native-terrain-bypass/repro/runs/drum-source --all-depth-programs
py tools/native_scene/terrain_bypass/run.py early-field --observe-selector2-depth --trace-early-draw
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/verify_early_draw.py private/native-terrain-bypass/repro/runs/early-field
```

## Native presentation color cut

Compose this diagnostic over the private native presentation build that prepares a native image before stock replay and publishes both its source and replay frame IDs. The compositor retains the typed terrain producers and camera hooks. It adds a compact fallback marker for the verified `Base_0` selector-0 color calls. The marker keeps every original uniform address and the child command-list reference.

An exact source-frame match and a prepared native image for the current replay frame are required before the marker can omit stock color draws. The active program, draw-only child, full-size color and D32 attachments, and test-only stock depth state must also match. A skipped span applies the final original bank-1 uniform. The controls force full stock replay while retaining native presentation, or defer native image preparation until present to exercise automatic fallback. The enclosing pass, depth writes, material callbacks, and submit and synchronization work continue through the stock execution path.

```powershell
$base = 'private/native-terrain-capture/native-present/aligned-overlay'
$composed = 'private/native-terrain-capture/native-present/trim-repro-overlay'
$player = 'private/native-terrain-capture/native-present/trim-repro-player/native-present-trim.exe'
$dll = 'private/native-terrain-proof/handoff-build/Release/native_scene_live.dll'
$renderer = 'private/native-terrain-proof/handoff-build/Release/native_scene_renderer.exe'
$assets = 'private/native-terrain-capture/live-terrain-catalog/terrain.nxs'
$case = 'private/native-terrain-capture/native-present/walking-trim-repro'
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/present_overlay.py --presentation-overlay $base --output $composed
py tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$composed/mapping.json" --output $player
private/venv/Scripts/python.exe tools/native_scene/terrain_bypass/run_present_trim.py --player $player --case $case --dll $dll --renderer $renderer --assets $assets --mode trim
```

Use a fresh case with `--mode forced-stock` or `--mode late` for each control. `verify_present_trim.py CASE --mode MODE` checks the prepared source and replay frame IDs, original ordering and child identity, vertex bank restoration and the measured stock depth leaves across the three-frame window.

The local copied-save walk at source frames 1379–1381 selected 366, 365, and 366 color leaves across replay frames 1380–1382. The active cut omitted all 1,097 stock draws. The original bind and call HLEs were bypassed for each selected pair. Six physical markers replaced the 2,194 bind and call records, saving 2,188 records in the selected scope. The trace retained 1,193 stock selector-2 depth leaves on each replay frame. The native window source for frame 1380 matched the independent 1280×720 render byte for byte (`9a2dba55b9de2db3d3f1af70e44e1458a23c127881ff5dd3ec771aa391e0d285`).

The forced-stock and late controls restored all 1,097 color leaves in their original order with the recorded bank addresses, child handles, fingerprints and epochs. Forced-stock supplied the prepared native image to the window, and late supplied the same native frame after stock replay. The reports are in `private/native-terrain-capture/native-present/walking-trim-complete`, `walking-forced-stock-complete` and `walking-late-complete`.

### Additional color shapes

Run `verify_color_shapes.py CASE` against a forced-stock capture to resolve the remaining shapes that use the same main-color program and test-only depth state. The three local frames contain 173, 175 and 175 additional leaves. The current native live catalog includes 171, 173 and 173 of those leaves across ten `mGrass` shapes. It excludes two `FldUnitFall` grass leaves on each frame.

`run_present_trim.py --mode forced-stock --shape-preflight` also records candidate index bytes, pool offset, matrix and actual HLE bindings. `verify_color_shapes.py CASE --require-live` requires each catalog candidate to match that live evidence. The preflight option leaves color replay in stock mode.

Pass the verified case as `--color-witness CASE` to both `present_overlay.py` and `run_present_trim.py` to exercise the ten catalog shapes alongside `Base_0`. The generator rebuilds the witness checks and binds those signatures to the native asset catalog fingerprint. The recorder checks the source model, resource name, matrix and index bytes. Replay checks the retained draw and live index bytes against the same signature. The two fall shapes stay on the stock path.

The widened active run omitted 537, 538 and 539 color leaves. Thirty-six physical markers replaced 3,228 bind and call records, saving 3,192 physical records in the selected scope. The forced-stock control restored all 1,614 original draw leaves and bank addresses in order. Both paths replayed the 1,193 measured selector-2 leaves and the two remaining fall shapes per frame. The center native source retained the same independent image digest. The reports are in `private/native-terrain-capture/native-present/wide-walking-trim` and `wide-walking-forced-stock`.

### Raw-free window

Compose over a presentation overlay carrying `live_window.h`. `run_present_trim.py --live-only --frames 121` uses the producer's source range and records one trim summary per replay frame. The test accepts `--resident` with the composed native resident assets. Add the certified `--color-witness` to the overlay generator and runner for the wider color scope. `verify_present_trim.py CASE --frames 121` checks exact readiness, marker counts and replay outcomes without a raw capture or image readback.

The local active and forced-stock cases used the native terrain, resident, river and oak catalog from source frames 1378–1498. Both produced all 121 expected window presents. The recorder used 242 markers and bypassed the original bind and call HLEs for 45,342 pairs in each case. This saved 90,442 physical records in the selected scope. Active omitted all 45,342 stock color draws. Forced-stock routed all 45,342 to fallback. The bounded raw control separately verified the fallback addresses, child identity and actual replay. The long-run reports are in `private/native-island-live/trim-121-trim` and `trim-121-forced-stock`.

The widened raw-free pair covered `Base_0` and all ten certified grass shapes during the same 121 source frames. Active omitted 62,661 color draws and forced-stock executed the same 62,661 original draws. Each case used 1,114 markers and saved 124,208 physical records in the selected scope. The reports are in `private/native-island-live/wide-trim-121-trim` and `wide-trim-121-forced-stock`. Pass `--frame 1378 --frames 121 --color-witness CASE` to reproduce that verification.

The full resident, river, oak, grass atlas and shoreline profile completed four 301-frame runs with `--background --measure-prepare`. The active runs omitted 167,978 and 167,877 color draws. The forced runs executed 167,858 and 168,220 stock draws. Every image was ready before replay, including eight images prepared synchronously in the last active run. Active p95 frame intervals were 41.05 and 41.31 ms. The forced runs measured 38.72 and 40.01 ms. Mean cadence stayed near 30 FPS in all four runs. The combined report is `private/native-island-background/wide-301-abba-summary.json`.

### Held color and D32 composition

Compose a presenter that publishes prepared projection and Drum values with `--depth-proof`. Run the held fixture with `--walk-before 0 --depth-proof` and either trim or forced-stock. This option uses the exact same prepared source for the native color image and all seven guarded depth spans. It retains each held span's verified instance count. `verify_present_depth.py CASE --compare-fallback STOCK_CASE` compares D32 readbacks and checks the independently reconstructed camera, Drum values and source geometry. Add `--allow-guarded-fallback` to verify the actual stock replay in a mixed capture.

The initial composed capture verified six native D32 draws covering 593 instances and 48 actual stock fallback draws. The seventh span encountered a render-pass closure after the preceding D32 readback and used its stock fallback. The paired native window images and independent renderer matched byte for byte. Shared changed depth pixels differed by at most 4 ULP, with two additional GrassB edge pixels. The forced control replayed all 641 depth leaves. These captures are in `private/native-island-live/held-depth-trim` and `held-depth-forced-stock`.

The follow-up restored the render pass after the diagnostic readback and again matched the independent image. The seventh marker reached replay with four of its required 48 members because the guest entered a new host frame before the pass finished recording. The exact-count guard preserved stock replay for that span. The follow-up capture is in `private/native-island-live/held-depth-restored-active`.

`present_overlay.py --pin-pass-source` selects the source from the actual `FramePublication` entry. The corresponding producer records use the typed enrollment's source while holding its producer gate. The overlay retains three adjacent sets of producer identities, so a host-frame rollover preserves the active pass and entity IDs while a missing or expired source still uses the stock path. `pass_source_test.cpp` exercises the rollover with the same entity key in two sources and checks that an expired producer cannot overwrite a newer one. `verify_pass_spill.py CASE` requires an observed rollover and matches the original source, pass and entity through the sealed marker to its replay.

The pinned held run replaced all 641 selected selector-2 leaves with seven native D32 draws and omitted 530 color leaves on each of three replay frames. The center image matched its independent reconstruction. Against the saved forced control, shared changed depth pixels differed by at most 2 ULP at p95 and 4 ULP at maximum, with two additional GrassB edge pixels. The run contained no observed host-frame rollover. Its rollover behavior is covered by the deterministic test. The report is `private/native-island-live/held-depth-pinned-active/present-depth.json`.
