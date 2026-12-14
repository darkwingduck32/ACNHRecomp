# Static tree capture

The diagnostic observes rigid oak and cedar model roots after the game's SkeletonObj world-matrix evaluator at guest `38d6dac`. It verifies the G3D ModelObj's FMDL resource and selects an exact maturity name. It records a copy of the resource name and the one-bone world transform while the object is live. The subtype identifies whether the synchronous component publisher at `63c208` led to the evaluation.

| Kind | Subtype | Fixed fields | Payload |
| --- | --- | --- | --- |
| 60 | 0 generic, 1 component publisher | Model wrapper, FMDL, SkeletonObj, evaluator site, publisher component, publisher model root | 64-byte padded column-major bone transform, then the zero-terminated FMDL name |
| 61 | 0 | None | Per-frame limit exceeded |
| 62 | 0 | Foreground record, registered slot, item ID, update site, slot index, slot state | Cell at byte 0, requested XYZ at byte 16, registered XYZ at byte 36, remaining diagnostic fields through byte 87 |
| 63 | 0 | Update site | Multiple foreground owners observed |
| 64 | 0 | Same pairing fields as kind 62 | Slot's three row-major world vec4s, followed by its scale field |

The probe is gated to the three requested frames and permits up to 4,096 tree rows per frame. Capture rows certify evaluated world transforms. A tree can also have an evaluated transform outside the camera's view.

Append the tree probe to a new private reference overlay. The tree step can compose with the house overlay.

```powershell
py -m tools.native_scene.tree_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --terrain-overlay private/<new-overlay>
```

`selection.select_trees(capture)` selects stable per-model transforms from the requested frame. `selection.read_trunk(game_root, name)` loads the exact authored rigid mesh and texture references. All five oak and five cedar maturity trunk positions, indices and UVs matched between the stock ROMFS and the reconstructed camera-mod archives in the copied-save fixture.

The generic evaluator yielded no rigid oak or cedar rows in the first copied-save orbit. The separate foreground probe observes rooted items at `10d79e0`, where native selection exposes the current foreground owner and pool. It checks slot state, item ID and cell against the owning record before copying the registered position and native affine that `10cc92c` writes to the slot. `selection.tree_labels(game_root)` resolves the numeric item ID through the local authored `FgMainParam.bcsv`, and `selection.select_foreground(capture, labels)` pairs the observations in the selected frame. Older kind 62 rows provide placement without the affine. Visual-model coverage still requires independent evidence.

The copied-save orbit produced 19 paired mature oak observations with unit scale in each of three adjacent frames. A foreground oak's measured root projected within two pixels of the bark centroid in the same-frame reference. Its native affine and authored `PltTreeOak4` trunk produced one 814-triangle instance in the snapshot. `selection.load_tree_trunks(capture, game_root, cells=...)` requires an explicit visible-cell selection and a matching, rigid affine with unit slot scale.

Trunk geometry covers the rigid opaque oak and cedar sections. The preview uses flat bark. Cut stumps, palm opacity and animated skinned variants require additional material or pose support.

## Mature oak canopy

`canopy.read_canopy(archive)` reads both rigid `PltTreeOak4` leaf sections and checks their FMAT state. The authored passes draw both faces, write depth, compare depth with less-or-equal, and retain fragments with alpha greater than or equal to 0.5. Their opacity and grayscale albedo both use UV0. Standard foliage lighting, normal and mix maps, shadows, and motion are outside this preview.

The stock archive has 596 front and 153 back triangles. The camera-reconstructed archive has 2,446 front triangles and an empty back mesh. Use the archive loaded by the reference when comparing coverage. Both archives have identical leaf map bytes.

`canopy.load_canopy_maps(archive, untiler, sections)` decodes independent base mips. Opacity is 256 × 256 BC4 UNORM with nine authored mips. Grayscale albedo is 128 × 128 BC4 UNORM with eight authored mips. The shared color lookup is 256 × 48 RGBA8 sRGB with one mip. The stock shader lookup and validated per-tree grade source are described in [Mature oak color lookup](OAK_COLOR.md).

`canopy.load_canopy_preview(archive, untiler)` returns meshes with local texture slots, textures, and a report. It preserves each opacity texel in alpha and bilinearly resamples grayscale into RGB on the opacity grid. This gives a neutral preview without applying the seasonal lookup.


### Combined actor orbit

On frame 1380 of the composed copied-save capture, sixteen mature oaks had exact unit-scale registered transforms. Eight intersected the active reference crop. Root coordinates below are pixels in its 1067 by 600 image, and bark and crown evidence refers to the original renderer's screenshot.

| Cell | Projected root | Reference evidence |
| --- | ---: | --- |
| (58, 120) | (284.5, 53.0) | Top-clipped crown and bark behind the left tree |
| (72, 120) | (525.0, 61.1) | Top-clipped crown and exposed bark beside white flowers |
| (80, 120) | (686.6, 99.8) | Crown behind the chimney and exposed right edge of bark |
| (92, 122) | (953.1, 192.4) | Right-side crown and exposed bark near river |
| (58, 126) | (216.7, 111.9) | Upper-left crown and exposed bark at the beach edge |
| (70, 126) | (427.8, 117.8) | Crown and bark left of the house roof |
| (68, 136) | (260.1, 241.2) | Foreground-left crown and exposed bark |
| (72, 150) | (99.6, 566.5) | Bottom-left crown, bark partially obscured by the clock |

Normalized output uses one shared trunk and one shared nonempty reconstructed canopy, each instanced eight times. The trunk preview uses authored UV0 BC4 grayscale base mip. Canopy uses the authored grayscale and opacity maps. Seasonal bark and leaf colors remain outside the neutral preview.

The optional raw-free foreground observer runs at the same registered pool callback as the raw probe. Generate it over a private live terrain overlay using `tree_capture.overlay --live`. The observer recognizes authored item 60000, copies rigid unit-scale transforms with matching registered translation, and publishes only the current frame. Multiple owners or conflicting slot data invalidate that frame. `native_tree_live::append` adds rigid instances for the supplied mesh range when `NX_NATIVE_SCENE_LIVE_OAKS=1`. `tree_capture.live_assets.append_oak_catalog` appends the matching immutable meshes and neutral textures and returns their first mesh slot and count.
