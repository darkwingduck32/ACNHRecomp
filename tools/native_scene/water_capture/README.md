# River surface capture

The optional overlay records ordinary river surface geometry for the ACNH 3.0.3 reference frame. Generate the regular terrain overlay first, then apply this overlay to the same **new private** output directory.

```powershell
py -m tools.native_scene.water_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --terrain-overlay private/<new-overlay>
```

The terrain capture settings and file header also apply to these rows. Capture generation verifies the main build ID and the instructions at each insertion point. No guest or runtime diagnostic changes are installed by this command.

| Kind | Fixed fields after frame | Payload |
| --- | --- | --- |
| 20 | water owner, record slot, publishing call site, copied matrix components per row | Three consecutive float32 vec4 rows at byte zero, copied from the worker stack after all three upload writes succeeded. |
| 21 | water owner, record slot, draw call site, mesh, NVN primitive, NVN index type | Original 40-byte accepted record followed by the index count as uint32. Subtype names the consumer class. |

The accepted record includes signed X/Z grid indices at bytes 8 and 12, float32 height at byte 16, active word at byte 20, class at byte 24, and selector at byte 28. The worker scans 10-unit tiles and checks occupancy and visibility before publishing. Each sibling render callback checks the record's class and selector before binding its mesh and drawing. The reader joins a draw to the latest earlier, same-frame publication at the same owner and slot, and validates that its transformation agrees with the accepted grid coordinates and height. Frame mismatch, unsupported surface classes and mesh layouts, and repeated placements are observable in the omissions.

The ordinary class and selector both equal zero. The verified initializer at guest `14b2d68` through `14b2e2c` writes the four unit square positions in the order in `surface.POSITIONS`. The initializer starting at `14b2e84` sets triangle strip primitive 5 and writes four uint32 indices 2, 0, 3, 1 to the draw mesh. Both resulting triangles point up in asset coordinates. With the worker's 10x horizontal matrix and actual height, the tile spans `[10*x, 10*x+10]` and `[10*z, 10*z+10]`. These are planar input triangles. Wave-texture displacement and the reference water material are separate renderer work.

`select_surface(capture)` returns accepted unique planar placements and omission counts. Use `RIVER_MESH` for their shared snapshot geometry. Historical shader-filtered evidence is independent validation of the ordinary mesh transform and indexed draw shape. A copied-save frame validated the ordinary placements against matching publications. Coverage for other field states can be read from the per-reason omission counts.

## Standalone water material

The live catalog identifies ordinary river tiles and authored coastal `mSeaWave` sections as water. The `NXSA` snapshot appends a table of mesh slots and water kinds to the existing geometry and texture layout. The typed scene stream supplies the original instance transforms, source frame ID, and evaluated outdoor light. The standalone renderer uses those inputs for world-space ripples and an approximate sky reflection. Sampled water motion is deterministic for a given source frame and stays continuous across tile boundaries.

## Full wave field

The material witness observed the ordinary river index strip in a 640 × 360 depth-writing pass with color writes disabled and in the 1280 × 720 main color pass. The main vertex shader samples a separate world field before deforming the surface. The main fragment samples the 256 × 256 wave normals plus the layered screen-water field, shadow, AO and scene inputs. This witness ties the planar producer to those two consumers.

The full 256 × 256 water field applies a four-neighbor height update to an RG16F history and an R16F injection plane. Both samplers use repeat addressing, and the observed offsets select exact one-texel steps. The next pass reads the exact produced RG16F height image and computes signed X/Y slope normals from symmetric differences. A center-aligned native compute shader writes the same packed half planes. It explicitly rounds finite values toward zero at each half store.

The ordinary copied-save run had clear history and injection at the selected frame. A separate diagnostic filled both inputs with a controlled nonzero pattern before the single observed stock pass. The CPU model and the native Vulkan compute shader each matched all 131,072 components in each output on both fixtures. The nonzero test exercised 11,468 injection values and 114,688 nonzero history components. Neither fixture covers the masked variant, the screen-water layered path or live ripple source generation.

```powershell
$root = 'private/native-water-material'
$case = "$root/walking-wave-synthetic"
$python = 'private/venv/Scripts/python.exe'
cmake -S tools/native_scene/water_capture -B "$root/vulkan-build" -G 'Visual Studio 17 2022' -A x64
cmake --build "$root/vulkan-build" --config Release
& $python -m tools.native_scene.water_capture.verify_wave $case --gpu-fixture "$case/field.nwf"
& "$root/vulkan-build/Release/native_wave_field.exe" "$case/field.nwf" "$case/native.rg16"
& $python -m tools.native_scene.water_capture.verify_wave $case --gpu-result "$case/native.rg16"
```

Generate the private observer with `material_overlay --wave-witness`. Run it with `material_run` and `NX_NATIVE_RIVER_WAVE_WITNESS=1`. The separate synthetic comparison also sets `NX_NATIVE_RIVER_WAVE_NONZERO=1` so the witness replaces the two sampled fields in the disposable local player for that one test.

## Same-pass replacement

Build the private player with `material_overlay --native-wave`. Add `NX_NATIVE_RIVER_WAVE_NATIVE=1` to enable the two host-authored image draws in the selected replay slot or use `NX_NATIVE_RIVER_WAVE_NATIVE=stock` to force the prepared stock draw. The replacement checks the stock shader pair, fullscreen geometry and UV correspondence, view and repeat sampler, one-texel constants, currently bound attachments, full viewport and color write state. Any failure reaches the original draw. The host-native passes fetch texels from the resolved images and write the two RG16F components directly. They use the independent compute proof's arithmetic and half conversion.

On the same copied-save nonzero inputs, both draws passed all guards in native and forced-stock runs. The raw input and destination images matched bit for bit across both runs, including the exact height image taken as the normal input. The selected frame still runs the upstream guest scene and records the original fullscreen calls.

```powershell
& $python -m tools.native_scene.water_capture.verify_wave "$root/walking-wave-native" --expect native --stock-case "$root/walking-wave-forced"
```
