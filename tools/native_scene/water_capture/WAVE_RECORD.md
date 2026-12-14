# Water wave recording marker

The private 3.0.3 overlay specializes the direct `DrawElements` call for the full height field at `0x14ca194` and the full normal field at `0x14ca5a8`. The recorded caller sites are `0x14ca198` and `0x14ca5ac`. The screen-water draw at `0x14bd920` uses its original guest code.

The optional forwarder checks the actual HLE thunk, selected source frame and indexed-quad arguments. It admits one height and one normal draw in order from the same command buffer. Each records a distinct host opcode with the original primitive, index type, index count and index GPU address. Recording still flushes a pending uniform bind in order and accounts for one logical draw. Accepted markers omit the original `DrawElements` HLE call.

The marker stays in its containing command list. Ordered replay checks the recording frame, list handle and incarnation epoch and admits the pair once. Common Vulkan setup still resolves the bound inputs. The issuing draw checks the corresponding vertex and fragment programs, then uses the existing shape, target, sampler and shader-data guards. Scope failures reconstruct the original indexed command for replay. A late failure or forced-stock mode issues its original indexed arguments using the already prepared stock state. The marker preserves the existing texture and water material witnesses.

```powershell
$python = 'private/venv/Scripts/python.exe'
$root = 'private/native-water-material'
& $python -m tools.native_scene.water_capture.wave_record_overlay --parent "$root/witness-overlay-v8/mapping.json" --output "$root/wave-marker-next"
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$root/wave-marker-next/mapping.json" --output "$root/wave-marker-player/witness.exe"
& $python -m unittest tools.native_scene.water_capture.test_wave_record_overlay
```

`verify_wave_record` verifies both omitted HLE calls and the actual native or stock issue per case. `verify_wave` compares the attachment contents against the independent CPU model and the same executable's forced-stock run. The commands use new copied-save cases and the existing synthetic wave inputs.

```powershell
$env:NX_NATIVE_RIVER_WAVE_WITNESS = '1'
$env:NX_NATIVE_RIVER_WAVE_NONZERO = '1'
$env:NX_NATIVE_RIVER_WAVE_ORIGIN = '1'
$player = "$root/wave-marker-player/witness.exe"
$native = "$root/walking-wave-marker-native-next"
$stock = "$root/walking-wave-marker-stock-next"
$env:NX_NATIVE_RIVER_WAVE_NATIVE = '1'
& $python -m tools.native_scene.water_capture.wave_record_run --player $player --case $native --frame 1380 --walk-before 18
$env:NX_NATIVE_RIVER_WAVE_NATIVE = 'stock'
& $python -m tools.native_scene.water_capture.wave_record_run --player $player --case $stock --frame 1380 --walk-before 18
& $python -m tools.native_scene.water_capture.verify_wave_record $native --frame 1380 --expect native
& $python -m tools.native_scene.water_capture.verify_wave_record $stock --frame 1380 --expect stock
& $python -m tools.native_scene.water_capture.verify_wave $native --expect native --stock-case $stock
```

The local paired run used the same executable and copied save for both modes. The markers omitted two `DrawElements` HLE calls at source frame 1380 in each mode. Replay frame 1381 issued both native draws in the active run and both original draws in the forced-stock control. Both logs show the screen-water draw at `0x14bd924` in ordinary replay, including its shared normal fragment shader.

The five captured source, intermediate and destination attachments were byte-identical across the pair. All 131,072 half values in each height and each normal output matched the independent CPU model exactly. The height digest starts `455d30c1` and the normal digest starts `377c260e`. The successful cases are `private/native-water-material/walking-wave-marker-native` and `walking-wave-marker-stock` under the same root. The active case contains `same-player-comparison.json` and both contain `marker-proof.json`.

## Source data before encoding

The source observer joins both verified fullscreen vertices and index arguments to the same wave owner and command buffer. At source 1380, their fragment bank 0 bindings each held 64 bytes and entered the NVN bind at caller `0x14575cc`. The first eight float words for each stage matched the corresponding active replay binding exactly. `wave_sources` verifies these joins and reports the source addresses, viewport-step constants and quad vertices. [Water material capture](README.md)
