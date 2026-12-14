# Native island terrain renderer

This renderer draws island and interior scenes in Vulkan from game-owned data published before guest graphics encoding. The standalone Windows viewer owns its Vulkan device and swapchain. It can receive typed frames from a running headless game process or play a recorded sequence after the game exits. The offscreen executable renders the same inputs to PPM files. In launch-exclusive mode the game runs without guest graphics command recording or replay. [Live viewer setup](presentation_capture/README.md#standalone-live-viewer)

## Build and check on Windows

Use a Visual Studio C++ toolchain, CMake, a Vulkan driver and headers, and `glslang` or `glslangValidator`. CMake uses `VULKAN_SDK` or the local prepared tools when available. Set `NATIVE_SCENE_VULKAN_INCLUDE` and `NATIVE_SCENE_GLSLANG` to use other locations. Python 3.10 or later runs the capture readers and tests. Archive decoding uses Python `zstandard` or the `zstd` executable.

```powershell
$build = 'private/native-terrain-proof/build'
cmake -S tools/native_scene -B $build -G 'Visual Studio 17 2022' -A x64 -DNATIVE_SCENE_BUILD_TESTS=ON -DNATIVE_SCENE_BUILD_VIEWER=ON
cmake --build $build --config Release --parallel 4
ctest --test-dir $build -C Release --output-on-failure
python tools/native_scene/test_renderer.py "$build/Release/native_scene_renderer.exe"
```

The C++ tests cover the renderer, device handoff, frame clock and typed input readers. Configure with `-DNATIVE_SCENE_BUILD_LIVE_PROBE=ON` to also build and test the in-player Vulkan DLL. The offscreen smoke script accepts `--grass-edge` on systems with filterable signed BC5. To run the Python capture tests from the repository root, use an environment with the local capture dependencies and load their module names explicitly.

```powershell
$env:PYTHONPATH = "$PWD/tools/native_scene;$PWD/tools/native_scene/terrain_bypass"
$modules = rg --files tools/native_scene -g 'test_*.py' | ForEach-Object { ($_ -replace '\.py$', '') -replace '[\\/]', '.' }
python -m unittest @modules
```

On Windows, configure with `-DNATIVE_SCENE_BUILD_VIEWER=ON` and run `native_scene_viewer.exe <snapshot.nxs>` to present the scene through its own Win32 window and Vulkan swapchain. Add `--frames 24` for a bounded run. The viewer sends the renderer's GPU image directly to the swapchain on the same graphics queue. The copied island snapshot passed bounded playback, resize, minimize, restore and close with Vulkan validation enabled.

Run `native_scene_viewer.exe <catalog.nxs> --stream <frames.nxf>` to play a bounded recording of typed scene inputs. The catalog must match the SHA-256 and dimensions in the stream header. Playback uses the catalog's resident meshes and textures and applies each frame's camera, instances, deformation, bones, grass, foliage and sprites. The viewer prints `stream_frame=<id>` after each successful present, retains the pending ID across swapchain retries and exits after the stream's declared frame count. Use `--frames N` to play only the first N frames of a longer stream.

Run `native_scene_viewer.exe <catalog.nxs> --follow <channel>` for a live scene from the instrumented game process. The separate viewer keeps ownership of its Vulkan device and swapchain. Its inputs are the current typed scene and the catalog, with no guest modules loaded. The source can run headless for a scripted route. `--frustum-cull` applies the conservative rigid-instance bounds to static, recorded and live viewer inputs. [Live channel setup](presentation_capture/README.md#standalone-live-viewer)

The copied-save outdoor walk also runs after a one-way handoff that stops guest graphics command recording and replay. The game supplies the live scene while the independent viewer renders and presents it. [Native-only proof and reproduction](presentation_capture/README.md#native-only-outdoor-handoff)

The same native viewer follows the copied resident from the island into the house. A shared model evaluator supplies the room shell and furniture poses, and the existing resident palette drives movement indoors. [Native room scenes](model_capture/README.md)

Starting scene capture at launch also renders the title's live island backdrop. The native viewer adds the Continue prompt and forwards keyboard input to the game. The same window follows the transition to the announcement and outdoor play. [Startup and controls](presentation_capture/README.md#play-from-the-standalone-window)

Run `native_scene_renderer.exe --profile-stream <catalog.nxs> <frames.nxf>` on Windows to write per-frame draw counts and timings as CSV. Geometry and textures stay resident for the whole stream. The profile measures offscreen rendering without pixel readback or presentation. Optional timings are empty when unavailable. Add `--frustum-cull` before `--profile-stream` to measure the same sequence with culling enabled.

Add `--shadows` to a live or recorded viewer run for native outdoor directional shadows. The renderer uses the frame's outdoor light and its own deformed scene geometry, including alpha-masked foliage and the posed resident. It uses one depth map for the captured scene and shades the world before drawing screen sprites. `native_scene_renderer.exe --shadows --stream-frame` supports image comparisons and `--shadows --profile-stream` adds the shadow draw count and CPU preparation time. [Desktop island proof](presentation_capture/README.md#native-directional-shadows)

## Render a local capture

The reference capture instructions build and run the Windows probe for the pinned ACNH 3.0.3 build. The reference image and raw rows belong in `private/`. [Capture instructions](reference_capture/README.md)

From the repository root, use the matching capture and RomFS. The field projection selector checks the same-frame call site, far plane and terrain pass aspect. The projection and view are composed into Vulkan clip coordinates when writing `NXS1`.

```powershell
$capture = 'private/native-terrain-capture/held-four/scene.raw'
$out = 'private/native-terrain-proof'
$romfs = 'private/game/romfs'
python -m tools.native_scene.terrain_selection $capture "$capture.identity.json" $romfs "$out/island-1380-manifest.json" --view-caller 0x374b944 --projection-caller 0x3883ab0 --projection-far 100000
python -m tools.native_scene.normalize $capture "$out/island-1380-manifest.json" $romfs "$out/island-1380.nxs" "$out/island-1380-coverage.json"
& "$build/Release/native_scene_renderer.exe" "$out/island-1380.nxs" "$out/island-1380.ppm"
```

The manifest records accepted nodes and matched names. The coverage report records decoded sections, instance and triangle counts, camera source, and omitted sections. `--frame` selects another captured frame when the capture contains its view, projection, pass and preceding enqueue data. Mesh slots are stable for identical sets of assets across neighboring frames. Instance order stays in the order captured so equal-depth overlaps retain their original priority.

To render several scenes in one process, pass additional snapshot and output pairs to the executable. All inputs must share the viewport and geometry. For cameras with different visible meshes, pass `--share-meshes-with OTHER_MANIFEST` to each normalization so both snapshots contain the union in the same slots. A local run changed from neutral to a 23° orbit at 1.25× zoom and back to neutral. The two neutral images matched byte for byte while the rotated image showed the corresponding shoreline and cliff angle.

The neutral desktop capture contained 4,360 terrain-pass observations, 1,989 distinct terrain nodes and zero dropped rows. The terrain-only image draws ground, cliff and riverbank geometry from 1,552 nodes with 1,722 mesh instances. The recorded 31° field projection aligns sampled river and cliff landmarks within a few pixels at 640 × 360 in the neutral view. The reference uses a separate active image crop. The proof uses flat colors and omits alpha grass, actors, props, lighting and the HUD.

If the capture includes the river producer rows, add `--river-surface` to normalization. The neutral comparison adds 94 planar water tiles in a single draw. The coverage report lists the ten draw variants outside the supported tile layout. Water uses a flat color and its original tile height. The reference also includes waves, foamy edges and shore materials. [River capture instructions](water_capture/README.md)

Use `--river-bed` during terrain selection to include the authored opaque `mRiver` sections beneath and along the water. The curved orbit added 112 such placements and covered the gap along the far riverbank.

Add `--shoreline-from <case>/user/device_save` to load the copied save's authored exterior acre placements. Shoreline decoding also needs Python `cryptography`. The orbit comparison added 75 instances from 71 meshes, including the visible beach. [Shoreline placement and verification](shoreline/README.md)

Add `--ocean` with the copied save to include its opaque ocean surface. The orbit capture draws 22 more ocean instances using their authored positions and indices. Transparent water sections, foam and animated displacement are still omitted.

Use `--house-from <case>/user/device_save` when the raw capture includes the typed house body matrix. The first player's roof and wall assemble at the live pose using their rigid root. A verified closed door palette also adds the posed door and knob. Window glass and the other attachments still need their own inputs. [House capture and source](house_capture/README.md)

Use `--tree-cell X Z` after adding the tree probe to the reference player. Each selected cell needs a matching registered foreground pose and an independently observed tree. The first orbit proof uses cell `68 136` for one mature oak trunk. [Tree capture and source](tree_capture/README.md)

Add `--tree-canopy-from <oak archive>` with `--tree-cell` and `--albedo` to include the corresponding mature oak leaves. Use the archive selected in the reference player for that route. The curved orbit's canopy uses its authored position and UV streams, base opacity texels and 0.5 cutoff. The current RGB preview is grayscale and omits the seasonal color lookup.

Use `--player-assembly` with `--albedo` when the capture includes the verified resident body and equipment. The native assembly includes the body, cap and shirt. It also draws the verified jeans when the capture has their live palette. [Player model capture](player_capture/README.md)

Add `--gpu-skinning` with `--player-assembly` to keep the authored positions, indices, texture coordinates and joint weights resident. Frames update the bone palette. The same renderer processed three adjacent captured poses and reproduced the first pose byte for byte after the third. The GPU and CPU versions of the middle pose differed by one color level in three pixels. [Resident player palettes](../../docs/superpowers/plans/2026-12-10-native-player-palettes.md)

Pass `--albedo <tiling_test executable>` to normalize cliff and house textures from their authored material references. The existing block-linear untiler and Pillow's BC1 decoder supply the base-mip RGBA8 texels. The Vulkan renderer samples those texels using the decoded vertex coordinates. Grass, water and other untextured materials still use their flat preview colors. The combined orbit rendered 54,651 triangles with the house, cliff albedo, river, beach and ocean in the same scene.

Pass `--drum` to terrain selection for the outdoor terrain curvature and lateral waves. The selection uses the bent outdoor view at `0x7a8830`. The composed orbit fixture combined this view with 78 river tiles, the house and closed door, one mature oak trunk, coast and ocean. It rendered 56,781 triangles in 1,830 instances, with matching output across two Vulkan renders. [Authored source capture](reference_capture/README.md)

The `NXS1` wire format has a 16-float camera matrix after the frame and mesh counts, then position and triangle arrays per mesh, followed by the instance records. `NXS2` keeps that header and instance layout. It adds an RGBA8 texture table before the meshes and a one-based texture slot to each mesh header. A zero slot means a flat mesh. Textured meshes carry one two-float coordinate per position after their index array.

Scene snapshots support up to 512 textures within the 512 MiB snapshot and texture upload limits.

`NXS3` inserts eight Drum floats after the camera and before the texture table. `NXS4` inserts a flag word after the camera. Bit zero indicates the same optional eight Drum floats. Each mesh header in `NXS4` also adds an alpha cutoff after the texture slot. A value of `-1` uses the ordinary opaque pass. A cutoff in `[0,1]` samples the texture's alpha, keeps values at or above the cutoff and writes depth with `LESS_OR_EQUAL`. The instance layout remains the same in all four versions.

`NXS5` adds the frame's row-major 3 × 4 bone matrices between the texture and mesh tables. Each mesh header carries its joint count. A mesh with joints stores four byte indices and four byte weights per vertex after its UVs. Each instance ends with a palette offset. The rigid value is `UINT32_MAX`. The Vulkan vertex stage applies the pose before the model transform and outdoor deformation. Frustum culling retains these animated meshes.

`NXS6` adds texture color-space and sampler flags, two one-based grass texture slots per mesh, and optional per-frame grass parameters under flag bit one. That payload carries four float4 rows and the atlas coordinate. The neutral grass pass applies the authored world projection and Mix and Gradation lookup. It still needs the original lighting, normal and edge terms. [Ground material](terrain_material/README.md)

`NXS7` appends ordered screen sprites to `NXS6`. A 32-bit count precedes 52-byte records with a zero-based texture slot, normalized destination and UV rectangles, and RGBA tint. The renderer blends the sprites over the color pass after depth-tested geometry. The Vulkan smoke test checks overlapping sprites over an opaque triangle and clears the overlay on a following frame with the same resident textures.

`NXS8` adds three one-based foliage texture roles per mesh and a float grade coordinate per instance. The shade and opacity maps follow the mesh UVs. The gradient samples the shade map's red channel at the instance's captured grade, with U clamped and V repeated. Non-foliage instances use the sentinel `-2`. The optional sprite list can contain zero records. A 48-sample comparison of the real oak lookup matched independent CPU color and opacity results. [Oak material](tree_capture/OAK_COLOR.md)

`NXS9` extends `NXS8` with an optional one-based grass normal texture slot per mesh. Texture flag bit three identifies the original signed BC5 block data. The payload has one 16-byte block per 4 × 4 texel tile, with enough blocks to cover the whole image. Frame flag bit two adds a zero-based edge atlas slot, the three eye floats and the environment blend. The standalone renderer and viewer enable Vulkan BC texture compression for those catalogs. The live stream carries the equivalent edge payload in optional frame flag bit four. [Base_0 grass material](terrain_material/README.md#base_0-edge-color)

`NXSA` appends the water material table. `NXSB` also appends a count and sorted zero-based mesh indices for straight-alpha materials. The water count can be zero in `NXSB`. These materials use the mesh's resident RGBA texture, depth testing and front faces. The renderer orders them by camera depth after opaque geometry and shadows, then draws screen sprites. The live stream continues to use the same instance, palette and sprite records.

Adjacent instancing reduced the terrain submission to 260 Vulkan draws. Eight alternating standalone runs per version returned identical image hashes. Median CPU command recording and submission moved from 0.371 to 0.255 ms on the RTX 4090. These timings describe the offscreen terrain workload. GPU timing brackets the opaque pass before image readback. The overall runtime's pacing and CPU use require separate measurement.

On the composed island, conservative culling reduced the fixed view from 517 to 148 geometry draws with identical output. Keeping affine bounds across changes to Drum offset reduced median culling time from 0.132 ms to 0.099 ms when the fixture alternated two observed offsets. Both corresponding images were byte-identical across implementations.

Across 121 moving frames with the Base_0 grass edge active, culling produced identical RGBA pixels for every frame. Four `--profile-stream` runs per mode placed median geometry draws at 748 and 173 with culling disabled and enabled, respectively. Median GPU pass time moved from 0.145 to 0.073 ms and command recording and submission moved from 0.216 to 0.082 ms. Culling itself took a median 0.146 ms on the CPU. These desktop timings cover the native render pass and its submission.

The renderer reuses visibility decisions when the camera, instance transform, and deformation match. Repeating one real stationary frame 121 times brought median culling from 0.021 to 0.008 ms with the same draws and pixels. The moving sequence still took about 0.146 ms to cull.

The optional `--frustum-cull` flag rejects instances whose transformed bounds lie outside the camera volume. On the combined orbit fixture it reduced 606 draws to 276 with identical pixels. Across 16 warm renders per mode, median CPU culling, instance upload and submission together took 0.211 ms with culling and 0.233 ms otherwise. The median GPU pass moved from 0.096 to 0.046 ms. The bounds cover affine mesh transforms and keep partially clipped geometry in submission order.

Curved culling on the expanded orbit reduced 738 draws to 424 with identical pixels. Median GPU time moved from 0.114 to 0.069 ms. The median CPU cull, upload and submission time rose from 0.225 to 0.318 ms. These results describe the optional culling mode on the desktop fixture.

The culling path now reuses conservative rigid bounds when a mesh, transform and Drum inputs match the preceding frame. Four 32-render batches on the composed orbit used 95 culled draws per frame. Median culling time was 0.107 ms in both baseline batches and 0.021 ms in both cached batches. The image also matched the 394-draw unculled control byte for byte.

The backend packs all mesh vertices, UVs and indices into one resident buffer and binds its streams once per pass. In a separate orbit comparison, median CPU upload and command submission moved from 0.237 to 0.226 ms across 16 warm renders per version, with identical output.

The Windows live diagnostic feeds the Base_0 ground from the running game into the Vulkan backend and checks the result against an independent snapshot. [Live ground probe](live_probe/README.md)

The Windows presentation diagnostic passes the native terrain image to the existing swapchain on the same Vulkan device. Three curved walking frames reached the display path, and the measured source image matched the standalone renderer. [Native terrain presentation](presentation_capture/README.md)

The optional in-pass diagnostic compacts the verified main color-only ground span and draws one batch with host Vulkan. Its forced fallback executes the original draws in order. [In-pass terrain diagnostic](terrain_bypass/README.md)

The outdoor world-AO target has a separate Vulkan pipeline. It uses the typed selector-12 camera, height datum and Drum inputs. An in-pass diagnostic replaced 580 selected AO replays with one native indexed draw and preserved the neighboring work. [World AO](world_ao/README.md)

The full water height and normal passes have a standalone native Vulkan compute implementation. Both RG16F outputs matched their reference attachments bit for bit with clear and seeded nonzero inputs. The river preview still uses planar geometry and a flat color. [Water field](water_capture/README.md)

The combined water and World AO diagnostic skips two wave draw forwards and 1,160 AO model-bind and child-call forwards in one source frame. Both replacements were checked against their original operations in a forced-stock run of the same player. [Combined pass results](water_capture/WAVE_AO.md)

The same guarded cuts also ran in a headless source that published to an independent live viewer. The viewer displayed every source in both three-frame runs. [Headless combined proof](water_capture/DIRECT_CHANNEL.md)

The early shadow adapter publishes the ground casters and light camera from the typed scene. Its native depth pass drew 1,018 `Base_0` casters in one instanced draw and matched all 2,359,296 D16 pixels on each of two moving fixtures. [Shadow scope and reproduction](shadow_capture/README.md)

An opt-in headless terminal experiment skipped three final window-copy Vulkan draws with all ten typed viewer frames presented. The same player issued all three original draws when forced stock. The experiment preserves the original recording and checks the acquired view, admitted typed source and closed capture features before omitting physical issue. [Terminal headless proof](terminal_cut/HEADLESS.md)

With World AO and wave replacement active in the same headless player, the terminal guard admitted one final draw omission across the three tested replay slots. It kept the stock draw for the two slots with missing evidence or pending snapshots. The viewer presented all ten source frames in both modes. [Combined terminal, AO and wave proof](terminal_cut/HEADLESS.md)
