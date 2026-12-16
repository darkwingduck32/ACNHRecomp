# Codebase Concerns

**Analysis Date:** 2026-12-16

Scope: repository at HEAD `706aeaf9` (worktree `parity-shared-lighting`). Sources read: `docs/NATIVE_RENDERER_ROADMAP.md` (open-item inventory), `.github/workflows/build.yml`, `.github/workflows/discord-guard.yml`, `.gitignore`, `runtime/src/`, `launcher/`, `prepare/`, `tests/`, and targeted greps. Game dumps, save files, and `private/` contents were not read. Line counts come from `git ls-files` at HEAD.

## Summary (priority order)

1. **Renderer performance misses its 30 fps deadline on several shared routes.** Negative P01 slack and late-frame counts are common in the roadmap's score tables. This is the largest open risk to the native renderer.
2. **Tests are not run in CI.** `.github/workflows/build.yml` builds and packages only. Test suites exist (`tests/`, 38 entries, and 64 `add_test`/`add_executable` matches in `CMakeLists.txt`), but nothing in the repo runs them automatically.
3. **Renderer verification depends on local, unshipped inputs.** Almost every "verified" claim in the roadmap cites hidden captures and producer patches under the gitignored `private/` tree. Several producer changes live only there (for example `private/parity-water/plane-tint/patch-headers.py`). Other clones cannot reproduce them.
4. **Shell command built from paths in the bug-report zip helper.** `runtime/src/bug_report.cpp` `zip_folder()` interpolates paths into `std::system()` strings.
5. **Large hand-maintained and generated source files.** `runtime/src/ui/ui_cjk_font.cpp` (51,355 lines) and `runtime/src/vk_gen.cpp` (6,925 lines) are generated, and `tools/native_scene/game_asset.cpp` (12,666 lines) and `tools/native_scene/render.cpp` (7,971 lines) are hand-written and very large.
6. **Hard-coded material fingerprints gate the Park renderer path.** Only one shader-option fingerprint per profile is accepted, so game or asset changes silently fall back to the generic lit path.

---

## Known Open Renderer Issues

These come from `docs/NATIVE_RENDERER_ROADMAP.md`. Items marked "Open" or "Partial" in that file are listed here with the files where the fix would land.

**Park shader variant coverage:**
- Issue: `park_opaque_shader_options` accepts exactly one fingerprint per profile. Opaque Park materials that do not match fall back to the generic lit path, which lacks their TEV, emission, and tint behavior. The roadmap counts 49 opaque sections that reached the check, with 36 accepted. Unmatched variants include airport sign board, market and museum lights, airport wall with TEV color, market rope, seaplane, and furniture flags.
- Files: the `park_opaque_shader_options` / `attach_park_surface` logic in `tools/native_scene/` (the viewer's Park material code; the roadmap names `ParkSurfaceMaterial`, `park_surface.frag`).
- Impact: visible color, emission, and tint mismatches versus stock.
- Fix approach: derive variant selection from the program's semantic inputs (texture bindings, TEV stages, emission intensity), not from a fixed fingerprint list. Keep the fingerprint as a test assertion.

**Shovel hole material:**
- Issue: the dug-hole albedo tint is baked at decode time from the grass dig color (`ground_dig_color(romfs, 0)` in `tools/native_scene/game_asset.cpp`). Holes dug on sand therefore use the grass color. The stock hole fragment also applies a height-map parallax (`tcb_1A`) that native lacks, which is why the near wall is too light.
- Files: `tools/native_scene/game_asset.cpp`, `tools/native_scene/native_foreground_live.h` (foreground slot read), and the Park hole program path.
- Impact: wrong ground color on sand; missing depth at the pit wall.
- Fix approach: send the dig color as per-instance color (the lit path already multiplies it into albedo) and remove the bake. This needs the ground attribute at the hole's tile, which no current field exposes. A dedicated material pass is needed for parallax.

**Shadows:**
- Issue: directional shadow coverage is partial. Full character and equipment silhouettes in motion, projection stability during camera travel, and GPU cost are unmeasured.
- Files: shadow path referenced by commits `6059b3a`, `c3d1d9a`, `418dd42`, `ee08ef4`; `tools/native_scene/shadow_capture/`.
- Impact: shadow shimmer or incorrect silhouettes during movement.

**Frame interpolation:**
- Status: shelved by request. The desktop experiment reached 72 camera updates per second with about 37 ms of buffering and 35 late game frames.
- Impact: the shipped path is strictly the 30 Hz original camera. Any future interpolation work starts from those measurements.

**Carousel, plane, and wall materials:**
- Issue: the carousel and the lobby use a TEV emission path that is not fully ported. The roadmap notes an unexplained `c6[8].w` value (2.0 at swim F3108) that native treats as off.
- Files: `tools/native_scene/` Park emissive variant (`NATIVE_SCENE_PARK_INDEXED_EMISSION`).

**Other open visual gaps** (each recorded as "open" in the roadmap; each is a shading or coverage gap, not a crash):
- Underwater transmission and the submerged water column (still multicoloured where stock is cyan).
- Rain impacts on cliffs, banks, and shoreline receivers (only flat ground and river/coast receivers are resolved).
- Camera grades: Antique secondary noise sampling, base outdoor and indoor tone differences.
- Tool Ring focus hand and clipped prompt.
- Pumpkin material variants and rooted crops from original archives.
- Held-model shading differences in the freshwater catch path.

---

## Performance Bottlenecks

**Frame-budget misses on shared desktop routes:**
- Problem: many scored routes exceed the 30 fps frame budget. Examples from the roadmap score tables:
  - DIY Recipes combined: 129 late frames and 26 missing (shared) and 112 late and 40 missing (repeat). Presentation interval P99 reached 580 ms.
  - Facility Map shared: P99 viewer work 33.90 ms, P01 slack −22.70 ms, 19 late frames.
  - Camera idle score: P99 viewer work 36.43 ms, 14 late frames.
  - Camera and album aggregate: P01 slack −14.39 ms, 19 late.
- Files: `tools/native_scene/viewer_*.h` (per-menu viewers), `tools/native_scene/render.cpp`, and the GPU frame loop in `runtime/src/nvn/nvn_present.cpp` and `runtime/src/nvn/nvn_frames.cpp`.
- Cause (per the roadmap): "GPU completion wait was the longest measured stage" on most late frames, so GPU submission and synchronization are the limiting stage rather than CPU decode. Menu transitions also run while world submission is paused, and their frames need evaluated UI state.
- Improvement path: profile GPU time per pass on the Map and Camera routes. Reduce overdraw and full-screen passes (reflection atlas, grade, glow) on menus. Pace optional uploads against the existing budget.

**Cold first-use stalls:**
- Problem: first use of an effect or material can stall. Before prepared pipelines, the first spray registration took 60.22 ms and the first fish-mask registration 101.95 ms (`6e22cb5` fixed this for shared effects only).
- Files: `runtime/src/nvn/nvn_pipeline.cpp`, `runtime/src/nvn/nvn_temporal.cpp` (pipeline creation), and the viewer's pipeline preparation code.
- Remaining work: other cold material profiles and their transfer costs; "cold pipeline creation remain open" in the roadmap.

**Warm reflection publication:**
- Problem: publishing six cube faces plus the atlas in a single cycle is expensive. The budgeted candidate still reached 20.96 ms viewer work with four deadline misses.
- Files: reflection budget code under `tools/native_scene/` and the post-present budget referenced by `1d06f4a`.

**Measurement noise:**
- Problem: many runs are on a shared desktop with varying background load. Several scores differ by 5 ms or more between identical builds (for example the donut-route runs reported in the roadmap).
- Impact: small performance claims cannot be separated from load. Results are not reproducible from the repo alone.
- Fix approach: keep scoring routes on an idle machine, and record the machine load alongside each receipt.

---

## Tech Debt

**Generated sources checked in and large:**
- Issue: `runtime/src/ui/ui_cjk_font.cpp` (51,355 lines, generated by `tools/fonts/make_ui_cjk_font.py`), `runtime/src/vk_gen.cpp` and `runtime/src/vk_gen.h` (generated by `tools/gen_vk.py` from `vk.xml`), and `runtime/src/ui/IconsLucide.h` (1,975 lines) are committed and marked "Do not edit."
- Impact: diffs of these files are noisy. Regeneration drift is possible if the generator changes without re-running it.
- Fix approach: add a CI check that regenerates each file and fails on diff. Consider moving the font data to a binary asset loaded at runtime.

**Oversized hand-written files:**
- Files and sizes (tracked, HEAD):
  - `tools/native_scene/game_asset.cpp` (12,666 lines)
  - `tools/native_scene/render.cpp` (7,971 lines)
  - `tools/native_scene/test_game_material.cpp` (5,168 lines)
  - `launcher/pages.cpp` (4,413 lines)
  - `runtime/src/ui/i18n.cpp` (3,114 lines)
  - `runtime/src/ui/settings.cpp` (2,306 lines)
  - `tools/native_scene/reaction_particles_source.h` (2,290 lines)
  - `tools/native_scene/model_capture/native_room_live.h` (2,217 lines)
- Impact: review and change risk is high. Adding a material or viewer family touches one of these files.
- Fix approach: split by asset family (Park materials, particles, menus). Move per-family code out of `game_asset.cpp` into its own translation unit.

**Global mutable state:**
- Issue: roughly 515 file-scope `g_`-prefixed globals across `runtime/`, `launcher/`, and `prepare/` (grep count). Examples: `g_stopping`, `g_listen`, and `g_udp` in `runtime/src/ldn_link.cpp`.
- Impact: hidden coupling, and tests cannot run in parallel within one process.
- Fix approach: move state into context objects for new code. Do not add new globals.

**Duplicated version pins:**
- Issue: SDL3 `3.4.16`, Vulkan Headers `1.4.357`, and the .NET version are pinned in both `.github/workflows/build.yml` (`env:` block) and `tools/setup_acnh.py`. The workflow comment says "as tools/setup_acnh.py".
- Impact: the two can drift, and a bump requires two edits.
- Fix approach: read the versions from one file (for example a `versions.env` or the setup script) in CI.

**Stray tracked file at repo root:**
- Issue: a file named `4 1` (a space in the name) is tracked at the repo root. It contains one line, a `private/...dump_frames.pending` path. It looks like an accidental shell redirect.
- Files: `4 1`
- Fix approach: `git rm "4 1"`, and find the command that wrote it (its content is a `private/` path, so a debugging script is the likely writer).

**Documentation that links to outside-the-repo paths:**
- Issue: `docs/NATIVE_RENDERER_ROADMAP.md` contains about 360 links to absolute local paths under `H:/ACNH/ACNHRecomp/private/`. `README.md` has about 33 `private/` links, and several `tools/native_scene/*/README.md` files have 10 to 40 each. The `private/` tree is gitignored and does not exist in other clones.
- Impact: most evidence links are dead for anyone except the author. The roadmap is 861 lines and mixes status, method, and receipts.
- Fix approach: keep the roadmap as a status table. Move receipts into a dated `docs/receipts/` index that records a short hash and the path inside `private/`, and keep the roadmap free of absolute paths.

**Tooling sprawl under `tools/native_scene/`:**
- Issue: 220 tracked files (about 46,761 lines) of viewer, capture, and verification harnesses, many with their own `overlay.py`, `README.md`, and `.inc` files (for example `tools/native_scene/world_ao/`, `tools/native_scene/terrain_bypass/`, `tools/native_scene/reference_capture/`).
- Impact: unclear which harnesses are current. Duplicated overlay logic is likely.
- Fix approach: classify each subtree as shipped, test-only, or retired. Delete retired ones or move them to an archive branch.

**Historical docs with stale references:**
- `docs/PERFORMANCE_HANDOFF.md` links to a specific commit (`0b8d827`) of a fork at `darkwingduck32/ACNHRecomp` for benchmark routes. Those links will not track changes on `main`.

---

## Security Considerations

**Shell command built from paths (bug-report zip):**
- Risk: `runtime/src/bug_report.cpp` `zip_folder()` builds a command line by concatenating `utf8(dir)` and `utf8(zip)` into a string passed to `std::system()`. On POSIX the command is `cd "<dir>" && zip -qr "<zip>" "<name>"`. A path containing `"`, `$`, or backticks would break the quoting or execute code. On Windows, the path is placed inside single quotes in a PowerShell `-Command` string, so a path with `'` breaks out of the quotes. The source directory is the logs folder and the destination is the user's Desktop, so the attacker must be able to control a path name, which limits the practical risk.
- Files: `runtime/src/bug_report.cpp` (zip_folder, ~line 110–126)
- Current mitigation: none beyond the default directory choice.
- Recommendations: replace `std::system` with `posix_spawn`/`CreateProcessW` and an argv array (the launcher and `prepare/gamelib/gamelib.cpp` already do this). Or use a zip library (`miniz` or similar) so no external command is needed.

**`std::system` for capability checks:**
- Risk: `launcher/files.cpp` runs `pkg-config --exists vpx vorbis` through `std::system`. The string is constant, so there is no injection, but the call depends on `PATH`.
- Recommendation: use the `posix_spawn` helper that `launcher/pipeline.cpp` already uses.

**Unauthenticated LAN listener:**
- Risk: `runtime/src/ldn_link.cpp` opens a TCP listener on `kLanPort` (line ~331) and a UDP socket (line ~185) and accepts peers (line ~242) without an authentication step visible in that path. `lan_bind_ip()` in `runtime/src/ldn_lan.cpp` returns 0 (INADDR_ANY, all interfaces) unless the `NX_LDN_IP` environment variable is set. This is inferred from the code and should be confirmed by a test.
- Files: `runtime/src/ldn_link.cpp`, `runtime/src/ldn_lan.cpp`, `runtime/src/ldn_net.h`
- Current mitigation: the listener is only started for local-play sessions. The NextEndo socket in `runtime/src/nextendo.cpp` binds to loopback (`htonl(INADDR_LOOPBACK)`), which is correct.
- Recommendations: default the LDN bind address to loopback or the detected LAN address, and document that exposure is intentional. Check message framing for length limits before allocation.

**Game-derived data kept out of git:**
- Status: `.gitignore` excludes `private/`, dump formats (`*.xci`, `*.nsp`, `*.nca`, `*.nso`, `*.npdm`, `*.tik`, `*.cert`, `*.bntx`, `*.szs`, `*.sarc`, `*.keys`), and logs (`*.log`, `nx.log`). This is the right boundary. Keep the list updated when new dump formats are added.
- Residual risk: the roadmap and several README files name local dump paths. Those are paths, not contents, but they expose the author's directory layout. Remove absolute local paths from committed docs.

**Discord guard workflow:**
- `.github/workflows/discord-guard.yml` runs every 5 minutes with `DISCORD_BOT_TOKEN` from repository secrets and bans users from a spam channel. Its `permissions: {}` is correct. Its `if:` restricts it to two repository names. Review the ban logic in `tools/discord_guard.py` for false positives before enabling it on another server.

**Exception swallowing in save path:**
- Issue: `runtime/src/saves.cpp` contains about 11 `catch (...)` blocks (for example at lines 747, 757, 765, 800, 815, 825, 861, 872, 884, 904). `save_dir()` at line 747 returns an empty string on any exception. A failed save path can therefore look like a missing directory.
- Files: `runtime/src/saves.cpp`, `runtime/src/users.cpp` (line 64), `runtime/src/save_storage.cpp` (line 62)
- Recommendations: log the caught exception with the operation name, and treat an empty save directory as a hard error at startup.

---

## Fragile Areas

**Shared fragment push-constant bytes:**
- Files: `runtime/src/nvn/` (fragment push-constant layout), `tools/native_scene/shoreline_foam.frag`, `tools/native_scene/water_surface.frag`
- Why fragile: shoreline foam, furnishing refraction, and emission read the same push-constant bytes. The roadmap records a case where a draw read stale outdoor lighting words after a foam draw. A deterministic Vulkan regression in `tools/native_scene/test_render_backend.cpp` now guards this.
- Safe modification: add new push-constant fields only at the end of the block, and extend the regression test with each new consumer. Do not reuse a field across material families.
- Test coverage: one regression case for the foam-to-particle boundary. Other shared consumers are not covered.

**Producer and viewer are separate binaries with a version coupling:**
- Files: producer under `private/` (not in git), `tools/native_scene/` viewer, `tools/native_scene/field_material_tint.h`
- Why fragile: the roadmap states that "an older producer leaves the tint white," which means a new viewer runs against an old producer and silently renders wrong color. Producer changes are applied with scripts such as `private/parity-water/plane-tint/patch-headers.py` and `private/parity-water/hole/hole-programs.py`, which are outside git.
- Safe modification: add a protocol version field to the scene stream and refuse mismatched pairs at startup. Move producer patches into tracked code.
- Test coverage: no automated test covers a mismatched producer/viewer pair.

**Fixed material fingerprints:**
- Files: `park_opaque_shader_options` and the variant tables in `tools/native_scene/`
- Why fragile: a single game update, asset repack, or language change alters program hashes and silently disables the Park path (see Known Open Renderer Issues).
- Safe modification: add a test that asserts the expected accepted count per profile against the original ROMFS. The roadmap's "original-ROMFS check" suites serve this role but are not in CI.

**Scene stream frame gaps:**
- Files: `tools/native_scene/frame_stream.h` (67 `throw` sites in the tooling layer), `tools/native_scene/live_probe/`
- Why fragile: the DIY Recipes and Camera routes show 10 to 40 missing frames during app entry and category changes. The cause is "title evaluation gaps": the title stops publishing world state while menus are open.
- Safe modification: treat HUD-only frames as first-class and keep the last complete world frame ID, as `7fe7a7b` does. Do not add a second frame source.

**Archive cache shared by worker threads:**
- Files: `runtime/src/` archive cache, `tools/native_scene/game_asset.cpp` (worker decode)
- Why fragile: terrain and world workers share decompressed archives and a two-slot decode allowance (`3216bc0`). A change to the cache's eviction or the slot count can stall the first-view gate.
- Safe modification: change slot counts only with a first-view timing run (see roadmap "First-view worker readiness").

**Hostnet and LDN HLE layers:**
- Files: `runtime/src/hle_hostnet.cpp` (1,056 lines), `runtime/src/ldn_link.cpp`, `runtime/src/nextendo.cpp`, `runtime/src/hle_vsock.cpp`
- Why fragile: these emulate Switch-side services with host sockets. Error paths return guest error codes through `call_fail(...)`. The guest's expectations on retry or timeout are not documented in the code.
- Test coverage: `tests/hostnet_test.cpp`, `tests/ldn_net_test.cpp`, and `tests/nextendo_test.cpp` exist but are not run in CI (see Test Coverage Gaps).

---

## Scaling Limits

**Shared particle budget:**
- Current capacity: 128 particles per shared budget (roadmap, ground-watering section).
- Limit: when a spray source and a ground patch both draw at peak overlap, the ground patch yields. The combined route is limited by this cap.
- Scaling path: make the cap a per-effect budget and profile the GPU cost before raising it.

**Decode and upload budgets:**
- Current capacity: two decode slots per archive worker (shared by terrain and world workers). Optional menu uploads pause when twelve unused prefetched textures are waiting.
- Limit: long menu sessions and many simultaneous sprites exhaust the prefetch queue. The roadmap lists "sustained use across several apps" as open.
- Scaling path: raise the prefetch cap after a memory measurement, and time each app-switch in the same route.

**Reflection atlas:**
- Current capacity: six cube faces and one atlas per warm cycle.
- Limit: the atlas publication cost (above) limits how often it can refresh during play.
- Scaling path: split the atlas across frames with the existing budget, as the roadmap's `1d06f4a` candidate does, and measure deadline misses.

---

## Dependencies at Risk

**Vendored third-party code:**
- `third_party/capstone` (disassembler) and license texts under `third_party/licenses/`. `runtime/src/mbedtls/` holds a second vendored crypto library. Vendoring means security fixes in these libraries require manual updates.
- Impact: capstone's exposure is inferred to be mainly in the `prepare/` pipeline, which reads game binaries. Confirm before relying on this.
- Migration: record the vendored versions in one place, and add an update checklist.

**External tool downloads at build time:**
- `tools/setup_acnh.py` and `tools/build_libvpx_android.sh` fetch SDL3, Vulkan Headers, libvpx, and zig. The CI workflow checks zig against a SHA-256 (per the workflow comment), but the other fetches are pinned only by version string.
- Migration: add SHA-256 checks for each downloaded archive, as is already done for zig.

**Toolchain and runtime versions:**
- CI pins .NET `10.0.x` for the shader tool (`tools/maxwell/spirv_harness/`) and uses NativeAOT, which needs the Visual Studio C++ tools on Windows.
- Impact: a new .NET major version can break the NativeAOT build without any code change.

**Optional codec dependency at runtime:**
- `launcher/files.cpp` treats libvpx and libvorbis as optional. Without them, the movie path is off and the launcher shows only a warning (`launcher.check.movie`).
- Impact: a silent loss of cutscene audio or video on machines without the libraries.

---

## Missing Critical Features

**Automated verification of renderer parity:**
- Problem: parity is checked by hand against stock captures under `private/`. No automated comparison runs in CI, and no committed reference set exists.
- Blocks: safe refactoring of shared material and lighting code, and regression detection after game-data changes.

**Test execution in CI:**
- Problem: `.github/workflows/build.yml` runs only the packaging job. It contains no `ctest`, `pytest`, or test step. The repo's `tests/` (38 entries, mixed C++, Python, and Java) and the CTest targets in `CMakeLists.txt` run only when a developer runs them.
- Blocks: merge-time detection of regressions in the runtime, launcher, and prepare pipeline.

**Platform coverage:**
- Problem: the `tests/` directory has `metal_shader_check.mm` (macOS) and `DriverFileTest.java` (Android). No CI job runs them. The Android build lives in `tools/build_android.sh` and `android/`.
- Blocks: confidence in macOS and Android changes.

---

## Test Coverage Gaps

**Renderer material paths:**
- What's not tested: the Park variant selection beyond the 36 accepted fingerprints, the generic fallback path for the 13 rejected variants, and emissive Park variants on routes where they are not exercised ("the emissive pipeline is built but not exercised on these routes").
- Files: `tools/native_scene/test_game_material.cpp`, `tools/native_scene/test_render_backend.cpp`
- Risk: a silent fallback to the generic path changes color and emission without any failing test.
- Priority: High

**Original-ROMFS checks:**
- What's not tested in CI: the material, archive, and artwork checks (`romfs-*.log` in the roadmap) need the game's ROMFS. They cannot run on CI runners.
- Files: `tools/native_scene/test_game_material.cpp`, `prepare/prepare_e2e_test.cpp`
- Risk: asset-parsing regressions go unnoticed until someone runs a local check.
- Priority: High

**Save path behavior:**
- What's not tested: the save-directory failure path after `catch (...)` (see Security Considerations). `tests/save_profiles_test.cpp` and `tests/save_kill_test.cpp` exist but are not in CI.
- Files: `runtime/src/saves.cpp`, `tests/save_profiles_test.cpp`
- Risk: silent save-location failure.
- Priority: High

**Bug-report command construction:**
- What's not tested: paths with quotes, spaces, or shell metacharacters through `zip_folder()`. `tests/shortcut_test.cpp` covers desktop-entry quoting only.
- Files: `runtime/src/bug_report.cpp`
- Risk: command injection or a failed zip with no message.
- Priority: Medium

**Producer and viewer protocol:**
- What's not tested: a mismatched producer and viewer pair (see Fragile Areas).
- Files: `tools/native_scene/` scene stream, `tools/native_scene/frame_stream.h`
- Risk: wrong colors that look like rendering bugs.
- Priority: Medium

**Performance regressions:**
- What's not tested: frame deadlines are measured by hand in the roadmap with receipts, not by a repeatable benchmark in the repo.
- Risk: a change that adds 5 ms to a shared route goes unnoticed.
- Priority: Medium

---

*Concerns audit: 2026-12-16*
