# Technology Stack

**Analysis Date:** 2026-12-16

## Languages

**Primary:**
- C++20 - The runtime (`runtime/src/`, about 140 files plus `runtime/src/nvn/` with about 84 files), the launcher (`launcher/`), the preparation step (`prepare/`), and the game glue (`games/acnh/`). Set by `CMAKE_CXX_STANDARD 20` in `CMakeLists.txt`.
- C (C11-style) - Vendored and support code: `prepare/gamelib/cpu_model.c`, `prepare/gamelib/soft_fma.c`, and the vendored Capstone sources in `third_party/capstone/`.
- Python 3 - The static recompiler (`recomp/`: NSO loading, AArch64 decoding, C++ emission), the asset and shader tooling (`tools/`, about 900 tracked files including `tools/native_scene/`, `tools/maxwell/`, `tools/bc/`), and the test drivers (`tests/*.py`). No pinned Python version; the setup script only requires Python 3 and the README recommends 3.13 on Windows (`README.md` line 267).
- Java - The Android app shell (`android/java/io/github/acnhrecomp/*.java`: `Home.java`, `Prepare.java`, `PrepareNative.java`, `PrepareService.java`, `Picker.java`, `SignIn.java`, `DriverFile.java`, `TextInput.java`, `Screen.java`). Java tests live in `tests/DriverFileTest.java`. Built with JDK 17 (`tools/build_android.sh`).
- C# (.NET 10) - The offline Maxwell shader translator harness: `tools/maxwell/spirv_harness/SpirvHarness.csproj` and `tools/maxwell/spirv_harness/translator/Ryujinx.Graphics.Shader.csproj`, both `net10.0`. Built as NativeAOT.
- Objective-C++ and Swift - Apple-only Metal shader checks: `tests/metal_shader_check.mm` and `tools/maxwell/spirv_harness/msl_check.swift`.
- GLSL and SPIR-V - Shaders under `runtime/shaders/`, `tools/shaders/`, and `tools/maxwell/export_glsl.py`. Embedded as generated `.inc` headers (`runtime/src/nvn/nvn_*_spirv.inc`) by `tools/gen_spirv_inc.py` and `tools/gen_shaders.py`.
- Shell - POSIX and Bash scripts for packaging and setup (`tools/package_release_*.sh`, `tools/build_android.sh`, `tools/acnh_linux.sh`, `tools/acnh_mac.sh`). PowerShell for capture helpers (`tools/capture.ps1`, `tools/capture_burst.ps1`, `tools/record_run.ps1`, `tools/regress.ps1`).

## Runtime

**Target platforms (from `CMakeLists.txt` and the workflow):**
- Windows x86-64 - clang-cl with the MSVC C runtime (`CMakeLists.txt`, `if(WIN32)` block), built on `windows-2022` in CI.
- Linux x86-64 - Clang 18 or newer (CI uses clang-18 on `ubuntu-22.04`, tested with clang 21 per `README.md`). Optional `lld` is picked up automatically (`find_program(NX_LLD ...)`).
- macOS arm64 - Apple Clang with `MACOSX_DEPLOYMENT_TARGET 15.0` (CI on `macos-15`).
- Android arm64-v8a - NDK `28.2.13676358`, `android-35` platform, `build-tools 35.0.0`, `minSdkVersion 29`, `targetSdkVersion 35` (`android/AndroidManifest.xml`).

**x86-64 level:**
- `NX_X86_LEVEL` CMake cache variable: `v3` (default: AVX2, FMA, BMI1/2, F16C, LZCNT, MOVBE) or `v2` (SSE4.2, POPCNT). Release packages ship both `acnh` (v3) and `acnh_compat` (v2). Set in `CMakeLists.txt`; enforced at runtime by `runtime/src/cpu_guard.cpp` and `runtime/src/x86_level.h`.

**Package managers and build:**
- CMake 3.25 or newer (`cmake_minimum_required(VERSION 3.25)`). Ninja is the generator (`CMAKE_NINJA_FORCE_RESPONSE_FILE` on Windows).
- CMake `FetchContent` for mbedTLS, zstd, SPIRV-Cross (Apple only), and libadrenotools (Android only). See Key Dependencies below.
- `vcpkg` for libvpx, libvorbis, and zlib on Windows (`tools/setup_acnh.py` clones and bootstraps it; CI runs `vcpkg install ... --disable-metrics`). Triplet `x64-windows-static-md`.
- Python virtualenv created by `tools/setup_acnh.py` at `<T>/venv` (Windows: `venv/Scripts`). It installs the pip packages listed under Key Dependencies.
- Lockfile: Not detected. Versions are pinned in the scripts instead: `tools/setup_acnh.py` (`IMGUI = "1.91.9"`, `LLVM = "23.1.3"`, `capstone==5.0.7`), `tools/fetch_zig.py` (`VERSION = "0.17.0"`), `.github/workflows/build.yml` (`SDL3: "3.4.16"`, `VK_HEADERS: "1.4.357"`, `DOTNET: "10.0.x"`), and `CMakeLists.txt` (Vulkan SDK default `C:/VulkanSDK/1.4.357.0`).

**Test runner:**
- CTest, enabled by `NX_TESTS` (`option(NX_TESTS ...)` in `CMakeLists.txt`, `enable_testing()` near line 140). Standalone C++ test executables (`tests/*_test.cpp`).
- Python `unittest` for the recompiler, the asset tools, and the native_scene feedback tools (`tools/native_scene/**/test_*.py`).

## Frameworks

**Core (native runtime):**
- Custom Horizon OS / Switch runtime (`runtime/src/kernel*.cpp`, `runtime/src/ipc.cpp`, `runtime/src/svc_*.cpp`, `runtime/src/loader.cpp`). This is the project's own code, not a third-party framework.
- NVN graphics API reimplemented over Vulkan (`runtime/src/nvn/`), with a native Metal backend on Apple (`runtime/src/mtl/`, `docs/NATIVE_METAL.md`).
- Vulkan 1.4 headers (`VK_HEADERS: "1.4.357"`); the GPU driver supplies the loader on Windows and Linux. On macOS, MoltenVK comes from Homebrew (`brew install molten-vk vulkan-loader`).
- Dear ImGui 1.91.9 (`tools/setup_acnh.py`, `CMakeLists.txt` lines around 777-799): the settings screen in `runtime/src/ui/`. Compiled with `imgui_impl_vulkan.cpp` and `IMGUI_IMPL_VULKAN_NO_PROTOTYPES`. Optional: without `private/third_party/imgui` the screen is a stub.
- SDL3 3.4.16 - Window, input, audio, file pickers on desktop (`runtime/src/platform_sdl.cpp`). Windows uses SDL's VC development package; Linux and macOS use the system or Homebrew SDL3.

**Android:**
- Android NDK native code plus the Java shell (see Languages). Uses AAudio (`runtime/src/platform_android_audio.cpp`), Android input (`platform_android_input.cpp`), rumble (`platform_android_rumble.cpp`), and the Android Vulkan driver. Turnip (Mesa freedreno) drivers are loaded through libadrenotools (`tools/build_turnip.sh`, `CMakeLists.txt` `FetchContent_Declare(adrenotools ...)`).

**Shader and graphics tooling:**
- Ryujinx's Maxwell shader translator (`tools/maxwell/spirv_harness/translator/`, from a Ryubing/Ryujinx fork) - converts the game's Maxwell/NVN shader binaries to SPIR-V offline. Run as `tools/build_shader_tool.py` (NativeAOT, needs .NET 10 SDK).
- SPIRV-Cross (`vulkan-sdk-1.4.309.0` tag, Apple only) - SPIR-V to MSL for the Metal backend.
- AMD FidelityFX SDK 2.4 and NVIDIA DLSS (optional, Windows only, `private/third_party/ffx`, `private/third_party/dlss`) - temporal anti-aliasing (`runtime/src/nvn/nvn_temporal.cpp`, `nvn_temporal_dlss.cpp`). Only compiled when those folders exist (`CMakeLists.txt` around lines 714-747).
- Vulkan header generator: `tools/gen_vk.py`, matching the same registry version.

**Audio and media:**
- `libvpx` (VP9/VP8 decode for movies) and `libvorbis` plus `libogg` (audio). Found through pkg-config or `find_library` on Linux and macOS; vcpkg static on Windows; a prebuilt `private/third_party/libvpx-android` on Android (`tools/build_libvpx_android.sh`). Used by `runtime/src/hle_movie.cpp`.
- AAudio (Android) and SDL3 audio (desktop). The Linux CI job installs the ALSA, PulseAudio, and PipeWire development packages to build SDL3 from source (`.github/workflows/build.yml`).

**Testing:**
- CTest with standalone test executables (above).
- Python `unittest` (`tests/`, `tools/native_scene/**/test_*.py`).
- Unicorn (Python) - ARM64 CPU emulation used as the reference for the differential test `tests/difftest.py`.

**Build/Dev:**
- Clang and clang-cl 23.1.3 (Windows, fetched by `tools/setup_acnh.py`, `LLVM = "23.1.3"`). Linux and macOS use the system clang.
- ccache - optional, detected by `find_program(NX_CCACHE ccache)` in `CMakeLists.txt`.
- Zig 0.17.0 - Cross-compiler for the in-game preparation step on Android and for preparation tooling. Fetched by `tools/fetch_zig.py` with SHA-256 checks (`https://ziglang.org/download/`).
- Ninja, CMake (installed through pip by the setup script).

## Key Dependencies

**Fetched at configure time by CMake `FetchContent` (`CMakeLists.txt`):**
- mbedTLS 3.6.7 - TLS, X.509, and crypto for the guest's HTTPS and Nextendo sign-in. Downloaded from `https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.7/mbedtls-3.6.7.tar.bz2` with a pinned SHA-256. Threading config: `runtime/src/mbedtls/nx_mbedtls_config.h`.
- zstd 1.5.7 - Decompression of `Message/*.sarc.zs` for the NookKit patches (`runtime/src/nookkit.cpp`). Pinned SHA-256; linked as `libzstd_static`.
- SPIRV-Cross `vulkan-sdk-1.4.309.0` (Apple only, `EXCLUDE_FROM_ALL`).
- libadrenotools at commit `8fae8ce254dfc1344527e05301e43f37dea2df80` (Android only, with recursive submodules).

**Fetched or installed by `tools/setup_acnh.py` / `tools/setup_acnh.sh` (not in git):**
- SDL3 3.4.16 - devel package (Windows VC), source tarball (Linux CI).
- Vulkan-Headers 1.4.357.
- Dear ImGui 1.91.9 - `https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9.tar.gz`.
- vcpkg - `https://github.com/microsoft/vcpkg.git`; packages libvpx, libvorbis, zlib.
- LLVM 23.1.3 (clang-cl and lld-link, Windows).
- Python venv packages: `capstone==5.0.7` (must match exactly; `prepare/recomp/` C++ port reproduces its output), `lz4`, `zstandard`, `fonttools`, `cmake`, `ninja`, `unicorn`. Pillow (`PIL`) is optional and used for the pt-BR translation's long lines.
- Python packages used directly by `recomp/` (`recomp/analysis.py`, `recomp/emit.py`, `recomp/emit_ext.py` import `capstone`, with `arm64_const`), `tools/`, and `tests/`: `capstone`, `numpy`, `fontTools`, `PIL`, `unicorn`, `lz4`, `zstandard`. A C++ port of the recompiler lives in `prepare/recomp/`, with its own Capstone copy in `third_party/capstone/`.
- .NET 10 SDK - shader harness (`DOTNET: "10.0.x"`).
- Android SDK: `ndk;28.2.13676358`, `build-tools;35.0.0`, `platforms;android-35`.

**Vendored in repository:**
- Capstone (`third_party/capstone/`, LLVM-derived license files `LICENSE.TXT`, `LICENSE_LLVM.TXT`) - AArch64 disassembly used by the recompiler. The C++ port of the recompiler lives in `prepare/recomp/`.
- `third_party/licenses/` - licence texts for vendored code.
- `assets/` - icons and images (`assets/acnhrecomp.rc`, `assets/acnhrecomp.ico`).
- `tools/fonts/` - font-generation scripts for the UI's Latin, button, and CJK glyphs (`tools/fonts/make_ui_cjk_font.py`, `tools/fonts/make_button_font.py`). Noto CJK and Fredoka/Nunito fonts are referenced by these scripts.

**Game-specific (not tracked; produced from the player's copy):**
- The Animal Crossing: New Horizons 3.0.3 game (`recomplauncher.json`: `"name": "Project Dodo"`, base game update 3.0.3). The recompiled code is generated into `private/gen` (git-ignored by `.gitignore`) by `python -m recomp`.
- Optional Happy Home Paradise add-on DLC folder.

**Critical runtime dependencies:**
- Vulkan loader from the GPU driver (or MoltenVK on macOS). Without it the game does not start.
- SDL3 on desktop. Required (`find_package(SDL3 REQUIRED CONFIG)`).
- mbedTLS and zstd (always fetched).
- libvpx and libvorbis (optional at build time; movies are black without them, per `tools/setup_acnh.py`).

## Configuration

**Launcher and game configuration files:**
- `recomplauncher.json` (repo root) - Manifest for the launcher: input folders (the extracted game, the optional DLC), the `prepare` command (`acnh_prepare`, output `{data}/game`), the `start` command (`acnh` with `NX_DATA_ROOT` and `NX_LOG` env vars), and the saves folder. Schema: `https://recomplauncher.com/schema/recomplauncher.json`.
- `launcher.ini` - The launcher's settings (`launcher/ini.cpp`, `launcher/ini.h`).
- `config.ini` - The game's settings, read at start (`runtime/src/config.cpp`, `runtime/src/ini_file.h`, `runtime/src/ini_key.h`). Sections include `[discord]` (`runtime/src/discord_presence.cpp`) and `online` (`online.enabled=1` turns on local play and Nextendo; `docs/LOCAL_PLAY.md`, `docs/NEXTENDO.md`).
- `runtime/src/language.h` and `runtime/src/ui/i18n.cpp` - UI languages (English and Brazilian Portuguese via `mods/ptbr` bundled by `tools/bundle_mods.sh`).

**Environment variables read by the runtime and tools (names only):**
- `NX_DATA_ROOT` - Game data folder, set by the launcher.
- `NX_LOG` - Log file path, set by the launcher.
- `NX_LDN_IP` - Bind address for local play sockets (`runtime/src/ldn_lan.h`).
- `NX_MOD_FETCH` - Set to `0` to skip copying the bundled mods (`runtime/src/mod_fetch.cpp`).
- `NX_RELEASE_VERSION` - Version string shown by the programs (CI sets it, `CMakeLists.txt` line ~61).
- `NEXTENDO_API` - Overrides the Nextendo API base URL; only `https://*.nextendo.network` or loopback is accepted (`runtime/src/nextendo.cpp`).
- `VULKAN_SDK` - Vulkan SDK root for headers on Windows (`CMakeLists.txt`, `NX_VULKAN_SDK`).
- `ANDROID_SDK_ROOT`, `ANDROID_HOME`, `JAVA_HOME` - Android build (`tools/build_android.sh`).
- `XDG_RUNTIME_DIR`, `TMPDIR` - Discord IPC socket lookup on Linux and macOS (`runtime/src/discord_presence.cpp`).
- `CC`, `CXX` - Compiler selection on Linux CI (`clang-18`, `clang++-18`).
- `MACOSX_DEPLOYMENT_TARGET` - macOS deployment target (`15.0` in CI).
- `DISCORD_BOT_TOKEN` - Used only by the moderation workflow `.github/workflows/discord-guard.yml` (a CI secret, never read by the code in this repo).

**Build configuration (CMake cache variables):**
- `NX_GAME` (default `hades` in the CMake file; the project targets `acnh` for the release) - Game folder under `games/`.
- `NX_X86_LEVEL` (`v3` or `v2`).
- `NX_GEN_DIR` - Recompiled module sources (default `private/gen` or `private/<game>/gen`).
- `NX_TESTS` (OFF by default), `NX_LAUNCHER` (ON by default), `NX_GAME_FROM_FOLDER` (OFF by default), `NX_ANDROID_GAME_IN_APP` (OFF by default).
- `NX_IMGUI_DIR`, `NX_VULKAN_SDK`, `NX_VULKAN_INCLUDE`, `NX_DLSS_DIR`, `NX_FFX_DIR`, `NX_VPX_ANDROID`, `NX_VPX_LIBRARY`, `NX_VORBIS_LIBRARY`, `NX_OGG_LIBRARY`, `NX_CLANG_RT`, `NX_LLVM_DIR`.

**Build-time configuration files:**
- `CMakeLists.txt` (root, about 56 KB) - Main build.
- `launcher/launcher.cmake`, `prepare/prepare.cmake`, `prepare/io/io.cmake`, `prepare/recomp/recomp.cmake` - Sub-builds.
- `tools/native_scene/CMakeLists.txt` and its `shadow_capture`, `water_capture`, `world_ao` subfolders - Capture tools.
- `tools/maxwell/spirv_harness/Directory.Build.props` - .NET build settings.
- `android/res/xml/network_security_config.xml` - Android network policy.
- `.gitignore` - Excludes `private/`, `build/`, `gen/`, game dumps (`*.nsp`, `*.xci`, `*.keys`), and generated binaries. Game data must never be committed.

**Secrets:**
- Not in repo. Credentials and keys live under `private/` (git-ignored), or are supplied by CI secrets (`DISCORD_BOT_TOKEN`). Nextendo account tokens are stored in the player's data folder by the runtime (`runtime/src/nextendo.cpp`, `nextendo_token.cpp`); they are not part of the repo.

## Platform Requirements

**Development:**
- Windows: Visual Studio C++ build tools, Python 3, curl, tar, and the Windows SDK (for `rc.exe`). `tools/setup_acnh.py` fetches LLVM, SDL3, Vulkan headers, vcpkg, ImGui, and the .NET 10 SDK check.
- Linux: `build-essential`, `clang` (18 or newer), `lld`, `cmake`, `ninja-build`, `patch`, `curl`, `python3-venv`, `spirv-tools`, `pkg-config`, the SDL3 build dependencies, Vulkan headers and loader, libvpx and libvorbis development packages (`README.md`, around line 254).
- macOS: Xcode command line tools or Homebrew LLVM, `brew install ninja sdl3 molten-vk vulkan-loader vulkan-headers libvpx libvorbis`, macOS 15 or newer for CI-built packages.
- Android: Android SDK with NDK `28.2.13676358`, JDK 17, and `adb` for installs.
- A Vulkan 1.4-capable GPU driver (the runtime calls Vulkan 1.4 headers; the Android manifest requires `android.hardware.vulkan.version` 0x401000).

**Production / distribution:**
- Release packages built by GitHub Actions (`.github/workflows/build.yml`, manual `workflow_dispatch`) for Windows x64 (`windows-2022`), macOS arm64 (`macos-15`), and Linux x64 (`ubuntu-22.04`, glibc 2.35). Each is a zip archive named `ACNHRecomp-<version>-<platform>.zip`, produced by `tools/package_release_win.sh`, `tools/package_release_mac.sh`, and `tools/package_release_linux.sh`.
- Android: an APK built by `tools/build_android.sh` and signed with a local debug key. Not built in CI.
- Player-facing launcher: `launcher/main.cpp` (desktop) and the Android app `android/java/io/github/acnhrecomp/Home.java`.
- The game is played with the player's own extracted copy of ACNH 3.0.3. The release contains no game data (`tools/check_no_game_data.sh`).

---

*Stack analysis: 2026-12-16*
