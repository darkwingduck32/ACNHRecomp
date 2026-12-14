# Bloom suffix coverage

The six-frame walking feedback trace identifies one RGB scene bloom destination and four temporary images with base extents 160 × 90, 80 × 45, 40 × 22, and 20 × 11. The 320 × 180 primary RGBA16F image uses mip levels 0 through 4. The scope begins with `bloom_mask` writing level zero. Four Gaussian pairs write scratch and return to different mips of the primary. Composition reads from the primary and writes back to it.

| Operation | Stock fragment |
| --- | --- |
| Bloom mask | `874c2cc5e3170326` |
| Gaussian horizontal | `39544c79f3e81789` |
| Gaussian vertical | `697445f325dae0bb` |
| Bloom composition | `3aaaab7dd9c39077` |
| Tonemapping | `64ae17e74cc3b846` |

Each frame opened 16 color passes on these five images. The Gaussian fragment hashes also occur on earlier images outside this chain. The report requires the directed image edges to select this instance of the operation. It counts render pass begins and distinct descriptors from the feedback capture. It has no per-draw count or GPU duration for the suffix.

The sole observed graphics consumer outside those five images was the tonemapping draw. It reads the composed bloom image and the main 1280 × 720 scene color, then writes the color image consumed by the terminal window copy. All six frames had no observed bloom-image input before its first current-frame output, and no bound bloom-image compute sample.

The five Vulkan images share guest storage intervals with other images. Nine overlapping pairs involve the bloom and scratch images, the earlier 1536 × 1536 D16 shadow attachment, and the source color image for the bloom mask. The one observed read of an external alias after the bloom scope opens is the bloom-mask read from that source image. A future omission must qualify the exact attachment views and storage lifetimes together with the owning phase. The observed graphics and compute graph on this save supplies the candidate boundaries. Other transfer and presentation modes need their own evidence.

```powershell
private/venv/Scripts/python.exe -m tools.native_scene.terminal_cut.bloom_graph private/native-render-feedback/graphics-graph/walking/stdout.log
```

## First operator

The earliest isolated operator is AGL `agl_technique_pfx.sharcb/bloom_mask/v001` from the owned game archive. Stock vertex `68690cfc323f4f76` reads XY position at location 0 and UV at location 1. It doubles XY into clip space, writes Z=0 and W=1, and forwards UV. Stock fragment `874c2cc5e3170326` samples fragment texture slot 0 and writes RGBA at location 0. An independent draw profile identifies one indexed triangle and one instance for the pair.

The framebuffer opens two 320 × 180 RGBA16F color views in Vulkan, both at mip 0 and layer 0, with no depth attachment. The fragment samples the 640 × 360 RGBA16F mip 0/layer 0 output from the earlier intermediary copy. These three textures have guest format `0x3f` (R11G11B10F), which the run-time represents using RGBA16F. The seed input, primary and secondary had distinct Vulkan images and disjoint guest GPU allocations in one pool. The secondary had no graphics or compute reads in the observed window. Keep its load, store, clear and transition behavior when testing replacement of the indexed draw.

| Seed role | Vulkan image in the trace | Guest GPU range |
| --- | --- | --- |
| Input | `0x4a5560d0` | `0x108954000` + `0xf0000` |
| Primary, location 0 | `0x4a55a8d0` | `0x108a46000` + `0x6c000` |
| Secondary attachment | `0x4a55c0d0` | `0x108ab4000` + `0x50000` |

The earlier 1536 × 1536 D16 shadow allocation overlaps all three ranges. All six replay frames show 58 distinct reads of that shadow image before the seed begins and zero after it begins. The guest texture object addresses change from frame to frame. The trace contains six addresses reused between a seed output role and the earlier shadow role. Any guard needs the replay incarnation, resolved Vulkan image and view, and storage interval from that frame. The table lists trace identities for reproduction.

Fragment uniform slot 0 supplies two `vec4`s. The first holds RGB luminance weights and the sampled alpha multiplier. The second holds the reciprocal-luminance cap, an unused word, the gain and the RGB upper bound. After clipping each RGB channel to that bound, the operator computes luminance using two fused multiply-adds. It multiplies the saturated reciprocal-luminance term by the saturated luminance-plus-alpha term and the gain, then scales the clipped RGB and original alpha by that weight. The owned default `Env/GameEnv.szs` bloom resource contains a `threshhold` value of `2`, `threshold_range` of `0.5` and `intensity` of `1`. The live conversion into these eight shader words still needs to be measured.

`bloom_mask.py` evaluates the operator on filtered linear RGBA samples and reproduces the witnessed seed sampling from a source readback. `bloom_mask.frag` implements the same operation with typed push constants and an ordinary sampled image. The CPU tests use analytical input. Pixel comparison against the live stock attachment still needs readbacks at this pass boundary.

```powershell
private/venv/Scripts/python.exe -m unittest tools.native_scene.terminal_cut.test_bloom_mask
```

## Record the exact seed state

The optional observer guards on the 3.0.3 game and pinned run-time sources. In the selected replay window it correlates the issuing shader pair and exact two-color target with the actual guest draw-recording site. It records viewport, scissor, raster and blend state, both attachment views and their load/store operations, sample binding and sampler state, three texture storage incarnations, two vertex attributes on the three indexed corners, and eight exact fragment uniform words. Host bytes covered by a tracked GPU write are ineligible. The runner requires a complete per-frame witness and uses a copied local save.

The local walking run recorded six issued draws at replay frames 1378–1383. The last five join the exact guest recording call at `0x392fa2c`, return address `0x392fa30`, from the previous frame. The first observer revision started watching recording one frame late and still captured that frame's complete physical draw state. The generator now opens recording one frame before the requested replay interval and pins the four bytes at the call.

The viewport is `(0,180,320,-180,0,1)` and the scissor is the entire target. Both attachments load and store. The write masks are `0xf` and `0x0`. Blending is disabled and the alpha function is always. The indexed positions in submission order are `(-0.5,0.5)`, `(-0.5,-1.5)`, and `(1.5,0.5)` with UVs `(0,0)`, `(0,2)`, and `(2,0)`. The view reads `(R,G,B,ONE)`. Both axes clamp to the edge, with linear minification and magnification on the single-level source. In that configuration each 320 × 180 output sample averages a corresponding 2 × 2 texel block from the source. The eight uniform words repeated across all six draws as `3f190af4 3f962c1a 3e6a7362 c196235b 40400000 00000000 3f800000 461c4000`.

```powershell
$python = 'private/venv/Scripts/python.exe'
$root = 'private/native-render-feedback/terminal-cut'
& $python -m tools.native_scene.terminal_cut.bloom_mask_overlay --output "$root/bloom-mask-observe"
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$root/bloom-mask-observe/mapping.json" --output "$root/bloom-mask-player/observe.exe"
& $python -m tools.native_scene.terminal_cut.run --bloom-mask --player "$root/bloom-mask-player/observe.exe" --case "$root/bloom-mask-next"
& $python -m tools.native_scene.terminal_cut.bloom_mask_report "$root/bloom-mask-walking/stdout.log" --first 1379 --last 1383
```

## Opt-in native draw

The splice generator adds a guarded native triangle in the original two-color pass. It checks the exact prior-frame recording site, original geometry and fixed raster state, both current attachment identities and operations, the earlier intermediary producer in the replay, its source view and sampler, and the eight captured uniform words. The Vulkan pipeline has the same two formats and writes only location 0. Resource creation and guards run before binding the native pipeline. Any failure takes the original indexed draw at the same call. Forced-stock mode uses the same pass guard and preserves the original draw for comparison. The diagnostic retains the original guest recording and clears the host binding caches after a native issue.

The runner reads back the 640 × 360 source, primary output, and secondary attachment before and after the pass. It requires identical secondary bytes within each run. The report compares native and stock output only for matching source-image bytes. It also measures half-float error against the CPU reference using each run's own source.

```powershell
& $python -m tools.native_scene.terminal_cut.bloom_mask_overlay --splice --output "$root/bloom-mask-splice"
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$root/bloom-mask-splice/mapping.json" --output "$root/bloom-mask-player/observe.exe"
& $python -m tools.native_scene.terminal_cut.run --bloom-splice native --player "$root/bloom-mask-player/observe.exe" --case "$root/bloom-mask-native" --first 1379 --last 1381
& $python -m tools.native_scene.terminal_cut.run --bloom-splice stock --player "$root/bloom-mask-player/observe.exe" --case "$root/bloom-mask-stock" --first 1379 --last 1381
& $python -m tools.native_scene.terminal_cut.verify_bloom_mask "$root/bloom-mask-native" --stock "$root/bloom-mask-stock"
```

The local walking run issued the native draw in all three frames, and the control issued the original draw in all three. Both runs preserved the second attachment byte for byte within each frame. Every output half matched the CPU reference using that frame's source. The observed morning scene stayed below the bloom threshold and produced all-zero masks. The maximum weighted luminance was 8.027 before adding the alpha term of −18.767. The full source images differed between runs, which limits what the equal output establishes.

The explicit `sentinel` diagnostic adds two small bright patches to the proven intermediary source and runs native, stock and native on consecutive frames. The first patch aligns to complete 2 × 2 sample footprints. The second also crosses those footprint boundaries. The verifier checks the exact bright source texels, positive bloom in the interiors, and stock/native interior agreement across matching input values. The rest of each frame is still compared to the CPU reference with its actual source readback. This diagnostic deliberately changes the copied-save output.

```powershell
& $python -m tools.native_scene.terminal_cut.run --bloom-splice sentinel --player "$root/bloom-mask-player/observe.exe" --case "$root/bloom-mask-sentinel" --first 1379 --last 1381
```

The sentinel run issued native on replay frames 1379 and 1381 and forced stock on 1380. Each frame lit 105 pixels. In each native frame all 376 output half values from the 94 identically sourced pixels matched forced stock byte for byte. The untouched secondary attachment also matched its own before-pass readback byte for byte. With the observed destination rounding toward zero, the CPU model matched 230,393, 230,393 and 230,386 of 230,400 halves respectively. The remaining differences were all one ULP at patch edges. The full uncontrolled source images differ across the three frames.

In `main_0392E270`, the qualified call at `0x392fa2c` enters the shared AGL wrapper `0x3931520`. The wrapper synchronizes and consumes the shader-placement flag at the program object offset `0x14`, calls the material-binding function `0x380d290`, obtains the index address, and tail-calls the NVN draw entry at `0x3931638` while preserving the original return address. A pre-record experiment can preserve those operations and specialize the final indexed recording boundary. Bypassing the wrapper would also remove the preceding material binding and synchronization.
