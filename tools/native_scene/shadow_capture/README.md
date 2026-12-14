# Outdoor directional shadow

The 3.0.3 archive `Env/GameEnv.szs/GameEnv.genvb/env.bgsdw` selects `DirectionalLight` with `light_name=Main`. The pinned code at `main+0x39af564` through `0x39af5e0` selects a 12-byte table entry, normalizes the direction and passes it to the shadow rig. The measured direction is `(-0.40065259, -0.69337845, -0.59891886)`, the exact negation of the active view's third axis.

At `main+0x39cd0fc`, the active caller `main+0x39ce504` has written a row-major 3×4 view at rig offset `0x270` and a row-major 4×4 projection at `0x2a0`. The other two observed callers supply intermediate projections. The active W row includes light-view Y. All 28 matrix words match the stock rigid terrain vertex constant buffer c[3] at offsets `0` and `0x70`. Walking replay frames 1381 and 1382 use the exact matrices authored in source frames 1380 and 1381. Their current authors write different matrices and can overlap replay using the preceding source's data.

## Raster and caster scope

The pass clears a single-sample 1536×1536 D16_UNORM image to 1 and stores mip and layer zero. It uses a full negative-height viewport and full scissor, minus-one-to-one clip volume, depth clamp, back-face culling, counterclockwise front, depth compare LESS, depth writes and depth bias of 30 units and slope factor 3 with clamp 0.

The observed rigid `park_uber` pair is vertex `5785f1109a687224` and fragment `9defa7b050d05f3b`. Its vertex path applies the model matrix, authored cosine waves and `DrumIntensity * DrumOffset` along Z, followed by the separate view and projection. Y remains the modeled world Y before the shadow view. `opaque_shadow.vert` accepts these typed camera and deformation values plus per-instance model rows.

At replay frame 1381, all 1,018 selector-9 Base_0 placements join issued stock draws by transform, exact six indices and exact four authored vertex positions. They are contiguous and account for 57.2% of the 1,780 draws. The next replay contains 1,018 Base_0 draws out of 1,781. Eight `FldUnitCliff/Cliff7A_0/GrassB__mGrass` draws and 42 `FldUnitRiver/River8A_0/River__mRiver` draws use the same shader pair and independently matched mesh and transform data. They are separate candidates for a larger proof. Larger cliff shapes and the separately authored house roof require their own geometry and draw joins.

The six-frame walking feedback graph shows 58 distinct graphics descriptor edges per frame reading the D16 image. Of those, 53 reach the main color target and five reach a same-size depth-only target. The graph has zero traced compute reads. The D16 storage overlaps later bloom allocations, and every observed shadow read precedes the bloom seed.

## Standalone proof

One instanced Vulkan draw matched the 1,018-draw stock-shader oracle at every D16 texel on two moving fixtures with synchronization validation enabled. The targets covered 916,806 and 919,500 non-clear texels. The outputs contain 2,359,296 packed little-endian D16 words each. The proof compares the admitted roster. The other draws, shadow sampling and world material application require separate verification.

```powershell
$python = 'private/venv/Scripts/python.exe'
$shadow = 'private/native-shadow-capture'
& $python -m tools.native_scene.shadow_capture.overlay --base private/native-island-stream/overlay --output "$shadow/overlay"
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$shadow/overlay/mapping.json" --output "$shadow/shadow-probe.exe"
$env:NX_SHADOWS = 'on'
$env:NX_DRAW_MERGE = '0'
& $python -m tools.native_scene.reference_capture.run --player "$shadow/shadow-probe.exe" --case "$shadow/orbit-walking" --frame 1381 --yaw 24 --pitch 12 --zoom 1.2 --walk-before 18
& $python -m tools.native_scene.shadow_capture.witness "$shadow/orbit-walking/scene.raw" --game private/game --fixture "$shadow/fixture-moving"
private/venv/Scripts/cmake.exe -S tools/native_scene/shadow_capture -B "$shadow/build"
private/venv/Scripts/cmake.exe --build "$shadow/build" --config Release
$spirv = "$shadow/orbit-walking/spirv"
& "$shadow/build/Release/native_shadow_proof.exe" "$shadow/fixture-moving" "$spirv/5785f1109a687224.spv" "$spirv/9defa7b050d05f3b.spv" "$shadow/proof-1381"
```

## Typed source sidecar

The opt-in `--typed` overlay reads the completed Base_0 node at `main+0x146b030`, before list insertion. It pins the dense node address to its allocation index and uses exact archive and model identity. The primary selector-9 flag is bit `0x80` at `node+0x18`, sourced from the second original visibility byte at `main+0x146af20–0x146af28`. An admitted node must also have the secondary byte at `node+0x2c` set. A candidate whose outcome could depend on the downstream optional bank gate is rejected conservatively. The feed owns copies of the 3×4 transforms and seals a frame only after the enrolled casters, directional camera and Drum agree. It seals at outdoor pass entry before existing color frame publication.

The sidecar records three consecutive source frames. Its little-endian `NST1` header contains the frame count and first source ID. Each frame contains its ID, selected and enrolled counts, light, view, projection, wave, Drum and the selected transforms in dense node order. It carries no guest pointers, native commands or replay fields. The same reader can make a standalone fixture from the sidecar alone. The optional stock argument performs an independent byte-level roster and camera join.

Walking source frames 1379–1381 each enrolled 1,174 Base_0 placements and published 1,018 casters. Across stock replays 1380–1382, the 1,018 transforms match as exact byte multisets. Each camera matches the corresponding replay and differs from that replay's current-frame author. The wave and the two Drum values used by the rigid shadow shader also match exactly. Dense enqueue order differs from the stock issue order. The verified group writes depth only. The sidecar-only fixture produced the same snapshot and camera bytes as the sidecar with independent replay verification enabled.

```powershell
& $python -m tools.native_scene.shadow_capture.overlay --base private/native-island-stream/overlay --output "$shadow/overlay-typed" --typed
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$shadow/overlay-typed/mapping.json" --output "$shadow/shadow-typed.exe"
& $python -m tools.native_scene.shadow_capture.run_typed --player "$shadow/shadow-typed.exe" --case "$shadow/orbit-typed-corrected"
& $python -m tools.native_scene.shadow_capture.verify_feed "$shadow/orbit-typed-corrected/shadow-source.nst" --stock "$shadow/orbit-typed-corrected/scene.raw" --romfs private/game/romfs --source 1380 --fixture "$shadow/fixture-typed-1380"
& $python -m tools.native_scene.shadow_capture.caster_groups "$shadow/orbit-walking/scene.raw" --romfs private/game/romfs
```
