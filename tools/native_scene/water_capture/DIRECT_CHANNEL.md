# Direct viewer with water and World AO recording

The composition uses the existing headless scene publisher and standalone viewer. It retains the direct channel's live field placements, camera updates, resident scene publication and water producer. It adds the audited World AO recording cut to the field consumer and the audited river material observations to the live river unit. The AO material author unit is byte-identical after adding its two observers, so the composition can reuse its verified object. Water's two recorded markers and AO's tagged command-list marker retain their separate replay guards and stock fallbacks.

The existing headless publisher still runs guest submit and synchronization. This proof omits the qualified AO model binds and child calls and the two qualified wave draw forwards in one source frame. The verified AO window requires a capture sink, so the proof uses a separate three-frame `ao-wave-proof.raw` file for allocation identity and before/after evidence. The viewer receives the scene through the live channel and the source game creates no presentation swapchain, `scene.raw` or PPM output. Auxiliary attachment readbacks are retained in the proof case.

```powershell
$root = 'private/native-direct-wave-ao'
$player = "$root/player/native-direct-wave-ao.exe"
$python = 'private/venv/Scripts/python.exe'
# Use the existing package location if the active venv lacks cryptography.
$env:PYTHONPATH = (Resolve-Path 'private/port-acnh-engine/windows-c-relocated-20261121/worktree/ACNHRecomp/private/venv/Lib/site-packages').Path
& $python -m tools.native_scene.water_capture.direct_channel_overlay --output "$root/overlay"
& $python -m tools.native_scene.water_capture.direct_channel_link --overlay "$root/overlay" --output $player --plan
& $python -m tools.native_scene.water_capture.direct_channel_link --overlay "$root/overlay" --output $player
```

For a generated grass catalog, pass its original publisher mapping to `--external`. The generator accepts the pinned legacy and typed camera hooks and the pinned grass-edge publisher. It checks that the selected camera hook matches its handler and that the edge producer has matching atlas and stream fields. The generated player uses the selected catalog's live channel headers. The World AO and wave marker sources retain the same pins.

```powershell
& $python -m tools.native_scene.water_capture.direct_channel_overlay --external 'private/native-island-grass-normal/overlay/mapping.json' --output "$root/normal-overlay"
& $python -m tools.native_scene.water_capture.direct_channel_overlay --external 'private/native-island-grass-edge/overlay/mapping.json' --output "$root/edge-overlay"
```

Use `--grass-edge` on both cases to enable the optional typed grass edge. It selects the edge assets and a compatible standalone viewer, verifies the texture slots and source IDs, and exports the typed frame stream for the bounded proof. Both cases record the player, viewer and asset digests. `--viewer` can supply a private copy of the same viewer executable for the pair. Use the same `--clock` ISO date and time in both cases when testing a specific lighting phase.

```powershell
$edgePlayer = "$root/player/edge-audit.exe"
$edgeStock = "$root/edge-stock"
$edgeNative = "$root/edge-native"
& $python -m tools.native_scene.water_capture.direct_channel_link --overlay "$root/edge-overlay" --output $edgePlayer
& $python -m tools.native_scene.water_capture.direct_channel_run --grass-edge --player $edgePlayer --case $edgeStock --ao record-fallback --wave stock
& $python -m tools.native_scene.water_capture.direct_channel_run --grass-edge --player $edgePlayer --case $edgeNative --ao record --wave native --stock-case $edgeStock
```

The original full catalog and viewer remain the default proof profile.

The proof runs the pinned full catalog, with the same synthetic wave inputs in both modes, and checks that the standalone viewer displays every requested source. The AO check joins each replaced placement to its authored resource and compares the actual attachment transition with the independent CPU raster. The wave check verifies the actual recorded caller and physical issue and compares all five retained attachments across the active and forced-stock cases.

```powershell
$stock = "$root/walking-stock-next"
$native = "$root/walking-native-next"
& $python -m tools.native_scene.water_capture.direct_channel_run --player $player --case $stock --ao record-fallback --wave stock
& $python -m tools.native_scene.water_capture.direct_channel_run --player $player --case $native --ao record --wave native --stock-case $stock
```

Each case retains `native-channel.json`, the named AO sidecar, raw attachments and `combined-proof.json`. The adjacent viewer log contains the exact displayed source IDs and Vulkan validation output. The paired verifier checks the same player binary and catalog digest, both modes' wave output, and matching authored AO inputs. Full-resolution AO tolerance is judged on each run's own before/after surfaces so differences already present in the game-owned inputs remain visible.

In the local pair, each standalone viewer displayed source frames 1380–1382 with Vulkan validation enabled and zero busy channel slots. Both headless publisher runs omitted 580 AO model binds, 580 AO child calls and two wave `DrawElements` forwards at source 1380. Replay 1381 issued one native AO draw for the 580 placements and two native wave draws in the active case. The forced-stock case expanded all 580 AO pairs and issued both original wave draws. The screen-water draw at `0x14bd924` replayed ordinarily in both.

The five wave attachments matched byte for byte across the pair and the independent CPU height and normal outputs matched both GPU results. Both AO runs matched the independent transition with a maximum depth error of 5 ULP. The 4,624 cross-run D32 differences were already present before Base_0, and the difference count stayed the same after Base_0. The two successful cases are `private/native-direct-wave-ao/walking-stock-verified` and `walking-native` under the same root. The test used three viewer frames and one source frame of HLE omissions.

## Grass-edge combined proof

The same-player daytime pair is recorded under `private/native-direct-wave-ao/edge-stock` and `edge-native`. Both standalone viewers displayed source frames 1380–1382 with validation and zero busy channel slots. The exported streams carried edge texture slot 19 and ratio 0 for each frame. The stream digests differed across runs, and each stream's source IDs and edge fields passed inspection independently.

At source 1380 both cases omitted 580 AO binds, 580 AO child calls and two wave forwards. The native case issued one instanced AO draw and both native wave draws at replay 1381. The forced-stock case restored 580 pairs and both original wave draws there. All five wave attachments matched exactly across the pair. Each AO transition matched the independent raster with a maximum depth error of 5 ULP. Of the 4,642 D32 pixels that differed before Base_0, 4,641 still differed afterward, with no new mismatches.
