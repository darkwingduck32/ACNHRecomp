# ACNH 3.0.3 feedback diagnostic

This overlay observes GPU and replay outputs that the game can receive through guest memory. It pins the main NSO build ID and the loaded counter and readback instructions. The generator also checks each staged runtime translation unit before replacing it in a separate private executable.

```powershell
py tools/native_scene/feedback/overlay.py
py private/renderer-perf/asset-attribution/relink.py --base private/handoff-camera/static-build --mapping private/native-render-feedback/generated/mapping.json --output private/native-render-feedback/player/native-feedback.exe
py tools/native_scene/feedback/run.py --output private/native-render-feedback/walking-reference
py tools/native_scene/feedback/report.py private/native-render-feedback/walking-reference/stdout.log
py tools/native_scene/feedback/test_report.py
```

The runner uses a new copy of the archived dense-island save, holds the clock fixed, and uses the nominal guest display clock. The chosen frame window defaults to 1374–1385 with a walking input that starts 16 frames before it. Use `--walk-before 0` to capture the held case. The process remains in its ordinary render and present paths throughout the capture.

Rows begin with `native-feedback`, followed by kind, guest frame, host monotonic nanoseconds, guest return address as a module offset, and six event fields in hexadecimal. Counter values are the existing synthetic runtime values and timestamps. A reader match requires the same resolved CPU address and observed timestamp. Its pool generation is the monotonically allocated NVN GPU base recorded by the writer.

| Event | Fields in order |
|---|---|
| `counter_record` | GPU address, report type, command buffer |
| `counter_write` | CPU address, GPU address, report type, value, timestamp, NVN pool base |
| `counter_origin` | CPU address, GPU address, report type, encoding frame, timestamp, command buffer |
| `counter_read` | CPU address, observed timestamp |
| `texture_copy_record` | Destination GPU address, source texture, width, height, depth |
| `texture_copy_queued` | Destination CPU address, bytes, destination GPU address, texture, width, height |
| `compute_writeback` | Destination CPU address, range bytes, changed bytes, copied bytes, GPU slot serial |
| `compute_writeback_digest` | Destination CPU address, range bytes, changed bytes, digest, GPU slot serial, copied bytes |
| `whole_writeback` | Destination CPU address, bytes, initial contents available, GPU slot serial |
| `jpeg_handoff` | CPU pixel address, bytes, width, height, waited for retirement |
| `album_texture` | Guest address argument, bytes, texture handed to the host PNG path |
| `album_cpu_pixels` | CPU pixel address, bytes |
| `pool_create`, `pool_finalize` | CPU base, bytes, NVN pool base |
| `pool_map`, `buffer_map` | CPU base, bytes, GPU base, object |
| `pool_invalidate`, `buffer_invalidate` | Object, offset, bytes, GPU base |
| `sync_wait` | Sync, timeout, submit sequence, worker job, GPU serial |
| `fence` | Queue, sync, condition, flags |
| `queue_finish` | Queue, submit sequence |
| `window_acquire` | Window, availability sync, selected texture index |

Compute delta rows show bytes the runtime copied back after a fence. A later guest CPU load needs separate evidence. Map and invalidate calls indicate access intent or resource lifetime. Whole-writeback rows share the same path for explicit transfers and configurations without a per-byte baseline. The reducer associates a transfer with its queued destination and size inside the sampled window. A JPEG row identifies a pixel handoff to the encoder. An album texture row identifies a host file-readback request.

Generate with `--compute-provenance` to also observe candidate shader writers for fenced compute memory. The overlay records the compute shader hash, storage binding, CPU and GPU ranges, and the serial assigned to that Vulkan submit. The report joins retired ranges to overlapping targets in the same submit. Several writers can share a range. An unmatched range can begin before the observation window.

Synchronous submissions receive a diagnostic serial at the post-fence writeback loop. That serial ties retired bytes to the writable bindings collected in the same submit. The comparison counts ranges that overlap more than one candidate binding without assigning bytes to a particular shader.

The walking capture matched 90 of 108 retired ranges to their writer bindings. The other 18 were retired in the first two observed frames and belong to submits before the capture window. The local shader inventory identified one `effect_Park_Idr` compute program and two `effect_Park_Static` programs. The writer identities constrain the effect work that needs a native replacement. The current capture still leaves open whether guest CPU code reads those compute ranges directly.

The follow-up walking run carried each counter's original call site and frame through the write. The report at `main+0x3a03ecc` wrote two type-0 timestamps one guest frame after encoding. The readers at `main+0x389c664` and `main+0x389c700` consumed them in the following frame for their elapsed-time calculation. The reports at `main+0x37b8e3c` and `main+0x37b8f64` wrote in their encoding frame and were read the following frame at `main+0x3b0efcc` and `main+0x3b0efe8`. Each origin edge matched on eleven adjacent frames.

## Color omission comparison

Use `--writeback-digest` with the feedback runner, or `--feedback` with the composed native presentation runner. The digest covers range-relative offsets and the bytes copied by the runtime's delta writeback. Untouched bytes and whole transfers lie outside this observation.

```powershell
$root = 'private/native-render-feedback/trim-composition'
$base = 'private/native-terrain-capture/native-present/aligned-overlay'
py tools/native_scene/feedback/overlay.py --output "$root/digest-overlay" --compute-provenance --compute-images --graphics-images
py tools/native_scene/terrain_bypass/present_overlay.py --presentation-overlay $base --feedback-overlay "$root/digest-overlay" --output "$root/composed-overlay"
py tools/native_scene/terrain_bypass/relink.py --base private/handoff-camera/static-build --mapping "$root/composed-overlay/mapping.json" --output "$root/player/native-trim-feedback.exe"
py tools/native_scene/feedback/compare.py "$stock/stdout.log" "$stockRepeat/stdout.log" "$cut/stdout.log"
```

Capture `$stock` and `$stockRepeat` in new directories with `run_present_trim.py --mode forced-stock --feedback`. Capture `$cut` with `--mode trim --feedback` and the same local save and native assets. The comparison follows the observed graphics inputs to the sampled images of the traced compute writers in timestamp order within each frame. It reports overlaps between guest storage ranges separately from the sampled Vulkan images. A range qualifies for a content comparison when both stock controls agree on its writer signatures, byte counts and digest. The report lists byte counts and writer signatures for ranges where repeated stock captures differ and counts stable ranges with copied bytes separately.

The three local captures each joined 27 retirements to a single candidate binding, with 24 nonempty copies. They agreed on 45 real compute descriptor views and nine dummy bindings. Same-frame graphics ancestry and guest-storage overlaps differed between the two stock controls. The active cut matched the first control's resource topology. The three stable digest ranges were all untouched. Copied content for nonempty ranges varied between the stock controls. The full report is `private/native-render-feedback/trim-composition/sync-color-feedback-compare.json`.
