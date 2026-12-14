# World AO ground height pass

The ACNH 3.0.3 outdoor World AO pass uses the `FldUnit/Base_0` ground quad in its 386 × 386 height surface. Three walking capture frames contained 844 field selector-12 accepts, 708 unique nodes, and 580 Base_0 placements per frame. A separate orbit contained 814 accepts, 681 nodes, and 557 Base_0 placements. The walking witness independently joined all 580 Base_0 placements in each of two adjacent frames to the stock six-index U16 draws by model matrix multiset and the authored index fingerprint `76654a029af52d66`. A shader-and-index-count filter admitted 47 additional draws per frame, so the proof also verifies archive, model, index bytes, and instance transforms.

## Inputs and consumers

- The verifier joins the pre-encoding placement at `main+0x146aa8c` to selector-12 accepts at `main+0x146b1e0`. It reads `Base_0__mGrass[0]` positions and indices from the `FldUnit` BFRES. The witness compares the owned placement transforms and index fingerprint against the stock shader pair `395365e711e54f6f` and `4bd11c4581afa25c`.
- The World AO author at `main+0x1571a70` supplies the view and projection from context offsets `0x6db0` and `0x6e70`. The same callback reads the outdoor scene Wave at `+0x504` and Drum manager fields at `+0x38`–`+0x40`. Both frames matched the stock view, projection, Wave, and linear Drum shader inputs bit for bit. The standalone vertex shader applies Wave and the AO-specific Z shift `offset * weight`. The fragment shader writes red as `worldY - heightDatum - 0.1`, with the pinned outdoor configuration supplying zero for `heightDatum` through `Param/Gfx/Stage/WorldAo_0.byml`. The stock uniform had the same value in both frames.
- The recorded state is RGBA16F and D32, a red-only color mask, depth test and writes with LEQUAL, and CCW backface culling. The Vulkan proof reproduces that state for a cleared pair of isolated attachments.
- The stock graphics graph shows the raw RGBA16F height surface feeding Gaussian shaders `39544c79f3e81789` and `697445f325dae0bb`. The second filter writes back to the main AO surface. The blurred image is read by the outdoor main-color ground program `20bd0cfd20c2db06` at fragment binding `0x85` and by compute programs `4555c303bfd60e49`, `820513a8451a6cdd`, and `ad3e6991ec2728b6` at binding 4. This can affect both visible shading and feedback. See `private/native-render-feedback/graphics-graph/walking/stdout.log`.

## Reproduce locally

The witness uses the existing 3.0.3 staged camera build and a copied save. Reserve a local desktop slot for the capture and the offscreen Vulkan check. The overlay verifies the original game and runtime source before adding read-only observers. Paths below assume the private files named in the [reference capture setup](../reference_capture/README.md).

```powershell
py -m tools.native_scene.world_ao.overlay --output private/native-world-ao/witness-overlay
py private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping private/native-world-ao/witness-overlay/mapping.json --output private/native-world-ao/witness-player/world-ao.exe
py -m tools.native_scene.reference_capture.run --player private/native-world-ao/witness-player/world-ao.exe --case private/native-world-ao/walking-witness --walk-before 16

cmake -S tools/native_scene/world_ao -B private/native-world-ao/vulkan-build
cmake --build private/native-world-ao/vulkan-build --config Release

$fixture = 'private/native-world-ao/walking-candidate'
py -m tools.native_scene.world_ao.verify private/native-world-ao/walking-witness/scene.raw private/native-world-ao/walking-witness/romfs $fixture --frame 1380
private/native-world-ao/vulkan-build/Release/native_world_ao.exe $fixture
py -m tools.native_scene.world_ao.compare $fixture
```

Repeat with `--frame 1379` and a new fixture folder to check the previous frame. The fixture writer creates binary renderer inputs and an independent NumPy reference. The Vulkan executable submits one indexed instanced draw, reads both attachments after a fence, and writes its result into the fixture folder. The comparison requires exact shared-coverage red values and preservation of the other color channels. It allows raster edge disagreements within one pixel and up to eight D32 ULPs on shared coverage.

| Source frame | Covered pixels, CPU and Vulkan | Coverage disagreements | Shared red disagreements | D32 p99 / max ULP |
| --- | ---: | ---: | ---: | ---: |
| 1379 | 136,627 | 2, both on a raster edge | 0 | 2 / 5 |
| 1380 | 136,623 | 0 | 0 | 2 / 5 |

Before replacing any stock draws, compare the native Base_0 draw composed with the remaining stock AO geometry against the captured raw AO attachment and the post-filter image. Keep the attachment and depth ordering in that proof, and verify the dependent compute outputs. The isolated result covers the 580 independently identified Base_0 placements and their raster behavior against the CPU reference.

## Ordered substitution inside the stock pass

The optional splice uses typed Base_0 placements and authored camera/material data. At each admitted stock draw, it checks the shader pair, index fingerprint, current attachments, raster state, uniforms, and next selector placement. The native pipeline then issues one indexed draw on the current command buffer. It preserves the order of the remaining stock draws and invalidates the runtime's binding cache before those draws resume. A failed guard keeps the affected draw on the stock path. The guest still records the full command lists in this proof.

The stock and native cases both take RGBA16F and D32 snapshots as Gaussian A consumes the raw surface. They take another RGBA16F snapshot after Gaussian B writes back to that same image. The graph remains wired to the existing stock consumers. Both cases disable stock draw merging and visible-call compaction so the one-for-one order is directly observable.

```powershell
py -m tools.native_scene.world_ao.overlay --output private/native-world-ao/splice-overlay --splice-romfs private/game/romfs
py private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping private/native-world-ao/splice-overlay/mapping.json --output private/native-world-ao/splice-player/world-ao.exe

$player = 'private/native-world-ao/splice-player/world-ao.exe'
py -m tools.native_scene.world_ao.run_splice --mode stock --player $player --case private/native-world-ao/splice-stock
py -m tools.native_scene.world_ao.run_splice --mode native --player $player --case private/native-world-ao/splice-native
py -m tools.native_scene.world_ao.verify_splice private/native-world-ao/splice-stock private/native-world-ao/splice-native
py -m tools.native_scene.world_ao.verify_lists private/native-world-ao/splice-stock
```

The verifier checks that the game-owned inputs match across cases and reports pixel and channel differences for the AO attachments and the presented frame. `--mode fallback` exercises the same capture with an explicit stock override. The command-list witness records original physical list ordinals for the stock case. Its report checks whether the verified AO placements share one parent interval and whether each child call follows a model bind, which are prerequisites for skipping the span as one batch.

In the walking witness, 179 indexed draws wrote the same AO pair before Base_0. All 580 Base_0 draws came from one parent interval, ordinals 480–1639, alternating a vertex bank-1 size-192 bind and a call to the same one-command draw list. The after-span images agreed exactly in red and depth on 119,116 jointly visible Base_0 pixels. Full attachment variation appeared in the repeated stock control too. The after-span D32 differences were 4,749 pixels for native versus stock and 4,743 for stock versus stock. Every changed pixel had a nearer depth than Base_0 in at least one of the cases. The three game-owned input multisets and ordered camera and material data matched.

## Instanced draw

`--mode batch` preflights each bind/child pair in the original ordinal interval against the complete typed, ordered Base_0 roster. It uses the first child's ordinary attachment setup and issues one native instanced draw. The parent advances through the span only after the issue succeeds and applies the final stock model bind before resuming outside the span. On a preflight or setup failure the original bind/child route continues.

For the paired instancing check, run the same player with `--mode fallback` and `--mode batch` into fresh cases. Both produce before-span and after-span attachments. Run `verify_splice <fallback-case> <batch-case> --batch` to check the exact red and preserved channels and bound D32 error where the independent CPU ground has an unambiguous depth result. Full-frame attachment and presentation differences remain in the report.

The walking batch committed 580 placements in one indexed draw. The runtime saw 41 calls matching the coarse shader/index fingerprint, including the first call used to start the batch and 40 retained neighbors. The native transition matched the CPU ground red exactly at 116,723 unambiguous winning pixels, preserved color and depth at 28,557 retained pixels, and kept all other color channels. The maximum D32 error at a winning pixel was 5 ULP in both stock and native. Cross-run red and depth were bit-identical at 119,148 jointly visible Base_0 pixels. The inherited D32 surface already differed at 4,654 pixels before Base_0.

The Vulkan issue count drops by 579 in the batch. The experimental player still records all source commands and reads each original model binding for preflight. The captured results are under `private/native-world-ao/batch-native/world-ao-comparison.json`.

## Direct recording

`--mode record` admits the verified selector-12 model bind and child call at the pinned guest forwarder, before either HLE recording call. It appends their live uniform address and original child handle to one stamped marker per contiguous run. Each member contributes two commands to the original logical count. Any intervening command, boundary, frame, or child incarnation starts a separate span.

The marker keeps the original address and handle order for a stock fallback. Native replay additionally requires the exact source frame, child incarnation and contents, complete accepted roster, current model bytes, and original Vulkan render state. The guest's cached single-command indexed child remains available for fallback. `--mode batch` still exercises the replay-only version.

Run the same linked player with `--mode record-fallback` and `--mode record` in fresh cases, then use `verify_splice <record-fallback-case> <record-case> --recorded`. The verifier checks the original selector order and command accounting, the forced replay expansion and the native commit, and each result's before-to-after attachment transition.

At replay frame 1381, both runs bypassed 580 uniform-bind and 580 child-call forwards. The active parent recorded 19,559 physical commands for 20,718 logical commands. The 1,160-operation ground span occupied one marker, and the GPU drew 580 instances in one indexed draw. The forced fallback expanded all 580 saved bind/call pairs in order. The active output matched the independent attachment transition at 116,744 winning and 28,536 retained pixels, with exact red, retained depth and other color channels and a maximum D32 difference of 5 ULP at winning pixels. The full images differed across runs, with 4,759 D32 differences already present before Base_0. See `private/native-world-ao/record-native/world-ao-comparison.json`.

## Gaussian ping-pong

The 386 × 386 World AO path uses `agl_common.sharcb/image_filter_gaussian/v023` with vertex shader `b3a02f03c8874768` and fragment shader `39544c79f3e81789` for the horizontal pass. It writes RGB to the RGBA16F scratch using mask `0x7`. Variant `v021`, with `de184a02baa035c2` and `697445f325dae0bb`, samples the scratch vertically and writes GB back into the original image using mask `0x6`. Both draws disable blending and depth testing. The final original image retains the exact red height and alpha. Its G and B channels contain the same filtered height. See `private/freecamera/perf-test/distant-high-baseline.log` around draws 80066663–80066664 and the attachment graph linked earlier.

The shader archive embeds the same offsets and coefficients in both variants. The vertex offsets are 1.3846000433 and 3.2307701111 texels. The fragment weights are 0.3162162304 for each near tap, 0.2270270288 for the center, and 0.0702702701 for each far tap. The accumulation starts with the negative near tap and then uses fused multiply-adds for the negative far tap, center, positive near tap and positive far tap. The stock vertex uniform contains the reciprocal source dimension for the sampled axis.

`gaussian.py` uses the verified coefficients and a CPU model of clamp-to-edge linear sampling with nearest eight-bit subtexel fractions, half-precision samples, and a toward-zero half conversion after each pass. Across four captured inputs this reproduces 148,106–148,158 of 148,996 G and B values exactly in each case. Each comparison has zero p99 absolute error and a maximum absolute error of 0.046875. R and A match bit for bit. The remaining differences leave the exact hardware interpolation and conversion arithmetic open.

`gaussian.vert` and `gaussian.frag` are Vulkan shader candidates. Use a triangle list with U16 indices `0, 2, 1, 1, 2, 3`, viewport `(0, h, w, -h)`, a linearly filtered clamp-to-edge RGBA16F source, and push constants with the inverse dimensions and the axis index. Use RGB writes for axis 0 and GB writes for axis 1. The shader emits an explicitly rounded half-representable value before the attachment store.

The optional stock witness records the resolved min/mag/wrap and texture view for each draw, the exact vertex constants and uniform rows, and the horizontal RGBA16F scratch. A single copied-save case can test each axis against its actual input. The default path renders both stock filters.

```powershell
py -m tools.native_scene.world_ao.run_splice --mode stock --gaussian-witness --player private/native-world-ao/batch-player/world-ao.exe --case private/native-world-ao/gaussian-witness
py -m tools.native_scene.world_ao.gaussian private/native-world-ao/gaussian-witness --intermediate
```

The walking witness captured min/mag `5/1` in NVN on both stages, which gives linear minification, magnification, and mip filtering. All axes used edge wrap `7`. There was one mip and one layer, min/max LOD and bias were zero, anisotropy was one, and comparison was disabled. The horizontal descriptor view was `RRRA` (`0x05020202`) and the vertical scratch view was identity `RGBA`. The viewport was `(0, 386, 386, -386)` and the scissor covered the full image. The CPU model differed at 200 RGB texels after the horizontal pass and at 635 GB texels in the vertical pass when seeded from the actual stock scratch. Both had a 0.046875 maximum absolute error and zero p99 error. The differences occurred in nonconstant filter neighborhoods. See `private/native-world-ao/gaussian-witness/gaussian-comparison.json`.

The optional native path draws each Gaussian inside its original attachment pass. It validates the exact AGL shader pair, quad index bytes, kernel and viewport data, sampler and source view, image identities, and write state before substituting. The native shader reads the original red channel and replicates it into the selected output channels. If a guard or GPU setup fails, the runtime issues the original stock draw. `--force-gaussian-stock` exercises that branch with valid inputs.

`--gaussian-oracle` runs both shaders on the same source and destination in each stage. It snapshots the stock result, fills the affected channels with a sentinel using the runtime's fullscreen masked clear, and draws the native shader. Both filters sample a different image from the destination and use disabled blending. Matching the stock snapshot after the sentinel verifies both coverage and values without variation from the inherited terrain image. `--native-gaussian` issues a single native draw per admitted stage. Both modes retain the existing terrain mode selection.

```powershell
py -m tools.native_scene.world_ao.run_splice --mode stock --gaussian-oracle --player private/native-world-ao/batch-player/world-ao.exe --case private/native-world-ao/gaussian-oracle
py -m tools.native_scene.world_ao.gaussian private/native-world-ao/gaussian-oracle --oracle
```

The sentinel oracle at replay frame 1381 matched all four RGBA16F channels at all 148,996 texels in both stages. Each stage reported the independent masked clear and the native draw. The raw stock/native attachment files had identical SHA-256 hashes per stage. The separately forced fallback admitted both draws and issued both stock shaders. See `private/native-world-ao/gaussian-primed/gaussian-comparison.json` and `private/native-world-ao/gaussian-fallback/gaussian-comparison.json`.
