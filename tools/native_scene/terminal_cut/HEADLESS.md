# Terminal draw in the external-channel headless source

The direct-channel case at `private/native-island-direct-channel/headless-121` accepted all 121 source IDs from 1378 through 1498. The source recorded zero game swapchain creations. Its external viewer consumed the typed scene stream. Window-image consumers require a separate trace.

The displayed control and the private headless walking witness resolved one terminal recorder return address `0x384a400`, vertex `b157817611dd7497`, fragment `926c63b0b9b0a7b6`, six indices, one instance and one RGBA8 window color attachment. The underlying allocation is RGBA8 UNORM. The draw uses the sRGB render-target view (NVN `0x38`, Vulkan `0x2b`), mip and layer zero, and leaves depth and stencil unattached. Acquisition at `0x37b92cc` and queue-present at `0x3b0ef4c` rotate three 1600×900 images from one pool. Their storage comprises three consecutive `0x870000` byte ranges.

## Admission

| Requirement | Current evidence |
| --- | --- |
| Terminal pixels have no host reader | The closed-input runner explicitly sets `NX_HEADLESS=1`, `NX_LIVE=0` and `NX_FRAMEGEN=0`. Feature guards reject timed present tests, dumps, snapshots, visible output and asynchronous or merged replay. The bounded test directory receives no external file requests during the run. The guard also checks for currently present `dump_frames` and `snap_draws` files and rejects a previously observed live snapshot request. |
| The resolved window image has no traced consumer | The observer follows sampled graphics and compute views, storage aliases, candidate texture copies and storage images, and explicit texture-to-buffer, JPEG and album paths. The window closes after the stock path draws into the same three incarnations again in replays 1383–1385. |
| The exact preceding source was admitted | The private publisher notes a receipt only after the shared-memory write succeeds with the pinned catalog SHA-256. Each candidate reads its own predecessor's atomic receipt. A send from a different frame cannot replace it. The independent viewer confirms every ID reached a successful present. |
| The original draw is available on any runtime miss | The guard runs beside the original Vulkan indexed call after replay resolves its open pass and bound images. Everything needed by the stock issue is already in scope, including its original resources and original ordered command. |

## Replay boundary

The existing recording witness tags the ordinary indexed command after the opening `0x37b8e3c` counter in the same buffer. The physical issue guard matches the program pair, topology, counts, zero bases, current acquisition, open render pass, resolved attachment, viewport, mask, raster state and bound sampled view. A qualified replay skips only its `p_vkCmdDrawIndexed` call. The original guest command remains in the list. Clears, descriptor resolution, image transitions, the closing `0x37b8f64` counter, GPU submission, fences, the acquisition index and signal, and queue pacing proceed normally. Timestamp values still reflect elapsed work. Recording-time removal would require the same resolved-resource admission before replay or a reversible token containing the original ordered replay action.

The headless audit checks whether each exact source publication is logged before the opening counter as well as before physical issue. Publication preceded the opening counter at all three terminal-only cut frames. In the combined recheck it preceded the counter at 1381 and 1382, and 1380 had no predecessor. The publication is therefore available before the candidate draw records in those measured frames. The counter order supplies no earlier proof of the resolved attachment or pending readbacks. The combined guard still needed the stock draw at 1381.

The framework callback at `0x37b8f40` has multiple owners, including a transfer path. The exact indexed issue is the eligible operation. Headless readbacks need that stock output when active.

Terminal pixels can survive the end of a short cut window. Close the consumer observation only after all touched window storage has been refreshed by the stock path or retired. Scope image comparisons to the same guest texture, resolved image, storage allocation generation and subresource. CPU validation can compare acquire and fence order, counter producer/reader joins, copy destinations, and stable compute-writeback signatures across stock and candidate controls.

## Local walking proof

The paired walking case used the same private player binary and standalone viewer in both modes. All ten typed source IDs 1378–1387 reached the viewer in order with Vulkan synchronization validation enabled. The source created no game swapchain. The qualified run skipped the three indexed issues at replays 1380–1382 after exact predecessor receipts for 1379–1381. Forced stock issued all three. In each run the observer also saw the normal acquire, closing counter, fence and queue-present path. The attachment view, indexed type, viewport depth range and capture policy flags matched.

In the seven-frame feedback window both runs recorded 580 counter writes and origins, 28 timestamp reads, seven acquisition and fence rows, and 60 compute writeback retirement rows. The clock reducer joined 24 reads to identical producer stages and chronology. Four reads at the opening boundary refer to reports completed before the trace. Replay 1383, 1384 and 1385 each restored one exact candidate image through the stock pass. The graphics, compute and transfer observations found zero readers of those three images or their storage aliases. The same-player pair matched all 45 scoped compute sample signatures, nine missing-binding signatures, 16 graphics-ancestor signatures and 42 storage alias signatures.

Compute writeback contents varied between independent stock controls. Only three unchanged empty writeback ranges were stable across both controls, and the cut matched all three. This establishes frame delivery, exact terminal issue counts, clock and fence ordering, and reader closure for this scripted case. A wider gameplay cut still needs a broader reader contract and equivalent control data. The private evidence lives under `private/native-render-feedback/terminal-cut/headless-cut-composed` in `qualified-retrial`, `forced-stock-retrial`, `feedback-compare.json` and `counter-clock-compare.json`.

## Reproducing the proof

The bounded headless overlay joins the recorded call, physical issue, actual acquisition and the headless present input. It observes the already-computed dump decision and frame generation state without polling twice. The feedback additions record sampled graphics/compute allocation ranges, candidate storage-image uses and source images of texture-to-texture copies. Candidate copies are logged after image resolution, which can include later rejected copy regions. The report treats candidates as conservative dependencies. The existing feedback tracks explicit copy-to-buffer, JPEG and album paths.

Use the ordinary external-channel launcher arguments with `run_headless_audit` in place of `presentation_capture.run`, keeping `--headless-source` and the standalone viewer. The default observes terminal issue over replays 1380–1382. An exact bounded candidate uses `NX_TERMINAL_HEADLESS_CUT=1` with the pinned geographic minimap catalog. The same executable accepts `NX_TERMINAL_HEADLESS_CUT=force-stock` for the control. The stock draw is the default. The resource graph extends one frame earlier and one texture-ring turn later.

```powershell
$python = 'private/venv/Scripts/python.exe'
$root = 'private/native-render-feedback/terminal-cut'
& $python -m tools.native_scene.terminal_cut.headless_audit private/native-island-direct-channel/headless-121 --displayed-feedback private/native-render-feedback/graphics-graph/walking/stdout.log
& $python -m tools.native_scene.terminal_cut.headless_overlay --presentation-overlay private/native-island-direct-channel/overlay --output "$root/headless-audit-composed"
& $python -m tools.native_scene.terminal_cut.headless_cut_overlay --observer "$root/headless-audit-composed" --presentation-overlay private/native-island-direct-channel/overlay --output "$root/headless-cut-composed"
& $python private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$root/headless-cut-composed/mapping.json" --output "$root/headless-cut-composed/headless-terminal-cut.exe"
# Run the guarded and forced-stock cases through run_headless_audit before analyzing them.
& $python -m tools.native_scene.terminal_cut.headless_audit "$root/headless-cut-composed/qualified-retrial" --witness 1380 1382 --require-outcome qualified
& $python -m tools.native_scene.terminal_cut.headless_audit "$root/headless-cut-composed/forced-stock-retrial" --witness 1380 1382 --require-outcome forced
```

## Combined AO and wave proof

The separate composite overlays the terminal hooks on the previously tested direct-channel AO and wave player. The AO child-call marker, wave markers and terminal indexed command retain their own fallback branches. AO and wave replace guest recording on authored source 1380 and issue replacements on replay 1381. The terminal experiment still only controls the physical indexed issue. The direct viewer starts at 1380, so the first terminal opportunity has no predecessor receipt. The terminal guard can also select stock while a proof snapshot is pending.

The combined launcher keeps ordinary dump polling, raw snapshots and frame generation off. The AO probe keeps its dedicated tags. The wave probe writes raw bytes only for its five existing 256×256 float attachments. The observer records each proof snapshot's source image and checks it against the three window images and their storage aliases. It records graphics destinations at the actual draw issue, before the AO or wave witness can close the pass.

Both local runs presented every typed source frame 1380–1389 with viewer synchronization validation enabled and zero source swapchains. The active source omitted 580 AO model binds, 580 AO child calls and two wave `DrawElements` forwards at frame 1380. Replay 1381 issued one native AO draw and two native wave draws. The control replayed all 580 original AO pairs and both wave draws. All five wave attachments matched across runs byte for byte. Both AO transitions matched the independent CPU proof to 5 ULP in depth, and the authored uniforms and placements matched across runs.

The active terminal guard kept the stock draw at 1380 for the missing predecessor and at 1381 while the proof snapshots were pending. It skipped one Vulkan indexed issue at 1382. The same-player control issued all three. Each run traced seven AO and five wave snapshots to upstream allocations disjoint from the terminal ring. The stock path refreshed all three window slots at 1383–1385. The seven acquisition and fence rows and all 24 normalized clock joins agreed between runs.

The scoped compute sample signatures matched. Some upstream graphics ancestry already differed in replay 1381 while the terminal path still issued stock. Nine later `4555c303bfd60e49` writeback ranges had sizes of 48 bytes in the control and 64 bytes in the active run. The combined proof establishes guard behavior, attachment transitions and terminal reader closure for the scripted scope. Complete equivalence of upstream feedback remains open.

```powershell
$combined = "$root/wave-ao-terminal-proof"
$player = "$combined/wave-ao-terminal.exe"
& $python -m tools.native_scene.terminal_cut.wave_ao_overlay --output $combined
& $python private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$combined/mapping.json" --output $player
$env:PYTHONPATH = (Resolve-Path 'private/port-acnh-engine/windows-c-relocated-20261121/worktree/ACNHRecomp/private/venv/Lib/site-packages').Path
& $python -m tools.native_scene.terminal_cut.wave_ao_run --case "$combined/stock" --player $player --mode stock
& $python -m tools.native_scene.terminal_cut.wave_ao_run --case "$combined/native" --player $player --mode native --stock-case "$combined/stock"
```

## Record-time final-copy replacement

The optional recording overlay intercepts the exact terminal `DrawElements` dispatch at return site `0x384a400`. It checks the opening counter's frame and command buffer, the preceding source receipt, and the original HLE target and arguments. An admitted dispatch records a terminal marker carrying the stock index source, type, and resource epoch. The marker stays in its original order relative to all surrounding commands. Replay verifies its frame, list epoch and scope before letting the physical issue guard skip the draw. The stock draw path reconstructs the original indexed operation for forced stock and when any guard rejects the cut.

The same-player control and native run each replaced the guest recorder call at frames 1381 and 1382. Frame 1380 kept the original recorder call because it lacked the preceding source receipt. Forced stock issued both reconstructed draws. The active run reconstructed and issued the frame 1381 draw while proof snapshots were pending, then skipped physical issue at 1382. Both viewers presented all ten typed frames. The audit joins the source receipt, original counter, marker, replayed index address, and physical issue decision. Resource closure and the older AO and wave checks remain part of the same proof.

An additional run of the same binary forced stock with the recording overlay disabled. It matched the marker fallback run's terminal raster and attachment state, AO inputs, and all five wave attachments. Both viewers presented all ten source frames with Vulkan synchronization validation enabled. The private paired evidence is `private/native-render-feedback/terminal-cut/recording-marker-v2/forced-stock-comparison.json`.

In recording-only mode, the marker still enters replay's draw setup for the existing Vulkan state, timing, and fallback behavior.

```powershell
$recorded = "$root/recording-marker"
$recordedPlayer = "$recorded/terminal-marker.exe"
& $python -m tools.native_scene.terminal_cut.record_overlay --parent $combined --output $recorded
& $python private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$recorded/mapping.json" --output $recordedPlayer
& $python -m tools.native_scene.terminal_cut.wave_ao_run --case "$recorded/stock" --player $recordedPlayer --mode stock --record-terminal
& $python -m tools.native_scene.terminal_cut.wave_ao_run --case "$recorded/native" --player $recordedPlayer --mode native --record-terminal --stock-case "$recorded/stock"
& $python -m tools.native_scene.terminal_cut.wave_ao_run --case "$recorded/stock-unmarked" --player $recordedPlayer --mode stock
```

## Final copy retired before draw setup

The replay retirement overlay checks the admitted marker, current program and read-only shader bindings, acquired image, raster state, source layout and pending clears before generic draw setup. A successful retirement keeps the target pass and clear ordering and accounts for the logical draw. It skips graphics pipeline and descriptor setup, vertex and index staging, and the physical draw. A rejected retirement follows the reconstructed stock path.

In the same-player desktop pair, the native case entered stock draw setup at 1380 and 1381, then retired 1382 before stock setup. The control entered stock setup at all three frames. Both viewers presented all ten source IDs under Vulkan synchronization validation. The seven acquisition and fence rows, 580 counter origins, 28 counter reads, 24 normalized clock joins, and five stock wave attachments matched their scoped checks. Some upstream resource ancestry and storage alias signatures still differed between runs. [Record-time and physical cut scope](README.md)

```powershell
$retired = "$root/replay-retire"
$retiredPlayer = "$retired/terminal-retire.exe"
& $python -m tools.native_scene.terminal_cut.retire_overlay --parent $recorded --output $retired
& $python private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping "$retired/mapping.json" --output $retiredPlayer
& $python -m tools.native_scene.terminal_cut.wave_ao_run --case "$retired/stock" --player $retiredPlayer --mode stock --retire-terminal
& $python -m tools.native_scene.terminal_cut.wave_ao_run --case "$retired/native" --player $retiredPlayer --mode native --retire-terminal --stock-case "$retired/stock"
```
