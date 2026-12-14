# Mature oak color lookup

The held stock draw attribution joins the full index count and sampled index and first vertex-stream bytes to the `PltTreeOak4` BFRES shapes. These are the scene color draws with both color and depth attachments at 1600 × 900.

| Section | Vertex hash | Fragment hash | Park_UBER_All variation | Matched samples |
| --- | --- | --- | --- | ---: |
| `TrunkBottom__mPltTreeOakTrunk` | `354a057803bb2272` | `0e872b593b4e0918` | `v04640` | 37 |
| `L01_01__mTreeOakLeaf` | `bebac26ee1cafb03` | `8bef664a0f83d73d` | `v04712` | 33 |
| `LB014__mTreeOakLeafBack` | `bebac26ee1cafb03` | `8bef664a0f83d73d` | `v04712` | 43 |

Both color fragments sample `Expand0(vec2(Albedo(UV0).r, atlas_v)).rgb`. The stock vertex programs pass `aTexCoord0` at input location 8 through vertex Mat SRT0 to fragment varying location 0. The three authored `tex_srt0` values are identity. The grade coordinate is `fp_c4[8].z`, a single IEEE binary32 word at byte `0x88` in fragment stage uniform slot 1, named `ShpMtx` in the BNSH. The associated vertex slot 1 begins with the three world-affine rows.

| Section | Albedo, slot 0 | Expand0, slot 5 | Opacity, slot 4 |
| --- | --- | --- | --- |
| Trunk | `mPltTreeOakTrunk_AlbGry` | `mPltTreeOakTrunkColor_Grd` | |
| Front leaf | `mTreeOakLeaf_AlbGry` | `mPltTreeOakLeafColor_Grd` | `mTreeOakLeaf_OP` |
| Back leaf | `mTreeOakLeafBack_AlbGry` | `mPltTreeOakLeafColor_Grd` | `mTreeOakLeafBack_OP` |

The FMAT maps sampler roles `_a0`, `_ex0`, and `_op0` to its grayscale, grade and opacity texture names. Albedo and opacity are BC4 UNORM with repeat U and V. The trunk albedo is 256 × 128 with nine mips. The leaf albedos are 128 × 128 with eight mips and their opacity maps are 256 × 256 with nine mips. The trunk and leaf LUTs are 128 × 48 and 256 × 48 RGBA8 sRGB with one mip, clamp U and repeat V. All seven tiled texture byte ranges match across the original and camera-reconstructed archives. The observed stock minification setting is linear within and between mip levels, with linear magnification. Preserve the two texture operations to retain filtering order and linear RGB interpolation of the sRGB lookup. The canopy samples opacity R independently at UV0 and applies the authored 0.5 cutoff. Its stock shader reads the threshold at fragment material slot 3, byte `0xcc`.

The stock fragments then calculate normal-map, illumination, other environment contributions, and output alpha. The lookup above identifies the initial albedo. The camera archive uses the same trunk buffer and replaces the original front and back leaves with one 7,338-index front draw.

The local attribution is under `private/perf-dec10/runs/handoff-asset-held/01-baseline`. Both shader pairs are present in the same copied-save orbit's shader cache under `private/native-tree-affine/orbit-1380/spirv`. SPIRV-Cross can read both pairs on the CPU to reproduce the texture chain and shader-side offsets.

## Registered source

Guest instructions `0x10c81f0` and `0x10c8e08` write the grade coordinate to registered foreground slot `+0xe4`. The latter follows the per-cell query at `0x1124d80`. Its normal branch adds a deterministic signed per-cell offset of magnitude below `7/365` to a normalized calendar-derived value. The final FMA at `0x11253b8` can cross the calendar seam. Pass the finite float through unchanged and apply V repeat at sampling. The registered slot provides the already-authored result to the foreground observation at `0x10d79e0`. The kind 62 placement row carries the word at payload byte 80. Its paired kind 64 row carries the registered affine and scale. `selection.select_foreground` exposes `FieldTree.foliage_row` for the corresponding same-frame mature oak and validated rigid affine. The raw-free observer takes the same field from the same slot used for its affine. When passed an optional `foliage_rows` vector, `native_tree_live::append` checks the coordinate against the supported range of −1 through 2 and duplicates it across the instance's trunk and canopy mesh entries.

## Runtime comparison

Generate a private observer from the existing tree-affine reference mapping and link it against the same quiescent static player.

```powershell
$python = 'private/venv/Scripts/python.exe'
$oak = 'private/native-tree-affine/oak-color'
& $python -m tools.native_scene.tree_capture.oak_color_overlay --parent private/native-tree-affine --output "$oak/overlay"
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$oak/overlay/mapping.json" --output "$oak/player/oak-color.exe"
& $python -m tools.native_scene.tree_capture.oak_color_run --player "$oak/player/oak-color.exe" --case "$oak/orbit-oak-color" --frame 1380 --yaw 18 --pitch -10 --zoom 2.5
```

Join `oak-color` log lines by frame and draw number. The observer samples up to 128 physically issued draws per frame in the three-frame window. It requires a pinned pair of shaders, paired mesh fingerprints, ordered replay, and a matching main color extent. It records the ShpMtx vec4 at `0x80`, the first 48 vertex ShpMtx bytes, SRT0, opacity words and the sampler descriptors. The underlying commands and replay are unchanged.

The launcher forwards the oak witness flag to the copied-save process. The generic reference launcher builds its own environment.

```powershell
& $python -m tools.native_scene.tree_capture.oak_color_report "$oak/orbit-oak-color"
```

The copied-save orbit issued 37 matched trunk and canopy pairs per frame at 1280 × 720 over frames 1379–1381. Each pair had a bit-identical grade coordinate, and the 37 visible stock world transforms retained their coordinates across all three frames. The fixture contains 32 distinct coordinates from 0.3722838163 to 0.4086635411. Twenty-eight pairs per frame joined the independently recorded mature-oak registered affine. All 84 joined pairs matched their source float bit for bit. Each color draw's vertex and fragment shape slots used the same address. Both LUT sampler contents matched the named tiled BNTX data. The canopy opacity sampler matched its format, extent, mip count and sampling state. The replay comparison could not fingerprint that texture's entire storage range.
