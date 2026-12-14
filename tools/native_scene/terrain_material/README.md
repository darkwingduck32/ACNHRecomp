# Authored mGrass ground lookup

The verified `FldUnit / Base_0 / Base_0__mGrass` stock color draw uses `Park_UBER_All` shading model `park_uber`, variation `v01024`. Its vertex and fragment code hashes are `c0aa42f5f330ef6d` and `20bd0cfd20c2db06`. The local BFRES assigns the following textures.

| Shader sampler | Material alias | Local texture | Base layout |
| --- | --- | --- | --- |
| `cTexNormal` | `_n0` | `mGrass_Nrm` | 256 × 256 BC5 SNORM |
| `cTexSpecM`, `cTexExpand0` | `_s0`, `_ex0` | `mGrass_Mix` | 256 × 256 BC7 UNORM |
| `cTexExpand1` | `_ex1` | `mGrass_Grd` | 64 × 96 RGBA8 sRGB |
| `cTexExpand2` | `_ex2` | `mGrass_GrdEdge` | 32 × 48 RGBA8 sRGB |

The fragment program's initial authored color lookup is `mGrass_Grd(mGrass_Mix(UV0).a * mGrass_Mix(UV1).r, season_v)`. The stock vertex program projects the wave-adjusted world position before Drum bending and transforms that projection through two material matrices. SRT0 leaves with vertex location 0, and SRT1 leaves with location 8. The BFRES supplies texture scales 1.0 and 0.2, respectively. The mesh also has `_u0` corner values `(0,1)`, `(0.99951171875,1)`, `(0,0)`, `(0.99951171875,0)`. The pinned stock vertex program reflects position, normal, and color inputs and generates its two texture coordinates in the shader.

`season_v` comes from fragment NVN uniform slot 4 at byte `0x374`, which translates to `fp_c7[55].y`. The November 22 fixture enters the southern hemisphere branch. Its normalized atlas coordinate is `0.3904109597` (`0x3ec7e3f2`). The fixture coordinate comes from the scene calendar calculation. Its nearby `SeasonCalendar.bcsv` entries begin November 15 and November 24 and carry the separate North and South season enums `2` and `0`.

## Pre-encoding source observation

The graphics environment obtains the local calendar at `0x153e274`, gets the day of year at `0x153e294`, divides its zero-based ordinal by 365, and applies a half-year wrap for the southern hemisphere. It writes the normalized coordinate to outdoor graphics scene `+0x598` at `0x153e2e0`. The November 22 fixture computes `325 / 365 − 0.5`. The typed value at outdoor pass entry matches the independent fragment User0 float bit for bit. The two rows at scene `+0x4c0` and `+0x4d0` match vertex User0 `+0x280` and `+0x290`. They are `(0.05,0,0,0.5)` and `(0,0,0.05,0.5)` when read as floats. FieldWave matches vertex User0 `+0x2d0`.

FieldUnitModelMgr owns distinct UV scroll authoring for each texture transform. It reads `mUvScrollLoopTimingSRT0` through `SRT2` and their corresponding `mUvScrollAmountSRT` pairs. It reduces the game counter modulo the product of the three loop durations, then divides the remainder by each duration and scales each component by its authored amount. It stores six floats in scene `+0x66c` through `+0x680`. A separate function writes three field-projection rows at `+0x4c0`, `+0x4d0`, and `+0x4e0`. The CPU overlay observes their author sites and copies the typed fields at outdoor pass entry. Each hook can emit one observation per frame in the three-frame window.

The optional stock comparison samples the verified `Base_0` shader pair once at the original replay boundary. At game frame 1380, the two authored material transforms have the same 16 float words as vertex Mat `+0x10` through `+0x4f`. The asset's Maya-mode scaling gives a V translation of `1 − scale_v` when rotation and translation are zero. It yields SRT0 scale `(1,1)` and offset `(0,0)`, and SRT1 scale `(0.2,0.2)` and offset `(0,0.8)`. The frame-dependent scene scroll values were observed separately from the two material transforms. The CPU input observer depends only on the game scene owner and the pinned author sites. [Maya texture SRT conversion](https://github.com/KillzXGaming/Cafe-Shader-Studio/blob/main/BfresEditor/Bfres/Render/BfshaRenderer/BfshaRenderer.cs#L589-L609)

```powershell
$python = 'private/venv/Scripts/python.exe'
$grass = 'private/native-terrain-material'
$comparison = 'private/native-terrain-bypass/repro'
& $python -m tools.native_scene.terrain_material.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --output "$grass/stock-comparison-overlay" --stock-comparison $comparison
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$grass/stock-comparison-overlay/mapping.json" --output "$grass/stock-comparison-player/grass-stock.exe"
& $python tools/native_scene/terrain_bypass/run.py grass-author-v82-1380 --frame 1380 --player "$grass/stock-comparison-player/grass-stock.exe"
& $python -m tools.native_scene.terrain_material.verify_inputs "$comparison/runs/grass-author-v82-1380/scene.raw" --require-stock --romfs private/game/romfs --output "$grass/grass-author-v82-1380.json"
```

Omit `--stock-comparison` and choose a separate output folder to build the CPU-only observer against the standard reference overlay.

To add the typed observer to a private island overlay that already contains player, water and oak hooks, pass that overlay to `--grass-inputs`. The default is to append in place. Supply `--output` to stage the observation in a separate directory. The existing mapping entries retain their original sources except for the three observation units. The new capture uses kind 82. Historical kind 71 is accepted for typed grass rows with their exact pinned author or pass site, which distinguishes those observations from PlayerBody records.

## Renderer lookup and comparison vectors

`grass_lookup.glsl` takes the world position after FieldWave and before Drum. The two textures use the authored component swizzles. The `_s0` alias for Mix has wrap bytes `00 00 02`, which give repeat on U and V. `_grd0` has `02 02 02`, which give clamp on U and V. Both authored filter words are `0x006a`, with linear minification, magnification and mip interpolation. The stock sampler records also request 4× anisotropy. The standalone base-level comparison uses bilinear `REPEAT` for Mix and `CLAMP_TO_EDGE` for Gradation with anisotropy disabled. It binds Mix as RGBA8 UNORM and Gradation as RGBA8 sRGB, so the Gradation sample decodes to linear RGB before interpolation. [Switch BFRES sampler layout](https://github.com/KillzXGaming/BfresLibrary/blob/master/BfresLibrary/Switch/Model/SamplerSwitch.cs#L165-L178) · [Wrap and filter flag definitions](https://github.com/KillzXGaming/BfresLibrary/blob/master/BfresLibrary/Switch/Model/SamplerSwitch.cs#L252-L304)

The neutral shader returns the initial linear color lookup. The stock shader also applies an edge gradient, normal-map and vertex-color terms, lighting and other environment inputs. The base-level comparison fixes mip level zero.

`lookup_vectors.comp` consumes the generated fixture at descriptor set 0. Bind Mix and Gradation as combined images at 0 and 1. Bind `parameters.bin` as an 80-byte uniform at 2 and `points.bin` as a `vec4` array at 3. Bind the result buffer at 4 with the same size as `expected.bin`. Its 32-byte rows contain `uv0.xy`, `uv1.xy`, and linear RGBA. Dispatch one workgroup for the seven samples. The vectors come from the CPU source observation and authored assets.

```powershell
& $python -m tools.native_scene.terrain_material.lookup_vectors private/game/romfs private/acnh/build/tiling_test.exe "$comparison/runs/grass-author-v82-1380/scene.raw" "$grass/lookup-vectors-1380"
& private/third_party/glslang-16.6.0/bin/glslang.exe -V --target-env vulkan1.2 -Itools/native_scene/terrain_material -o "$grass/lookup-vectors-1380/lookup_vectors.spv" tools/native_scene/terrain_material/lookup_vectors.comp
& private/build/spirv-tools/tools/spirv-val.exe --target-env vulkan1.2 "$grass/lookup-vectors-1380/lookup_vectors.spv"
```

Pass a Vulkan result buffer to the vector generator with `--gpu-output` to check the UV and linear color tolerances.

## Resident scene inputs

`add_grass_assets(scene, romfs, untiler, ground_mesh_index)` checks the selected geometry against the authored Base_0 section and attaches its two decoded textures. The helper reuses an existing texture entry when its pixels and sampling flags match. `select_grass_parameters(capture)` reads the unique typed outdoor pass row for the requested frame. Apply it through `dataclasses.replace(scene, grass=select_grass_parameters(capture))` when rendering a captured snapshot.

`add_certified_grass_assets(scene, romfs, untiler, catalog)` applies the shared lookup to Base_0 and the ten standard-field sections witnessed in the walking fixture. Supply the same catalog used for resident terrain mesh order. `certified_grass_slots(catalog)` returns those mesh slots for matching instance color setup. The selector checks the three BFRES members, decoded atlas hashes, each selected geometry and its exact lookup inputs. The 11 sections share two texture slots.

The ten additional sections account for 171, 173 and 173 stock selector-0 draws on source frames 1379–1381. All used the Base_0 color shader pair. The six sections on Cliff3B_0 and River2A_0/4A_0/4B_0/5B_0 match Base_0’s authored shader options. The four sections on Cliff5B_0 and Cliff7A_0 have option differences and selected the same observed stock shader pair. All ten match the sampler aliases, sampler states and SRT0–2 words. The typed source rows in a separate walking capture match the Base_0 stock projection and season words on all three frames.

The regular field texture-container list starts from FldUnit at `0x1463c94` and the two conditional Wherearen entries have separate slots. The Cliff and River archives contain named atlas references and have no local texture container. The Wherearen area can supply different atlas bytes under the same texture names, so the lookup is scoped to standard-field use. The individual stock uniform byte comparison covers Base_0. The additional stock witness identifies shader code and shapes, and did not capture each draw’s atlas descriptors or uniform contents.

```powershell
$python = 'private/venv/Scripts/python.exe'
$grass = 'private/native-terrain-material'
$walk = 'private/native-render-feedback/trim-composition/shape-preflight-walking'
& $python -m tools.native_scene.terrain_material.coverage private/game/romfs private/acnh/build/tiling_test.exe "$walk/selector0-shape-joins.json" "$grass/grass-author-1380.json" private/native-island-grass/walking-paired/scene.raw "$grass/standard-grass-coverage.json"
```

The live producer can include `native_grass_live.h` and call `native_grass::read(base)` at the outdoor pass boundary. The header and its `grass_scene.h` dependency read the two projection rows and season coordinate from the pinned outdoor scene. Both the C ABI and snapshot represent a UV transform as `(scale_u, scale_v, bias_u, bias_v)`.

The fragment shader combines the lookup with an edge gradient, normal-map and vertex-color terms, then applies lighting and other environment inputs. The CPU preview stops at the initial lookup and uses explicitly chosen base-level sampling. The preview row is an input to the diagnostic.

## Base_0 normal color bias

Add `--grass-normal` when building a resident catalog with `--grass` or `--grass-shapes`. Pass the same flag to the external-channel runner. The standalone Vulkan path binds the original signed BC5 `mGrass_Nrm` base mip and samples its red channel at SRT1, the same coordinate used by Mix.R. The Base_0 material adds that signed value times the authored `const_float2` of 0.2 before clamping its linear RGB. The source catalog verifies the program, source texture and scalar before including the material.

Eight local Vulkan samples exercised positive and negative normals, fractional filtering and wrapped coordinates. Display values matched the CPU BC5 decoder within one 8-bit value. A headless live run presented all three selected outdoor frames using the signed texture catalog. The native shader uses mip zero and bilinear filtering. The stock shader additionally uses implicit mip selection and anisotropic filtering.

## Base_0 edge color

`--grass-edge` includes both the normal and edge atlases in the resident catalog. With the matching external-channel runner flag, each typed frame uses the bent outdoor camera's eye and the scene environment's same-frame blend at `+0x39c`. The snapshot helper `add_captured_grass_edge` verifies the camera, grass projection and author, packer and pass observations before adding the same inputs to a captured scene.

The Vulkan shader uses the signed normal's two channels and the typed Drum orientation to construct the surface normal. The authored Mix.G at SRT0 masks the result. The edge atlas weights its two season-matched endpoints by the environment blend and the sixth power of the view falloff. The verified Base_0 stock draw has no color attribute at location 12. The current stock runtime supplies zero RGB for that missing attribute.

The recorded main camera matched all 48 bytes of the stock view matrix. Its typed eye matched the stock X and Y values exactly and differed by one float32 ULP in Z. A four-case GPU check matched all CPU display bytes for the two endpoint blends, midpoint, and upward view. The local headless viewer presented all 121 walking sources with daytime blend 0. It separately presented all three stationary 19:30 sources with observed blend 0.833215714. This stage covers pre-lighting ground color at mip zero. The scene still lacks the stock lighting and shadow response in its main color pass.

```powershell
$python = 'private/venv/Scripts/python.exe'
& $python -m tools.native_scene.terrain_material.ground private/game/romfs private/acnh/build/tiling_test.exe private/native-terrain-material/neutral-proof --atlas-row 84
& $python -m unittest tools.native_scene.terrain_material.test_ground
```

The command writes the decoded local textures, the neutral preview, and sampler, transform, calendar, and image-hash evidence under `private/`. Preview row 84 uses the atlas coordinate `84.5 / 96` and a unit UV patch at zero phase.

## Base_0 edge inputs

The pinned stock replay witness checks the exact Base_0 vertex and fragment programs, a single six-index triangle list, and all four authored half-float positions. The observed draw binds two vertex attributes. Vertex color at shader location 12 therefore reads the stock zero stream, and its RGB contribution is zero. The same draw has exponent 6 and a normal-R multiplier of 0.2. The independent daytime author, packer and pass rows agree on an edge endpoint ratio of zero.

The catalog loader verifies the Base_0 topology, positions, vertex streams, normals and tangents before attaching the base mips. The captured-scene helper also requires the typed Drum parameters from the same frame as the bent camera and edge blend.

The stock vertex shader supplies bent position minus eye at location 6, tangent at location 2, geometric normal at location 3 and bitangent at location 7. The tangent is `(1, 0, 0)` and the bitangent is `(0, N.z, -N.y)`. The geometric normal comes from the shape's normal transformed by the Drum rotation and normalized at the vertex. The fragment stage normalizes each interpolated axis, reconstructs the tangent-space normal's positive Z from signed BC5 RG, and normalizes their weighted sum. It takes the clamped dot product with the normalized vector toward the bent-space eye and raises one minus that cosine to the authored exponent. The view and basis use smooth perspective interpolation. Compute the bent position and the bent normal before interpolation.

`edge_replay_probe.py` adds read-only evidence rows to an existing private stock comparison overlay. The witness keeps a bounded set of distinct packed views. Run the companion reducer against the desired replay frame. With typed camera gathering enabled, `--require-typed` selects the view using its exact matrix bytes and reports whether the corresponding packed eye bytes match independently. A camera recovered from the view matrix is reported for diagnostics.

The stationary daytime witness joins typed recording frame 1380 to replay frame 1381. All 48 view bytes match. Packed and typed eye X and Y are identical, and Z differs by one float32 ULP. The typed bent-space eye supplies the native preview with a measured absolute error of approximately `7.6e-6` on this fixture. Preserve that precision distinction when comparing images.
