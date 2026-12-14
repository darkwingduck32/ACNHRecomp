# Terminal window copy

The six-frame walking feedback trace rotates three window textures at guest acquisition site `0x37b92cc`. The last render pass in each replay opens one 1600 × 900 RGBA8 UNORM color attachment at mip 0 and layer 0. The acquisition index and attachment identity agree on both turns of the ring.

| Window index | Guest texture | Vulkan image in the trace | Offset in the window pool |
| ---: | --- | --- | --- |
| 0 | `0x5004c32020` | `0x3e972ad0` | `0x0` |
| 1 | `0x5004c320c0` | `0x3e9766d0` | `0x870000` |
| 2 | `0x5004c32160` | `0x3e975ad0` | `0x10e0000` |

The terminal edge uses fragment `926c63b0b9b0a7b6` and source Vulkan image `0x3e9724d0` in all six frames. A separate draw trace identifies vertex `b157817611dd7497`, six indexed elements, one instance, and a single color target without depth. The fragment takes one sample and writes its RGBA unchanged. The vertex and fragment shaders have no storage writes. Their pair also exists in general AGL texture programs. The same shader hash on an intermediate target does not qualify.

The three window allocations each span `0x870000` bytes in one pool and are disjoint. The observed window images have no later or earlier graphics or compute reads in either ring turn. The capture includes no explicit texture copies, album reads, or JPEG handoffs. The graph deduplicates reads, so a single edge does not count draw calls. The storage comparison covers the images observed by this trace.

```powershell
$python = 'private/venv/Scripts/python.exe'
$root = 'private/native-render-feedback/terminal-cut'
& $python -m tools.native_scene.terminal_cut.report private/native-render-feedback/graphics-graph/walking/stdout.log
```

## Observe the recording and submission boundary

The display routine starts the terminal list's counter at `0x37b8e38`. It runs a virtual callback at `0x37b8f40` before the final timestamp at `0x37b8f60` and the end-recording call at `0x37b8f7c`. The virtual callback has multiple possible owners. One owner selected by the fallback branch implements a texture transfer. The callback's presence does not establish that it only records the final color draw.

The observer keys on the opening terminal counter and tags matching indexed draw commands in the same recording buffer and frame. Its ordered issue log qualifies the exact two shaders, the window texture flag, target size, six indices, one color attachment, and absent depth. Acquisition, present queue, and GPU present-input records expose the actual texture and incarnation. An issue record includes the exact draw-recording return address when the opening-counter witness matched. A zero origin indicates that the terminal draw was not recorded through the expected buffer. The observer adds provenance to unused indexed-draw command fields and leaves ordinary drawing enabled.

```powershell
& $python -m tools.native_scene.terminal_cut.overlay --output "$root/overlay"
& $python tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$root/overlay/mapping.json" --output "$root/player/terminal-witness.exe"
& $python -m tools.native_scene.terminal_cut.run --player "$root/player/terminal-witness.exe" --case "$root/walking-next" --first 1378 --last 1383 --walk-before 18
& $python -m tools.native_scene.terminal_cut.report --witness "$root/walking-witness/stdout.log"
```

The copied-save desktop witness recorded one actual indexed draw on each replay frame 1378–1383. Every draw came from `0x384a3fc` with return address `0x384a400`. In every case the draw targeted the exact acquired guest texture and resolved to the same Vulkan image later passed to the host presenter. The queue-present caller was `0x3b0ef4c`. The three attachments kept their identity over both ring turns. The source GPU address, source Vulkan image, and submitted index address repeated across the six frames. The target mip and layer were zero and the color mask was RGBA.

The first launch supplied the full draw and present witness and the center stock PPM. The generic reference launcher waited for a guest scene capture that this runtime-only binary does not produce. The dedicated runner above uses the ordinary present count and validates the complete witness after closing the copied-save process.

Pass `--presentation-overlay` when generating over an early native presentation player. The generator preserves its guest units and wraps its private Vulkan present unit. Its additional `terminal-readiness` rows independently sample both prepared IDs at the exact draw recording, at physical replay, and before resolving the present input. An unstable pair is reported as unavailable. Run this player through `terminal_cut.run_ready` with ordinary early-presentation arguments. This mode logs the stock raster state and still emits every stock draw.

The background, queue-ordered profile completed all three native sources on the local desktop. At replay frames 1380–1382, the source for the following present was already ready when the guest recorded the draw, when the runtime issued it, and when the presenter selected its input. All nine readiness observations joined to the respective successful native present. The stock raster used viewport `(0,600,1067,-600)`, scissor `(0,0,1067,600)`, and a 1280 × 720 source with clamp-to-edge U and V, linear filtering within and between mips, and linear magnification. The separate guest window crop before runtime scaling was `(0,0,1280,720)`.

```powershell
& $python -m tools.native_scene.terminal_cut.report --readiness "$root/walking-ready/stdout.log"
```

## Guarded cut

Start with a single stock draw token. Keep the original command and its full draw state available on every guard miss. Qualify the exact recording site from the witness, ordered replay, the acquired window and texture incarnation, the source image and level, the color mask and attachments, and the shader pair. Room transitions, added dependencies, a repeated terminal draw, and a different window format should take the stock path. Leave clears, timestamps, unrelated state, submission and presentation pacing in their existing order.

The known presentation sequence publishes native scene source N−1, prepares it against replay frame N, then counts the successful present as N+1. Synchronous preparation happens inside `gpu_submit` after guest command recording. A replay-time cut can check both prepared IDs while holding the GPU lock. Preparation in the background can finish earlier, but its schedule gives no guarantee at the recording site.

The first pre-record opportunity is the exact scoped `0x384a3fc` indexed call reached inside the terminal list. At that point store or retain a replay token with the original arguments. A fully elided recording requires an irrevocable native present reservation for the same source, exact acquired slot and current window/device generation. Treat a concurrent change of prepared IDs, unsupported presentation mode, missing image or forced-stock mode as fallback. Reuse the actual acquired object rather than the addresses in the table.

The current presentation bridge can return early on window or swapchain changes and clears the prepared identity when it transfers the native image. A cut needs a retained stock blit that can run before stock presentation if the native path becomes unusable after replay. The stock vertex program reads 64 bytes from vertex uniform slot 0 at offset `0x10`, and the draw uses indexed geometry, a source image and view, and the replay-time sampler. A fallback token needs to own the immutable data and exact source incarnation across the submission boundary. Holding an original guest command object by itself leaves its references exposed to frame turnover. The diagnostic leaves every stock draw enabled.

A Vulkan-level fallback can capture the prepared pipeline, descriptor sets and dynamic offsets, index and vertex uploads, target view, viewport and scissor from the original replay. In the synchronous route, the next `gpu_submit` resets the descriptor pool and upload ring. An unexpected second submit must flush the retained action before that reset. The present path also drains retired images before input selection. Its image reuse cache can recycle a guest allocation independently of a borrowed pointer. The retained action needs a guarded restore before reset or retirement, compatible rendering state with a load operation, and validation of all touched image generations. Moving the copy to a direct transfer would additionally require comparing its cropped and filtered result against the stock raster output.

The [bloom suffix report](BLOOM.md) follows a larger adjacent candidate and its aliased storage with the same stock trace.

The [headless external-channel audit](HEADLESS.md) covers the terminal draw when a standalone viewer presents the typed stream.
