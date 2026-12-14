# Combined water waves and World AO recording

The combined build uses the locally verified 3.0.3 wave-marker v3 and World AO overlay with Gaussian support. It preserves AO's generated Base_0 geometry, selector source, marker accounting and replay expansion. The Gaussian replacement remains an independent opt-in.

AO records a tagged `CallList` for the placement span. It enters visible-list replay and can expand the original uniform-bind and child-call sequence. Water records its private opcode `0xfd` for the height and normal draws. It enters the ordinary per-command replay function and can reconstruct the original indexed draw. Both paths keep their shader, target, state and frame guards. At physical issue, a tagged water draw selects the water path or its own stock fallback. Other draws keep the AO, Gaussian and ordinary water checks.

The inputs share one capture state. The generator recognizes the two exact capture-header versions, selects the AO version with optional worker provenance, and relocates the water material guest source so it sees that same header. It checks the host patch points against the private source versions. The combined readback supports the water `R16F` power and `RG16F` fields alongside AO `RGBA16F` and `D32`. Their diagnostic snapshot identifiers are disjoint.

```powershell
$python = 'private/venv/Scripts/python.exe'
$root = 'private/native-water-ao-composite'
& $python -m tools.native_scene.water_capture.wave_ao_overlay --ao private/native-world-ao/gaussian-native-overlay/mapping.json --wave private/native-water-material/wave-marker-overlay-v3/mapping.json --output "$root/overlay-next"
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$root/overlay-next/mapping.json" --output "$root/player-next/wave-ao.exe"
& $python -m unittest tools.native_scene.water_capture.test_wave_ao_overlay
```

The paired runtime check uses the same private player and the same nonzero wave input in both copied saves. The world AO mode and water mode can also be selected independently when isolating a guard or fallback.

```powershell
$player = "$root/player-next/wave-ao.exe"
$native = "$root/walking-native-next"
$stock = "$root/walking-stock-next"
$env:NX_NATIVE_RIVER_WAVE_NONZERO = '1'
$env:NX_NATIVE_RIVER_WAVE_NATIVE = '1'
& $python -m tools.native_scene.water_capture.wave_ao_run --mode record --player $player --case $native
$env:NX_NATIVE_RIVER_WAVE_NATIVE = 'stock'
& $python -m tools.native_scene.water_capture.wave_ao_run --mode record-fallback --player $player --case $stock
& $python -m tools.native_scene.water_capture.verify_wave_record $native --expect native
& $python -m tools.native_scene.water_capture.verify_wave_record $stock --expect stock
& $python -m tools.native_scene.water_capture.verify_wave $native --expect native --stock-case $stock
& $python -m tools.native_scene.world_ao.verify_splice $stock $native --recorded
```

The local pair passed at source frame 1380 and replay frame 1381. Each run omitted 580 AO model binds, 580 AO child calls and two wave `DrawElements` calls from guest forwarding. The active run issued one AO draw for all 580 placements and two native wave draws. The forced-stock run expanded all 580 AO bind/call pairs and issued both original wave draws. The screen-water draw at `0x14bd924` used ordinary replay in both runs.

All five captured wave attachments matched across the pair, and each height and normal output matched its CPU reference bit for bit. AO verified the recorded placements against the authored geometry and compared each run to its own before-pass surfaces. Both runs had zero winning red, retained red, retained depth or other-channel mismatches and a maximum winning depth error of 5 ULP. All 119,153 jointly visible Base_0 pixels had identical depth across the pair. The full images differ, with 4,483 depth pixels already different before Base_0.

The successful cases are `private/native-water-ao-composite/walking-native` and `walking-stock` under the same root. The active case contains `world-ao-comparison.json`, `water-wave-pair.json` and `independent-comparison.json`.
