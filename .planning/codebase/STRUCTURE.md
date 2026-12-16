# Codebase Structure

**Analysis Date:** 2026-12-16

## Directory Layout

```
parity-shared-lighting/                 # repository root (git worktree)
├── CMakeLists.txt                      # Top-level build: NX_GAME, runtime, launcher, prepare, tests
├── README.md                           # Project overview, install, build, repository layout
├── recomplauncher.json                 # Launcher manifest
├── LICENSE, "Jogar ACNH.command"       # License; macOS double-click launcher
├── 4 1                                 # Stray tracked file (path text, see Notes)
├── android/                            # Android app: Java screens, manifest, resources
│   ├── AndroidManifest.xml
│   ├── java/io/github/acnhrecomp/      # Activity and screens (Home, Prepare, Picker, Screen, ...)
│   └── res/                            # values, xml, mipmap-* icons
├── assets/                             # Logo SVG/PNG, icons (.ico, .icns), .rc, manifest, fonts/
├── docs/                               # Developer documentation (STATUS, ACNH, NATIVE_*, ANDROID, ...)
│   └── superpowers/plans/              # Dated plan documents
├── games/
│   └── acnh/                           # The one supported title: game.cpp, v*_*.cpp, hooks, types/
├── launcher/                           # First-run launcher (no game code)
├── prepare/                            # Game folder preparation (acnh_prepare)
│   ├── recomp/                         # C++ port of recomp/ + acnh/ patch files
│   ├── io/                             # Container probe, PAK writers, NSO reader
│   ├── gamelib/                        # Library compiled for the game folder (+ soft FMA)
│   └── *.cpp                           # Stage driver, CLI, JNI, test executables
├── recomp/                             # Python AArch64 -> C++ recompiler (reference)
├── runtime/                            # Shared host runtime for every platform
│   ├── include/nx/                     # Public headers: runtime.h, cpu.h, guest.h, game.h, module.h
│   ├── include/                        # Other headers (nx/ holds the API)
│   ├── shaders/                        # present.vert / present.frag (runtime's present pass)
│   └── src/                            # Implementation (see below)
├── tests/                              # C++ and Python tests, built with -DNX_TESTS=ON
├── third_party/
│   ├── capstone/                       # Capstone 5.0.7 (AArch64 only used)
│   └── licenses/                       # Third-party license texts (mesa)
├── tools/                              # Scripts, shader tooling, native renderer
│   ├── native_scene/                   # Native Vulkan renderer, viewer, live DLL, capture analysis
│   ├── maxwell/                        # Shader container extraction; SPIR-V harness (C#)
│   ├── shaders/                        # GLSL/HLSL sources for runtime post passes
│   ├── intel/, bc/, play/, fonts/      # Analysis helpers, BC texture tools, play scripts, font builders
│   └── *.py, *.sh, *.ps1               # Setup, version detection, packing, release packaging
└── .github/workflows/                  # build.yml, discord-guard.yml
```

Untracked, created at build or run time (ignored by `.gitignore`): `private/` (game folder, generated code, builds,
captures), `gen/` and `build/` at the root, `__pycache__/`, `*.log`.

## Directory Purposes

**`runtime/src/`:**
- Purpose: Everything the game process runs on the host.
- Contains: `.cpp`/`.h` files grouped by prefix (below), plus subdirectories `nvn/`, `types/`, `ui/`, `mtl/`, `mbedtls/`.
- Key files: `main.cpp` (`nx::boot`), `loader.cpp` (module linker), `kernel.cpp`, `ipc.cpp`, `hle_fs.cpp`,
  `platform_win.cpp`, `platform_sdl.cpp`, `vk_bridge.cpp`, `saves.cpp`, `config.cpp`.

**`runtime/src/nvn/`** (84 files, about 27k lines):
- Purpose: NVN graphics API on the host, recording, replay, present, post passes.
- Contains: Object model (`nvn_objects.cpp`, `nvn_texture_layout.cpp`, `nvn_sets.cpp`), command recording
  (`nvn_cmd.cpp`, `nvn_draw.cpp`, `nvn_draw_state.cpp`), queue and replay (`nvn_queue.cpp`, `nvn_worker.cpp`,
  `nvn_replay.cpp`, `nvn_parallel.cpp`, `nvn_per_thread.h`), presentation (`nvn_present.cpp`, `nvn_frames.cpp`,
  `nvn_slow_presents.h`), post passes (`nvn_temporal*.cpp`, `nvn_framegen.cpp`, `nvn_ultrawide.cpp`, `nvn_hdr*`), shader
  translation glue (`nvn_spirv_*.cpp`, `nvn_*_spirv.inc`), texture decode (`nvn_astc.cpp`, `nvn_bc.cpp`,
  `nvn_tiling.cpp`), debugging (`nvn_debug.cpp`, `nvn_trace.cpp`, `nvn_draw_trace.cpp`, `nvn_screenshot.cpp`).
- Entry header: `nvn/nvn.h` (overview comment), `nvn/nvn_vk.h` (Vulkan side).

**`runtime/src/ui/`** (18 files):
- Purpose: Settings screen (Dear ImGui) and in-app text.
- Contains: `ui.cpp`/`ui.h` (ImGui frame), `settings.cpp`/`settings.h` (pages), `i18n.cpp`/`i18n.h` and
  `i18n_launcher.inc` (12 languages), `theme.cpp`, `ui_cjk_font.cpp` (font atlas), `amiibo_importer.cpp`,
  `IconsLucide.h` (generated icon font map), `emblem.inc`, `ui_hdr_spirv.inc`, `ui_stub.cpp`.

**`runtime/src/types/`** (22 headers):
- Purpose: Horizon service and kernel data layouts used by the HLE code (one header per service).
- Contains: `nvn.h`, `hid.h`, `fs.h`, `svc.h`, `cmif.h`, `module.h`, `clock.h`, `audio.h`, `account.h`, `ldn.h`,
  `nfp.h`, `socket.h`, `ssl.h`, `wonder.h` (ACNH-adjacent engine type), and others.

**`runtime/src/mtl/`, `runtime/src/mbedtls/`:**
- Purpose: Metal shader sources for macOS (`mtl_shaders.cpp`) and mbedTLS configuration and threading shim
  (`nx_mbedtls_config.h`, `threading_alt.h`).

**`runtime/include/nx/`:**
- Purpose: The API consumed by generated code and by `games/<game>/`.
- Contains: `runtime.h` (address space, logging, HLE and hook registrars), `cpu.h` (guest CPU state; part of the
  game ABI), `guest.h` (typed guest memory), `game.h` (title interface), `module.h` (generated table types),
  `cpu_jpeg.h`, `keyboard_input.h`.

**`games/acnh/`** (14 files):
- Purpose: The Animal Crossing: New Horizons port.
- Contains:
  - `game.cpp`: `game::kInfo` (name, program ID `01006F8002326000`, data folder `private/acnh`).
  - `v1_0_0.cpp`, `v2_0_7.cpp`, `v3_0_3.cpp`: version-specific hook code.
  - `native60.cpp`, `native60_diag.cpp`: native 60 fps path and its diagnostics.
  - `pointer.cpp`, `diag.cpp`, `acnh_types.h`.
  - `hooks.txt` (3.0.2), `hooks-1.0.0.txt`, `hooks-2.0.7.txt`, `hooks-3.0.3.txt`, `hooks-*.txt` format (instruction names
    per hook).
  - `versions.txt`: build id, version, hook file, one per line.
  - `types/`: `agl.h`, `lp.h`, `nn.h`, `sead.h`, `game.h` (engine struct layouts).

**`recomp/`:**
- Purpose: Python reference recompiler, run as `python -m recomp`.
- Contains: `__main__.py` (CLI), `nso.py` (NSO reader), `analysis.py`, `emit*.py` (one per instruction family),
  `regcache.py`, `jumptables.py`, `clobbers.py`, `ehframe.py`, `stats.py`.

**`prepare/recomp/`** (35 files):
- Purpose: C++ port of `recomp/` used by `acnh_prepare` and the launcher.
- Contains: `recomp.cpp`/`recomp.h`, `recomp_cli.cpp`, `emit*.cpp`, `emitter.h`, `insn.*`, `analysis.*`, `regcache.*`,
  `jumptables.*`, `clobbers.*`, `acnh_data.*` (ACNH constants), `acnh/` (`speedfix-3.0.2.pchtxt`,
  `speedfix-3.0.3.pchtxt`, `SPEEDFIX.md`), `SOURCE` (provenance note), and tests (`recomp_test.cpp`,
  `recomp_source_test.cpp`).

**`prepare/io/`:**
- Purpose: Read the player's ExeFS/RomFS pieces and write the folder's packs.
- Contains: `inputs.cpp/h` (probe of picks), `nso.cpp/h`, `pak.cpp/h`, `romfs_pak.cpp/h`, `spirv_pak.cpp/h`,
  `args_utf8.h`, `io_util.h`, `io.cmake`, `prepare_io_test.cpp`, `test_inputs.h`.

**`prepare/gamelib/`:**
- Purpose: The game library's C/C++ sources compiled for the target platform: `gamelib.cpp/h`, `cpu_model.c`,
  `soft_fma.c/h`.

**`launcher/`** (15 files, no game code):
- Purpose: The player's first-run app (`acnhrecomp_launcher`).
- Contains: `main.cpp` (entry), `pages.cpp` (screens), `pipeline.cpp`, `prepare_job.cpp/h`, `files.cpp`, `ini.cpp/h`,
  `desktop.cpp`, `cpu_check.cpp`, `save_log_stub.cpp`, `shortcut.h`, `update_url.h`, `launcher.h`, `launcher.cmake`.

**`tests/`** (38 files):
- Purpose: Unit and integration checks. C++ `*_test.cpp` per module, Python `*.py` for tooling, `*.mm` for Metal,
  and `jump_tables.txt` as data.
- Naming: `<module>_test.cpp` (e.g., `tiling_test.cpp`, `save_profiles_test.cpp`, `launcher_ini_test.cpp`); each is an
  `add_executable` in `CMakeLists.txt` under `if(NX_TESTS)`.
- Also: `recomplauncher_test.py`, `switch_fuzz.py`, `visible_run_test.cpp`.

**`tools/native_scene/`** (801 tracked files, largest tree in the repo):
- Purpose: Native Vulkan renderer, standalone viewer, in-process live DLL, and the capture analysis that feeds them.
- Top-level files: `CMakeLists.txt` (standalone project), `README.md`, `VIEWER.md`, `SHADERS.md`, `main.cpp`
  (`native_scene_renderer`), `window_main.cpp` (viewer), `render.cpp/h`, `render_vulkan.h`, `snapshot.cpp/h` (`NXS1`),
  `frame_stream.h` (`NXF`), `live_channel.h`, `live_assets_channel.h`, `album_capture_channel.h/.cpp`,
  `design_channel.h`, `game_world.cpp/h`, `game_asset.cpp/h`, `game_material.cpp/h`, `game_minimap.cpp/h`, `camera.py`,
  `capture.py`, `snapshot.py`, `normalize.py`, `bfres_geometry.py`, `albedo.py`, `terrain_selection.py`,
  `stream_*.py`, `test_*.py`, `test_*.cpp`, and about 40 `*_source.h`/`*.h` modules per feature (`fire_smoke.h`,
  `park_surface.h`, `shadow_mask.frag`, and so on).
- Subdirectories (tracked file counts):
  - `sky_capture/` (111), `hud_capture/` (87), `water_capture/` (41), `player_capture/` (40),
    `terminal_cut/` (37), `model_capture/` (37), `world_ao/` (33), `terrain_material/` (33, has `__init__.py`),
    `terrain_bypass/` (29), `presentation_capture/` (27), `shadow_capture/` (21), `reference_capture/` (21),
    `tree_capture/` (20), `house_capture/` (19, has `__init__.py`), `feedback/` (14, has `__init__.py`),
    `live_probe/` (6: `live_render.cpp`, `frame_input.h`, `present_render.h`, `README.md`),
    `shoreline/` (5, has `__init__.py`), `water_capture/` (has `__init__.py`).
  - Each capture folder carries its own `README.md` and Python entry points (`run.py`, `verify*.py`, `overlay.py`).
  - Shaders for the renderer are at the top level (`terrain.vert/.frag`, `terrain_textured.*`, `terrain_grass.*`,
    `sprite.*`, `emissive.frag`, `shadow_*.vert/.frag`, `park_*.glsl`, `outdoor_lighting.glsl`, `sky_scatter.comp`, ...).

**`tools/maxwell/`** (21 files):
- Purpose: Shader container extraction and Maxwell-to-SPIR-V conversion.
- Contains: `containers.py`, `exefs_shaders.py`, `model_shaders.py`, `bntx.py`, `yaz0.py`, `yaz0_fast.c`,
  `apply_patch.py`, `export_glsl.py`, and `spirv_harness/` (C# project `SpirvHarness.csproj`, `Program.cs`, `extract/`,
  `translator/` with Ryujinx patches `spirv-*.patch`).

**`tools/shaders/`** (18 files):
- Purpose: Post-process shaders for the runtime: `aa/fxaa.frag`, `fsr/easu.frag`, `fsr/rcas.frag`,
  `temporal/motion.comp`, `temporal/rcas.comp`, `temporal/ui_split.comp`, `framegen/*.comp`, `hdr/*` (HDR tonemap, PQ ICC
  generator `make_pq_icc.py`), `present/present.frag`, `present/overlay.frag`.
- Generated `*_spirv.inc` headers are written into `runtime/src/nvn/` and `runtime/src/ui/` by `tools/gen_spirv_inc.py`
  and `tools/gen_shaders.py`.

**`tools/` (top level)**:
- Setup and launch: `setup_acnh.py`, `setup_acnh.sh`, `setup_60fps.sh`, `launcher.sh`, `acnh_linux.sh`, `acnh_mac.sh`,
  `install_mac_shortcut.sh`, `android_install.sh`, `push_android.sh`, `build_android.sh`, `build_libvpx_android.sh`,
  `build_turnip.sh`, `build_shader_tool.py`, `fetch_zig.py`.
- Game data helpers: `acnh_version.py` (prints build id), `nso2bin.py`, `pack_romfs.py`, `pack_spirv.py`,
  `extract_shaders.py`, `sarc_endian.py`, `realign_resident_services.py`, `symbolize.py`.
- Release: `package_release_win.sh`, `package_release_mac.sh`, `package_release_linux.sh`, `release_readme.sh`,
  `bundle_mods.sh`, `copy_notice.sh`, `check_no_game_data.sh` (pre-commit guard).
- Generators: `gen_vk.py` (`runtime/src/vk_gen.cpp/h`), `gen_shaders.py`, `gen_spirv_inc.py`, `gen_mods.py`,
  `make_fake_gen.py`, `make_emblem.py`, `make_button_glyphs.py`.
- Diagnostics: `probe.py`, `frames.py`, `cpu_profile.py`, `find_*.py`, `detect_explode.py`, `burst_anomalies.py`,
  `capture.ps1`, `capture_burst.ps1`, `record_run.ps1`, `regress.ps1`, `translate_shader_misses.sh`.
- Subfolders: `intel/` (small C/Python analyzers, e.g. `nansan.py`, `resolve.py`, `callers.py`), `bc/` (BC texture
  harness in C++ and Python: `harness.cpp`, `compare.py`, `derive.py`), `play/` (`live.py`, `run.sh`, `gen.py`,
  `ab_report.py`, `scenarios/intro_to_island.live`), `fonts/` (`make_ui_cjk_font.py`, `make_button_font.py`),
  `patches/` (`turnip-fold-low-bits.patch`).

**`docs/`** (14 top-level files + `superpowers/plans/`):
- Purpose: Project documentation.
- Key files: `STATUS.md` (progress, in Portuguese), `ACNH.md` (the game's modules and containers, in English),
  `REFERENCES.md`, `VERSIONS.md` (how to port a new build), `UI_DESIGN.md` (menu design rules), `NATIVE60.md`,
  `NATIVE_METAL.md`, `NATIVE_RENDERER_ROADMAP.md` (native renderer work log), `PARALLEL_REPLAY.md`,
  `PERFORMANCE_HANDOFF.md`, `ANDROID.md`, `LOCAL_PLAY.md`, `NEXTENDO.md`, `GLSL_LIBRARY.md`.

**`android/`:**
- Purpose: Android app shell and its Java UI.
- Contains: `java/io/github/acnhrecomp/` (`Home.java`, `Prepare.java`, `PrepareNative.java`, `PrepareService.java`,
  `Picker.java`, `Screen.java`, `SignIn.java`, `TextInput.java`, `DriverFile.java`), `AndroidManifest.xml`, `res/`.
- Native side is built by `CMakeLists.txt` (`if(ANDROID)` branches) and `runtime/src/platform_android*.cpp`.

**`third_party/`:**
- Purpose: Vendored sources not built by default. `capstone/` (82 tracked files; AArch64 backend used by the recompiler)
  and `licenses/` (mesa texts).
- Generated/Downloaded at configure time: Dear ImGui under `private/third_party/imgui` (`NX_IMGUI_DIR`),
  Vulkan headers `private/third_party/Vulkan-Headers-1.4.357` (referenced by `tools/native_scene/CMakeLists.txt`).

## Key File Locations

**Entry Points:**
- `runtime/src/platform_win.cpp`: Windows `main()` (`int main()` at line 339) and `nx::boot()` thread start.
- `runtime/src/platform_linux.cpp`, `runtime/src/platform_mac.cpp`: same role for Linux and macOS.
- `runtime/src/platform_android.cpp`: `ANativeActivity_onCreate` path and JNI entry.
- `runtime/src/main.cpp`: `nx::boot()`.
- `launcher/main.cpp`: launcher `main`.
- `prepare/prepare_cli.cpp`: `acnh_prepare` `main`.
- `recomp/__main__.py`: Python recompiler CLI.
- `tools/native_scene/main.cpp`, `tools/native_scene/window_main.cpp`: standalone renderer and viewer.

**Configuration:**
- `CMakeLists.txt`: all build options (`NX_GAME`, `NX_TESTS`, `NX_LAUNCHER`, `NX_GAME_FROM_FOLDER`, `NX_X86_LEVEL`,
  `NX_GEN_DIR`, `NX_IMGUI_DIR`, `NX_VULKAN_SDK`).
- `games/acnh/versions.txt`: build id to version and hook file.
- `recomplauncher.json`: launcher manifest.
- `.gitignore`: data and build exclusions.
- `.github/workflows/build.yml`: CI release packages.
- `tools/native_scene/CMakeLists.txt`: `NATIVE_SCENE_BUILD_VIEWER`, `NATIVE_SCENE_BUILD_LIVE_PROBE`,
  `NATIVE_SCENE_BUILD_TESTS`.

**Core Logic:**
- Loader: `runtime/src/loader.cpp`.
- Kernel and SVCs: `runtime/src/kernel.cpp`, `kernel_sync.cpp`, `svc_*.cpp`.
- Services: `runtime/src/hle_*.cpp`.
- Graphics: `runtime/src/nvn/nvn_worker.cpp`, `nvn_replay.cpp`, `nvn_present.cpp`.
- Recompiler core: `recomp/emit.py`, `prepare/recomp/emit.cpp`, `prepare/recomp/recomp.cpp`.

**Testing:**
- `tests/*_test.cpp`: unit tests (built with `-DNX_TESTS=ON`).
- `prepare/io/prepare_io_test.cpp`, `prepare/prepare_e2e_test.cpp`, `prepare/prepare_launcher_test.cpp`: prepare tests.
- `prepare/recomp/recomp_test.cpp`, `recomp_source_test.cpp`: recompiler tests.
- `tools/native_scene/test_*.py`, `tools/native_scene/*/test_*.py`, `tools/native_scene/**/*_test.cpp`: native renderer.
- `tools/native_scene/feedback/frame_clock_test.cpp`, `tools/native_scene/live_probe/test_live_render.cpp`.

## Naming Conventions

**Files:**
- C++ sources and headers: `snake_case.cpp` / `snake_case.h`. Prefix groups:
  - `hle_<service>.cpp` (guest service implementation, e.g. `hle_fs.cpp`, `hle_ldn.cpp`).
  - `svc_<area>.cpp` (SVC families: `svc_account.cpp`, `svc_hid.cpp`, `svc_nfp.cpp`, `svc_process.cpp`, `svc_time.cpp`).
  - `nvn_<topic>.cpp` in `runtime/src/nvn/` (e.g. `nvn_replay.cpp`, `nvn_present.cpp`).
  - `platform_<os>.cpp` and `platform_<os>_<feature>.cpp` (e.g. `platform_android_audio.cpp`).
  - `memguard_<os>.cpp` for the OS-specific memory guard.
  - `save_<topic>.cpp`, `nextendo_<topic>.cpp`, `ldn_<topic>.cpp`, `nfp_host.cpp`, `amiibo_*.cpp`.
  - `emit_<family>.cpp` in `prepare/recomp/` and `recomp/` (instruction families: `emit_int`, `emit_fp`, `emit_neon`,
    `emit_neon_wide`, `emit_sdk20`, `emit_vldst`, `emit_ext`).
  - `*_test.cpp` for C++ tests; `test_*.py` for Python tests.
- Generated headers and includes: `*_spirv.inc` (SPIR-V blobs included from `.cpp`), `*.inc` for data-like code
  (`emblem.inc`, `camera_color_operations.inc`, `park_surface_vulkan.inc`).
- Game versions: `v<major>_<minor>_<patch>.cpp` (`games/acnh/v3_0_3.cpp`), `hooks-<version>.txt`, `hooks.txt` (3.0.2).
- Patch files: `speedfix-<version>.pchtxt` (IPS-style patch text), `*.patch` for upstream fixes.
- Native renderer shaders: `<pass>.vert`, `<pass>.frag`, `<pass>.comp`, `<pass>.glsl` (shared includes), `*.hlsl`,
  `*.hlsli`. Source of truth for the shaders named in `tools/native_scene/SHADERS.md`.
- Documentation: `UPPERCASE.md` in `docs/` and in capture folders (`README.md`, `VIEWER.md`, `SHADERS.md`,
  `FRAME_CLOCK.md`, `SPEEDFIX.md`).
- Capture tool entry points: `run.py`, `verify*.py`, `overlay.py`, `summarize.py`, `normalize.py` per folder.
- Snapshots and captures are the binary contracts `NXS1` (catalog, `.nxs`) and `NXF` (frame stream, `.nxf`).

**Directories:**
- Lowercase with underscores or single words: `runtime/src/nvn/`, `tools/native_scene/water_capture/`, `prepare/io/`.
- Capture folders end in `_capture` (e.g., `sky_capture/`, `hud_capture/`) and the diagnostic probes end in `_probe`
  or `live_probe/`.
- Platform and game names are lowercase: `games/acnh/`, `android/`, `tools/maxwell/`.

**Identifiers in code:**
- Namespaces: `nx` (runtime), `nx::plat` (platform), `nx::game`, `nx::nextendo`, `nx::save_unlink`,
  `native_scene::<feature>` (native renderer), `prep` (prepare API).
- Macros for registration: `NX_HLE`, `NX_HLE_CAT`, `NX_GAME_API`, `NX_GAME_ABI`, `NX_GAME_DYNAMIC`, `NX_HAS_SUBSDK0`,
  `NX_REPLAY_THREAD` (environment switch).
- Environment switches: uppercase `NX_*` (`NX_TRACE`, `NX_PRESENT_PASS`, `NX_CALL_TABLE`, `NX_REPLAY_THREAD`).

## Where to Add New Code

**New guest service function (HLE):**
- Implementation: `runtime/src/hle_<service>.cpp` (add a file if the service is new). Register with `NX_HLE("symbol", fn)`.
- Data layout: `runtime/src/types/<service>.h`.
- Tests: `tests/<service>_test.cpp` with an `add_executable` block in `CMakeLists.txt` under `NX_TESTS`.

**New SVC family:**
- Implementation: `runtime/src/svc_<area>.cpp`. Dispatched from `runtime/src/kernel.cpp`.

**New NVN entry point or post pass:**
- Implementation: `runtime/src/nvn/nvn_<topic>.cpp` with its declarations in `runtime/src/nvn/nvn.h` or
  `nvn_vk.h`. Add GLSL in `tools/shaders/<pass>/` and regenerate `*_spirv.inc` with `tools/gen_spirv_inc.py`.
- Tests: `tests/` (examples: `tests/tiling_test.cpp`, `tests/astc_test.cpp`, `tests/shader_cache_test.cpp`).

**New platform feature:**
- Implementation: `runtime/src/platform_<os>.cpp` for each OS that supports it. The shared interface is
  `runtime/src/platform.h`; add any new method there first.

**New game (or new build of ACNH):**
- Create `games/<game>/game.cpp` implementing `nx/game.h`.
- For a new ACNH build: add `games/acnh/hooks-<version>.txt` and `games/acnh/v<major>_<minor>_<patch>.cpp`, then add
  a line to `games/acnh/versions.txt` (procedure in `docs/VERSIONS.md`).
- Select with `-DNX_GAME=<game>` (`CMakeLists.txt`).

**New game-level instruction hook:**
- Declare the hook in `games/acnh/` (for example `native60.cpp`) and list the instruction in its
  `games/acnh/hooks-<version>.txt`.

**New recompiler instruction support:**
- Implement in `recomp/emit_<family>.py` and `prepare/recomp/emit_<family>.cpp`. Keep both in sync (the C++ port is what
  the launcher runs). Validate against Unicorn through `tests/` (`tests/jump_tables.txt`, `tests/switch_fuzz.py`).

**New launcher page or flow:**
- Page: `launcher/pages.cpp` (state and drawing). Pipeline logic: `launcher/pipeline.cpp`. Strings:
  `runtime/src/ui/i18n_launcher.inc`.
- Tests: `tests/launcher_ini_test.cpp`, `tests/update_url_test.cpp`, `tests/shortcut_test.cpp`.

**New prepare stage:**
- Stage logic in `prepare/prepare.cpp` (driver) with its declaration in `prepare/prepare.h`. Pack or read helpers go in
  `prepare/io/`. Add the stage to the table in `prepare/README.md`.

**New setting in the in-game UI:**
- Page or item: `runtime/src/ui/settings.cpp`. Strings: `runtime/src/ui/i18n.cpp`. Follow `docs/UI_DESIGN.md`.

**New Android screen:**
- Java: `android/java/io/github/acnhrecomp/<Screen>.java`. Native hook in `runtime/src/platform_android*.cpp`.

**New native renderer feature:**
- Renderer: `tools/native_scene/<feature>.h` (pattern used by `fire_smoke.h`, `park_surface.h`) plus `.vert`/`.frag`
  shaders at the top level of `tools/native_scene/`, registered in `tools/native_scene/CMakeLists.txt`.
- Capture analysis: a new `tools/native_scene/<feature>_capture/` folder with its own `README.md` and entry scripts.
- Test: `tools/native_scene/test_<feature>.py` or `test_<feature>.cpp`, listed in CMake when C++.

**Utilities:**
- Shared host helpers: `runtime/src/` (for example `sha256.h`, `guest_path.h`, `ini_file.h`, `ini_key.h`).
- Build-time generators: `tools/` (Python) with output committed as `.inc`/`.h`, or written into `gen/` by `prepare`.

## Special Directories

**`private/`:**
- Purpose: Player's game folder, generated code (`private/gen`, `private/acnh/gen`), builds (`private/acnh/build`),
  captures, third-party downloads, native renderer builds.
- Generated: Yes. Committed: No (`.gitignore` line 2).

**`gen/` (default `NX_GEN_DIR` is `private/gen` or `private/<game>/gen`):**
- Purpose: Recompiled module sources (`main/`, `sdk/`, `subsdk0/`), written by `recomp` or `acnh_prepare`.
- Generated: Yes. Committed: No (`.gitignore` `/gen/` and `private/`).

**`.planning/`:**
- Purpose: GSD planning output (this document's directory is `.planning/codebase/`).
- Generated: Yes. Committed: Yes, when the project's workflow adds it.

**`.claude/`:**
- Purpose: Claude Code worktree metadata for this checkout. Not part of the build.

**`third_party/capstone/`:**
- Purpose: Vendored disassembler (AArch64 only). Generated: No. Committed: Yes.

**`runtime/src/nvn/*_spirv.inc`, `runtime/src/ui/*_spirv.inc`:**
- Purpose: SPIR-V shader bytes compiled into the runtime.
- Generated: Yes (by `tools/gen_spirv_inc.py` and `tools/gen_shaders.py`). Committed: Yes.

## Notes

- `4 1` at the repository root is a tracked file whose contents are a single path string
  (`private/hall-garland-parity/.../dump_frames.pending`). It is a stray artifact, not part of any build.
- Only `games/acnh/` exists. `NX_GAME` defaults to `hades` in `CMakeLists.txt` (line ~62), which has no folder;
  configure with `-DNX_GAME=acnh`.
- `docs/` is the documentation root. Its files are referenced by relative links in `README.md` and in
  `tools/native_scene/*/README.md`. Some referenced paths (for example `docs/nvn/DEBUG.md`, `docs/PHASE4.md`, cited in
  source comments such as `runtime/src/nvn/nvn_replay.cpp`) are not tracked in this worktree.

---

*Structure analysis: 2026-12-16*
