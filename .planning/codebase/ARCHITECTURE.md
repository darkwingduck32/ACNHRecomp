<!-- refreshed: 2026-12-16 -->
# Architecture

**Analysis Date:** 2026-12-16

## System Overview

```text
┌──────────────────────────────────────────────────────────────────────────────┐
│                         Player-side tools (not game code)                    │
│  launcher/ (first-run GUI)      prepare/ (acnh_prepare, C++ port of recomp) │
│  tools/setup_acnh.py, tools/*.sh (build + launch scripts)                    │
└───────────────┬───────────────────────────────┬──────────────────────────────┘
                │ runs stages on player's        │ generates C++ for each module
                │ ExeFS/RomFS (private/)         ▼
                │                   ┌──────────────────────────────┐
                │                   │ recomp/ (Python, Capstone)   │
                │                   │ prepare/recomp/ (C++ port)   │
                │                   │  AArch64 -> C++ functions     │
                │                   └──────────────┬───────────────┘
                │                                  │ gen/<module>/ (main, sdk, subsdk0)
                ▼                                  ▼
┌──────────────────────────────────────────────────────────────────────────────┐
│ Game binary: CMake target ${NX_GAME} = runtime/src/* + generated modules     │
│                        + games/<NX_GAME>/ (game.cpp, hooks, diag)            │
│                                                                              │
│  platform_{win,linux,mac,android}.cpp  ── entry, window, SDL events ──┐     │
│                                                                       ▼     │
│  main.cpp (boot)  ─> loader.cpp (ModuleInfo link, thunks, HLE registry)     │
│                   ─> kernel*.cpp, ipc.cpp (Horizon kernel, IPC, SVCs)        │
│                   ─> hle_*.cpp (nn::fs, nn::hid, nn::audio, nn::ldn, ...)    │
│                   ─> nvn/* (NVN API -> command recording -> replay -> Vulkan)│
│                   ─> ui/* (Dear ImGui settings), saves*, nextendo*, nookkit  │
└──────────────────────────────────────────────────────────────────────────────┘
                                  │ typed frames (optional, diagnostic only)
                                  ▼
┌──────────────────────────────────────────────────────────────────────────────┐
│ tools/native_scene/ — standalone Vulkan renderer/viewer and live DLL         │
│ (consumes game-published scene data; separate CMake project)                 │
└──────────────────────────────────────────────────────────────────────────────┘
```

## Pattern Overview

**Overall:** Ahead-of-time static recompilation of a Nintendo Switch guest program, linked against a host runtime that
reimplements the console's kernel, services, and GPU API (NVN) natively. It is explicitly not an emulator: the game's
AArch64 code runs as compiled host C++ (`README.md`, "How it works").

**Key Characteristics:**
- Guest memory is host memory. Modules are mapped at fixed addresses (`0x40_0000_0000` on Linux, shifted on macOS per
  `runtime/include/nx/runtime.h`), so guest pointers are host pointers and no translation layer exists.
- Two generated modules are linked per game build: `main` (the game) and `sdk` (libc, libc++, `nn::os`, `nn::fs`),
  plus `subsdk0` (`nn::movie`) for ACNH (`runtime/src/main.cpp`, `#ifdef NX_HAS_SUBSDK0`).
- Game-specific code is isolated behind one interface: `games/<NX_GAME>/` implements `nx/game.h`; the build selects it
  by CMake cache variable `NX_GAME` (`CMakeLists.txt` line ~62). Shared runtime never names ACNH directly beyond
  `games/acnh/`.
- Platform-specific code is isolated behind `runtime/src/platform.h`. One implementation per OS entry file is compiled
  into the executable (`platform_win.cpp` + `platform_sdl.cpp`, `platform_linux.cpp`, `platform_mac.cpp`,
  `platform_android.cpp`).
- Graphics is recorded and replayed: NVN calls from the game are recorded into command lists, and a replay worker
  translates them into Vulkan submissions (`runtime/src/nvn/nvn_worker.cpp`, `nvn_replay.cpp`).
- Shaders are translated offline (Maxwell -> SPIR-V through `tools/maxwell/` and the Ryubing translator), not at
  runtime; `runtime/src/nvn/*.inc` holds generated SPIR-V blobs.
- The player never receives game data from the project. `prepare/` and `launcher/` run on the player's own extracted
  folder and produce a game folder under `private/` (see `prepare/README.md`).

## Layers

**Recompiler (offline, build-time):**
- Purpose: Turn each NSO module's AArch64 functions into C++ with `goto`-based branches, `switch` jump tables, and
  indirect-call dispatch tables.
- Location: `recomp/` (Python reference, entry `recomp/__main__.py`) and `prepare/recomp/` (C++ port used by
  `acnh_prepare`, entry `prepare/recomp/recomp_cli.cpp`). Both implement the same emitter family: `emit*.py/.cpp`,
  `regcache.*`, `jumptables.*`, `clobbers.*`, `analysis.*`, `ehframe.py`, `nso.*`.
- Contains: instruction decoders (on `third_party/capstone/`), emitters per instruction class (`emit_int`, `emit_fp`,
  `emit_neon`, `emit_neon_wide`, `emit_vldst`, `emit_sdk20`), register cache, unwinding tables.
- Depends on: Capstone (`third_party/capstone/`), the NSO layout of the player's `exefs/`.
- Used by: `prepare/` stage "Recompile" writes `gen/<module>/`; CMake compiles the output as `${NX_GAME}` object libraries.

**Preparation (player-side, runtime-independent):**
- Purpose: Build the per-player game folder from the player's own ExeFS/RomFS: analysis images, recompiled modules,
  shader packs, `romfs.pak`, and the game library compiled with bundled zig.
- Location: `prepare/` (`prepare.cpp` stage driver, `prepare.h` API `prep::start/status/cancel`), `prepare/io/`
  (container probing, PAK packing), `prepare/gamelib/` (the library the game links, including `soft_fma.c`),
  `prepare/prepare_cli.cpp` (`acnh_prepare`), `prepare/prepare_jni.cpp` (Android).
- Contains: stage list (Check, ExeFS, Recompile, Shaders, Packs, Compile, Finish) documented in `prepare/README.md`.
- Depends on: `recomp/`-equivalent code, `tools/maxwell` shader tool, zig.
- Used by: the launcher's Prepare page (`launcher/prepare_job.cpp`) and the Android `Prepare*.java` screens.

**Launcher (player-facing front end, no game code):**
- Purpose: First-run and continuing UI: pick folders, check the machine (`launcher/cpu_check.cpp`), prepare, manage
  shortcuts, update check, then start the game.
- Location: `launcher/main.cpp`, `launcher/pages.cpp` (screens), `launcher/pipeline.cpp`, `launcher/prepare_job.cpp`,
  `launcher/files.cpp`, `launcher/ini.cpp` (game.ini/launcher ini), `launcher/desktop.cpp`, `launcher/shortcut.h`.
- Contains: the page state machine and the bridge to `prepare`. The header states: "It holds no game code, no keys and
  reads no game container (NSP, XCI, NCA)" (`launcher/launcher.h`).
- Depends on: `prepare/` (linked via `prepare/prepare.cmake`), `runtime/src/ui/i18n_launcher.inc` for strings.
- Used by: the player (desktop `recomplauncher.json`, `Jogar ACNH.command`, Android `android/java/.../Home.java`).

**Runtime (shared host runtime, the game process):**
- Purpose: Be the dynamic loader, the Horizon kernel, the service layer, and the GPU/audio/input backends.
- Location: `runtime/src/` (141 top-level files plus `nvn/` 84, `types/` 22, `ui/` 18, `mtl/` 2, `mbedtls/` 2) and
  public headers `runtime/include/nx/` (`runtime.h`, `cpu.h`, `guest.h`, `game.h`, `module.h`, `module` tables,
  `keyboard_input.h`, `cpu_jpeg.h`).
- Contains:
  - Loader and linker: `runtime/src/loader.cpp` (`load_modules`, symbol resolution, thunks, HLE name registry),
    `runtime/src/main.cpp` (`nx::boot`, `nn_main`, init-array and TLS handling).
  - Kernel: `kernel.cpp`, `kernel_state.h`, `kernel_sync.cpp`, `kernel_watch.cpp`, `svc_*.cpp` (SVC families),
    `ipc.cpp`/`ipc.h` (Horizon IPC/CMIF, types in `types/cmif.h`).
  - Services: `hle_*.cpp` implement `nn::*` by name (`hle_fs.cpp`, `hle_hid.cpp`, `hle_audio.cpp`, `hle_ldn.cpp`,
    `hle_nfp.cpp`, `hle_ssl.cpp`, `hle_hostnet.cpp`, ...). Each file registers its symbols with `NX_HLE`.
  - Memory: `memory.cpp`, `memguard_{win,linux,mac,android}.cpp`, `write_watch.cpp`, `cpu_guard.cpp`.
  - Graphics: `nvn/` (NVN API, recording, replay, present, temporal/FSR/framegen), `vk_*.cpp/h`, `vk_gen.cpp/h`
    (generated Vulkan dispatch), `mtl/` (Metal shader source for macOS).
  - Input, audio, UI: `hle_hid.cpp`, `pad_keys.h`, `sdl_audio_*`, `platform_sdl.cpp`, `ui/` (ImGui settings).
  - Persistence and accounts: `saves.cpp`, `save_storage.cpp`, `save_profiles.cpp`, `save_lock.cpp`, `save_unlink.cpp`,
    `users.cpp`, `game_folder.cpp`, `config.cpp`, `ini_file.h`.
  - Mods and network: `mod_manager.cpp`, `nookkit.cpp`, `nextendo*.cpp`, `ldn_net.h`, `ldn_lan.cpp`, `ldn_link.cpp`.
- Depends on: the game through `nx/game.h` (`games/<game>/game.cpp`), platform through `platform.h`, and SDL3, Vulkan,
  libvpx, mbedTLS (`runtime/src/mbedtls/`), Dear ImGui, and Discord presence (`discord_presence.cpp`).
- Used by: the game executable only; not linked into the launcher or prepare executables.

**Game layer (per-title, `games/<NX_GAME>/`):**
- Purpose: Everything only the title needs: its name, program ID, data folder, per-version hooks, and diagnostics.
- Location: `games/acnh/game.cpp` (`game::kInfo`), `games/acnh/v1_0_0.cpp`, `v2_0_7.cpp`, `v3_0_3.cpp` (version-specific
  hooks), `games/acnh/native60.cpp` and `native60_diag.cpp`, `games/acnh/pointer.cpp`, `games/acnh/diag.cpp`,
  `games/acnh/types/*.h` (ACNH and engine struct layouts: `agl.h`, `lp.h`, `nn.h`, `sead.h`, `game.h`),
  `games/acnh/versions.txt` (build id to version to hook file), `games/acnh/hooks*.txt` (instruction hook lists).
- Depends on: `runtime/include/nx/game.h` (interface), `nx/guest.h`.
- Used by: `runtime/src/main.cpp` via `game::kInfo` and the `game::` callbacks.

**Native scene renderer (diagnostic / experimental, separate build):**
- Purpose: Draw island and interior scenes in Vulkan from game-published typed scene data, bypassing guest graphics
  recording (launch-exclusive mode, `tools/native_scene/README.md`).
- Location: `tools/native_scene/` with its own `CMakeLists.txt`. Standalone executables: `main.cpp`
  (`native_scene_renderer`), `window_main.cpp` (viewer), `render.cpp` / `render.h` / `render_vulkan.h`, `snapshot.cpp`
  (`NXS1` catalog), `frame_stream.h` (`NXF`), `live_channel.h`, `live_assets_channel.h`, `design_channel.h`.
  Live in-game DLL: `tools/native_scene/live_probe/` (`live_render.cpp`).
- Contains: capture-analysis Python packages (`*_capture/`, `feedback/`, `shoreline/`, `terrain_material/`,
  `terrain_bypass/`, `water_capture/`) and shaders (`*.vert`, `*.frag`, `*.glsl`, `*.comp`).
- Depends on: Vulkan headers and glslang at build time; game-published data via `frame_stream.h`/`live_channel.h`.
- Used by: `runtime/src/hle_album.cpp` includes `tools/native_scene/album_capture_channel.h` (see Anti-Patterns).

**Tooling and scripts:**
- Purpose: Build, package, release, and debugging helpers.
- Location: `tools/` (Python and shell: `setup_acnh.py`, `acnh_version.py`, `nso2bin.py`, `pack_romfs.py`,
  `pack_spirv.py`, `gen_vk.py`, `gen_shaders.py`, `gen_mods.py`, `package_release_{win,mac,linux}.sh`, `intel/`, `bc/`,
  `play/`, `fonts/`, `maxwell/`, `shaders/`), `tests/` (C++ and Python tests), `.github/workflows/build.yml`.

## Data Flow

### Primary Request Path (game startup)

1. The platform entry point is `main()` in `runtime/src/platform_win.cpp:339` (also `platform_linux.cpp:864`,
   `platform_mac.cpp:926`). It starts the game thread with a 64 MiB stack and calls `nx::boot()` (`platform_win.cpp:329`).
2. `nx::boot()` (`runtime/src/main.cpp:216`) initializes memory (`memory_init`) and the kernel (`kernel_init`), then
   calls `load_modules(...)` with `main`, `subsdk0`, `sdk` from the generated `nx_module_*` tables
   (`runtime/include/nx/module.h`), data root `plat::data_root() + "/analysis"`.
3. Each module's `DT_INIT` and `.init_array` run through `init_module` (`main.cpp:134`) after the libc registration, with
   the SDK initialized first.
4. A main thread is created (`create_main_thread(16ull << 20)`), then `nn::init::Start` is entered with the
   `__rtld_*` HLE thunks as callbacks (`main.cpp:216-260`). Game code continues from there (`nn_main` at `main.cpp:150`).

### Graphics Path (guest draw call to host pixels)

1. The game calls NVN functions by name. The only NVN symbol the game links is `nvnBootstrapLoader`, which returns
   runtime implementations (`runtime/src/nvn/nvn_trace.cpp`).
2. Object creation and state go to `runtime/src/nvn/nvn_objects.cpp`, `nvn_texture_layout.cpp`, `nvn_sets.cpp`,
   `nvn_pipeline.cpp`. Command recording is in `nvn_cmd.cpp` and `nvn_draw.cpp`.
3. `nvnQueueSubmitCommands` queues the recorded lists; the replay thread (`nvn_worker.cpp`, disabled by
   `NX_REPLAY_THREAD=0`) replays them into a Vulkan command buffer (`nvn_replay.cpp`, `nvn_draw.cpp`). Parallel replay
   workers are described in `docs/PARALLEL_REPLAY.md`.
4. `nvnQueuePresentTexture` hands the window texture to `nvn_present.cpp`, which draws it into the swapchain image
   through a render pass (or blits when `NX_PRESENT_PASS=0`). Optional post passes: `nvn_fsr_spirv.inc` (FSR 1),
   `nvn_temporal.cpp`/`nvn_temporal_dlss.cpp`, `nvn_framegen.cpp`, `nvn_hdr_*`, `nvn_ultrawide.cpp`.
5. Shaders are looked up by the hash of the Maxwell code block in the packed `spirv.pak` produced by `prepare/`, through
   `runtime/src/nvn/nvn_shaders.cpp` and `nvn_pipeline_cache.cpp`.

### Input and Service Calls

1. Platform events are read on the platform main thread (`platform_sdl.cpp`), converted into pad/touch state
   (`pad_keys.h`, `touch_layout.cpp`, `finger_queue.h`), and read by the game through `hle_hid.cpp` and `svc_hid.cpp`.
2. Service calls resolved by name go through the HLE registry (`NX_HLE` in `runtime/src/hle_*.cpp`) rather than IPC
   unless the game uses a raw IPC session, which goes through `ipc.cpp`.
3. File access goes to host folders: `rom:` to `private/extract/romfs`, `save:` to `private/user/save/<mount>`, add-on
   content to `private/aoc/<index>` (`runtime/src/hle_fs.cpp` header).

### Launcher to Game

1. The launcher reads the player's folder, runs `prep::start()` (`prepare/prepare.h`) if needed, shows progress from
   `prep::status()`, then starts the built game executable (`launcher/pipeline.cpp`, `launcher/prepare_job.cpp`).
2. The game executable reads `game.ini` (`runtime/src/config.cpp`, `runtime/src/ini_file.h`) and game folder metadata
   (`runtime/src/game_folder.cpp`).

### Native Scene (optional diagnostic path)

1. The game publishes per-frame typed scene inputs through `tools/native_scene/live_probe/` (in-process DLL) or
   `runtime/src/hle_album.cpp` (album capture channel).
2. `native_scene_viewer.exe` (`tools/native_scene/window_main.cpp`) or `native_scene_renderer.exe`
   (`tools/native_scene/main.cpp`) consume `NXS1` catalogs and `NXF` streams, own their Vulkan device and swapchain, and
   present independently of guest graphics (`tools/native_scene/README.md`).

**State Management:**
- Guest state: one `CPU` struct per thread, with `x[31]`, `v[]`, flags (`runtime/include/nx/cpu.h`); compiled functions
  hold most registers in locals and write back only around calls (`recomp/regcache.py`, `prepare/recomp/regcache.cpp`).
- Host runtime global state is module-level in `runtime/src/loader.cpp` (`g_modules`, `g_exports`, `g_thunks`,
  `g_frame`, `g_log_path`) and `runtime/src/kernel_state.h`.
- NVN state is keyed by guest object address (`nvn_vk.h`: "a host object keyed by the guest object's address").

## Key Abstractions

**`nx::ModuleInfo` / `nx::LoadedModule`:**
- Purpose: Describe a generated module (base, relocations, symbols, init arrays, segments) and its runtime instance.
- Examples: `runtime/include/nx/module.h`, `runtime/include/nx/runtime.h` (`struct LoadedModule` at line ~79),
  generated `table.cpp` in each `gen/<module>/` directory.
- Pattern: Generated data consumed by the loader; names are prefixed per module so several modules link into one program
  (`recomp/__main__.py` docstring).

**`HleRegistrar` and `NX_HLE` (host implementation by name):**
- Purpose: Register a host function under a guest-visible symbol name at static-init time.
- Examples: `runtime/include/nx/runtime.h:102-104`, used throughout `runtime/src/hle_*.cpp`.
- Pattern:
  ```cpp
  #define NX_HLE(sym, fn) static ::nx::HleRegistrar NX_HLE_CAT(hle_reg_, __LINE__)(sym, fn)
  ```
  Add a new service function by writing a `static` function and one `NX_HLE("symbol", fn);` line in the matching
  `hle_*.cpp`.

**`HookRegistrar` (instruction hooks):**
- Purpose: Make a specific instruction in `main` call runtime code before its normal execution (`--hooks <file>`).
- Examples: `runtime/include/nx/runtime.h:106-112`, `games/acnh/hooks*.txt`, `games/acnh/native60.cpp`,
  `runtime/src/nvn/nvn_ultrawide.cpp`.
- Pattern: Hooks are listed per build id in `games/acnh/versions.txt`; a build without a hook list runs unhooked.

**`VariantRegistrar` (patched bodies):**
- Purpose: Provide a patched function body next to the original (`.pchtxt` variants), selected at run time by
  `nx_variant_on`.
- Examples: `runtime/include/nx/runtime.h:95`, `prepare/recomp/acnh/speedfix-3.0.3.pchtxt`, `prepare/recomp/acnh/SPEEDFIX.md`.

**`nx::game::Info` / game interface:**
- Purpose: What the shared runtime asks of the title (name, program ID, data folder, extra data offsets, pointer
  adjustments).
- Examples: `runtime/include/nx/game.h`, `games/acnh/game.cpp:17` (`game::kInfo`).
- Pattern: The runtime calls game hooks after static constructors and before `nnMain`, "patch globals, add virtual files"
  (`runtime/include/nx/game.h`).

**Platform interface:**
- Purpose: OS services the runtime needs (data root, settings, window, audio, input, file dialogs, logs).
- Examples: `runtime/src/platform.h`; implementations `platform_win.cpp`, `platform_linux.cpp`, `platform_mac.cpp`,
  `platform_android.cpp` (plus `platform_android_audio.cpp`, `platform_android_input.cpp`, `platform_android_rumble.cpp`).
- Pattern: The game library and the platform are both compiled into the same executable on desktop; on Android the game
  code is a separate `lib<game>_game.so` loaded by the platform (`main.cpp`, `NX_GAME_DYNAMIC` branch).

**Command-list recording and replay (NVN):**
- Purpose: Decouple the game's render thread from Vulkan submission.
- Examples: `runtime/src/nvn/nvn_worker.cpp` (queue and replay thread), `nvn_replay.cpp` (command list lookup
  "by handle, once per submit"), `nvn_per_thread.h` (per-thread caches), `nvn_parallel.cpp`.
- Pattern: The game waits only where NVN requires it (`nvnSyncWait`, `nvnQueueFinish`, memory pool finalization, present
  queue depth of two), per the header comment in `nvn_worker.cpp`.

**Typed scene channels (native renderer):**
- Purpose: Versioned binary contracts between the game process and the renderer.
- Examples: `tools/native_scene/live_channel.h`, `frame_stream.h`, `live_assets_channel.h`, `snapshot.h`
  (catalog `NXS1`), `feedback/frame_clock.h`.

## Entry Points

**Game executable (`${NX_GAME}`):**
- Location: `runtime/src/platform_win.cpp:339` (`int main()`), `runtime/src/platform_linux.cpp:864`,
  `runtime/src/platform_mac.cpp:926`, `runtime/src/platform_android.cpp` (`ANativeActivity_onCreate`, `-u` link option
  in `CMakeLists.txt`).
- Triggers: Player starts the built executable from the game folder (`Jogar ACNH.command`, `tools/launcher.sh`,
  `tools/acnh_linux.sh`, `tools/acnh_mac.sh`) or the launcher's start action.
- Responsibilities: Start `nx::boot()` on its own thread and then run the SDL/Cocoa/Android event loop.

**Launcher (`acnhrecomp_launcher`):**
- Location: `launcher/main.cpp`, target defined in `launcher/launcher.cmake` (`NX_LAUNCHER` option in `CMakeLists.txt`).
- Triggers: Player opens the app; or `tools/setup_acnh.py` run as a child process from a checkout.

**Preparation CLI (`acnh_prepare`):**
- Location: `prepare/prepare_cli.cpp` (`main`), built by `prepare/prepare.cmake`.
- Triggers: Launcher's Prepare page, or direct command line (`prepare/README.md` usage block).

**Recompiler (Python):**
- Location: `recomp/__main__.py` (`python -m recomp <module.nso> <out dir> --name main --base 0x4000000000`).
- Triggers: `tools/setup_acnh.py` and the C++ port in `prepare/recomp/recomp_cli.cpp` (current path used by the
  launcher).

**Build and test:**
- Location: `CMakeLists.txt` (`NX_GAME`, `NX_TESTS`, `NX_LAUNCHER`, `NX_GAME_FROM_FOLDER`, `NX_X86_LEVEL` options);
  `tests/*.cpp` and `tests/*.py` built only with `-DNX_TESTS=ON`.
- CI: `.github/workflows/build.yml` (jobs `version`, `windows` on `windows-2022`, `macos` on `macos-15`,
  `linux` on `ubuntu-22.04`) and `.github/workflows/discord-guard.yml`.

**Native renderer:**
- Location: `tools/native_scene/CMakeLists.txt` (standalone project; `NATIVE_SCENE_BUILD_VIEWER`,
  `NATIVE_SCENE_BUILD_LIVE_PROBE`, `NATIVE_SCENE_BUILD_TESTS`), `tools/native_scene/main.cpp`,
  `tools/native_scene/window_main.cpp`.

## Architectural Constraints

- **Threading:** Guest code runs on threads created by the runtime, each with a `CPU` context and TLS block from
  `kernel.cpp`. The platform main thread owns SDL events and the pad; the UI presenter thread owns ImGui
  (`runtime/src/ui/ui.h` header). The NVN replay thread (`nvn_worker.cpp`) and optional parallel replay workers
  (`nvn_parallel.cpp`) own Vulkan submission; everything under the GPU lock in `nvn_vk.h` runs with it held.
- **Global state:** `runtime/src/loader.cpp` (`g_modules`, `g_exports`, `g_thunks`, `g_thunk_by_name`, `g_frame`,
  `g_log_file`); `runtime/src/main.cpp` (`game_module`, `game_longjmp` on Android); `runtime/src/nvn/nvn_vk.cpp` and
  `nvn_replay.cpp` (per-submit call table); `runtime/src/ui/settings.cpp` (settings state).
- **Fixed address map:** Guest addresses are reserved ranges (`runtime/include/nx/runtime.h` address-space comment).
  Changing `NX_BASE` in `nx/cpu.h` changes the ABI of the game library (`CMakeLists.txt`, `NX_GAME_ABI`).
- **Generated code ABI:** `runtime/include/nx/cpu.h` is part of the game library's ABI (`runtime/include/nx/guest.h`
  comment); edits there force regeneration of every module in `gen/`.
- **Reverse dependency (native renderer into runtime):** `runtime/src/hle_album.cpp` includes
  `tools/native_scene/album_capture_channel.h`. The runtime therefore depends on a path under `tools/`.
- **Build-time generated sources:** `runtime/src/nvn/*_spirv*.inc`, `runtime/src/ui/IconsLucide.h`, `gen/` (ignored by
  `.gitignore` as `/gen/`), `runtime/src/vk_gen.cpp` (from `tools/gen_vk.py`).
- **Player data never in git:** `.gitignore` excludes `private/`, `*.nso`, `*.npdm`, `*.spv`, `*.bntx`, `*.nca`, etc.
  Runtime data roots are `private/acnh`, `private/extract`, `private/user`, `private/aoc` (see `runtime/src/hle_fs.cpp`
  and `games/acnh/game.cpp`).
- **Single title at a time:** One `NX_GAME` per CMake configuration; `games/` contains only `acnh`.

## Anti-Patterns

### Runtime including tools/ headers

**What happens:** `runtime/src/hle_album.cpp:24` includes `../../tools/native_scene/album_capture_channel.h` and uses
`native_scene::album_capture::Channel` (line 87).
**Why it's wrong:** A shipped runtime source depends on an experimental diagnostic tree that is built as a separate
CMake project and has its own build requirements (Vulkan headers, glslang). Changes under `tools/native_scene/` can break
the game build.
**Do this instead:** Put channel contracts used by the runtime into `runtime/src/` (for example beside `ipc.h` or
`save_log.h`) and have `tools/native_scene/` include them, as `tools/native_scene/live_channel.h` already contracts with
the game.

### Game-specific constants in shared runtime

**What happens:** Title-specific code sits in shared runtime files. Examples: `runtime/src/nvn/nvn_ultrawide.cpp`
(wider aspect-ratio fixes that `games/acnh/versions.txt` ties to ACNH build addresses) and `runtime/src/acnh_amiibo_hook.cpp`
(named for the title).
**Why it's wrong:** The shared runtime is meant to serve any title (`runtime/include/nx/game.h`, "everything that only
makes sense for one game lives there"). Moving code into `runtime/` makes future ports harder.
**Do this instead:** Place title-specific hooks, addresses, and types in `games/<game>/` (`games/acnh/hooks*.txt`,
`games/acnh/types/`) and expose only generic services in `runtime/`.

### Hard-coded hook addresses per build

**What happens:** Version-specific addresses live in `games/acnh/v1_0_0.cpp`, `v2_0_7.cpp`, `v3_0_3.cpp` and their
`hooks-*.txt` lists, selected by build id (`games/acnh/versions.txt`).
**Why it's wrong:** Each new game build needs a manual port and a new line in `versions.txt` (`docs/VERSIONS.md`). Unhooked
builds silently lose features (`games/acnh/versions.txt` header).
**Do this instead:** Add a `hooks-<version>.txt` and a `v<version>.cpp` per build, and register the build id in
`games/acnh/versions.txt`; do not add addresses to `game.cpp`.

## Error Handling

**Strategy:** Fatal errors abort through `fatal(...)` in the runtime (for example `nn::init::Start not found` in
`runtime/src/main.cpp`); recoverable paths return Horizon result codes (`types/*.h`, `svc_*.cpp`). The launcher reports
prepare stage errors through `prep::status()` (`prepare/prepare.h`) with exit codes 0, 1, 2, 4, 64 (`prepare/README.md`).

**Patterns:**
- Missing symbols are logged with `t_missing_name` (`loader.cpp`) and fall back to thunks.
- Unhandled instructions are reported by the recompiler in `report.txt` (`recomp/__main__.py` docstring).
- The launcher refuses incomplete folders and removes partial stages (`prepare/README.md`, "Finish").

## Cross-Cutting Concerns

**Logging:** `nx::log` writes to a file set by `g_log_path` under `g_log_lock` (`runtime/src/loader.cpp`), with a trace
switch from `NX_TRACE` or the `trace` platform setting (`runtime/src/main.cpp` `boot`). Debug overlays and timing logs:
`runtime/src/frame_stats.cpp`, `perf_hint.cpp`, `cpu_profile.cpp`.

**Validation:** Module and file probing in `prepare/io/` (`probe()` of ExeFS/RomFS picks) and
`runtime/src/game_folder.cpp`. Save file checks in `runtime/src/save_storage.cpp`.

**Authentication:** None for the game itself. Online-service replacement is in `runtime/src/nextendo*.cpp`
(including `nextendo_token.cpp`), and local network play is in `runtime/src/ldn_*.cpp`.

**Settings:** `runtime/src/config.cpp` and `runtime/src/ui/settings.cpp`; launcher ini in `launcher/ini.cpp`.

---

*Architecture analysis: 2026-12-16*
