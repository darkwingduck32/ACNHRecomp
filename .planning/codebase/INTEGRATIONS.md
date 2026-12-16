# External Integrations

**Analysis Date:** 2026-12-16

The project runs an existing Switch game on desktop and Android. Its external surface is small: an optional online service (Nextendo Network), a release-update check against GitHub, a local-network multiplayer transport, and build-time downloads. No database, no hosted backend, and no telemetry are in the repository. Nintendo's own servers are never contacted (`docs/LOCAL_PLAY.md`, `docs/NEXTENDO.md`).

## APIs & External Services

**Nextendo Network (optional online services, on by setting):**
- Purpose: Account sign-in, friends list, presence, Dodo Codes, island visits, and the game's NEX/NAT-check servers. Activated by `online.enabled=1` in `config.ini`.
- Service: `https://nextendo.network` (default `NEXTENDO_API` base). Other endpoints named in code: `/api/oauth/authorize`, `/api/me`, `/api/nex-token`, plus token-refresh and friends routes in `runtime/src/nextendo.cpp`.
- Override: `NEXTENDO_API` env var. Only `https://*.nextendo.network` or loopback addresses are accepted (`checked_base` in `runtime/src/nextendo.cpp`, around line 633). Anything else is logged and ignored, so bearer tokens are not sent elsewhere.
- Client code: `runtime/src/nextendo.cpp` (mode, session, OAuth, redirect), `runtime/src/nextendo_http.cpp` and `runtime/src/nextendo_http.h` (HTTPS helper: a `curl` subprocess on Windows, macOS, and Linux; `HttpURLConnection` on Android in `runtime/src/platform_android.cpp`), `runtime/src/nextendo_token.cpp` (id_token construction), `runtime/src/nextendo_status.cpp`, `runtime/src/svc_account.cpp` (the guest's `nn::account` calls).
- SDK/Client: None. Hand-written HTTPS and JSON parsing.
- Auth: OAuth 2.0 Authorization Code with PKCE (`code_challenge_method=S256`), run in the system browser. The redirect goes to a loopback listener at `http://127.0.0.1:<port>/callback` with a random `state`. Requested scopes: `identity friends presence game.matchmaking`. The sign-in waits up to 180 s (`oauth_listen(..., 180, ...)`).
- Tokens: Access token about 1 hour; game (NEX) token about 24 hours. Refresh runs before expiry. Stored in the player's data folder (account file under the data root, set via `set_data_root`). Never shown in the UI, and the Network ID (`pid`) is never logged (comment in `runtime/src/nextendo.h`).
- Id-token signing: RS256 with a key from `NEXTENDO_BAAS_SIGNING_KEY` (PEM text or a path), else `<data root>/nextendo_baas.pem`, else a fresh 2048-bit key per run (`runtime/src/nextendo_token.cpp`, `load_key()`). The issuer and audience are fixed strings in that file (a Nintendo BAAS issuer host and a Nextendo client audience). Never commit a `.pem` key.
- Transport for the guest: `runtime/src/hle_hostnet.cpp` and `runtime/src/hle_hostnet.h` provide host TCP and UDP sockets and `getaddrinfo` with a Nextendo DNS redirect, active when `online_services_active()` is true. TLS for the guest is `runtime/src/hle_ssl.cpp` on mbedTLS. The NEX login and island services are handled by the recompiled game against these redirected hosts.
- Documentation: `docs/NEXTENDO.md`.

**GitHub (release update check, desktop launcher):**
- Purpose: Tell the player when a newer release exists and download it.
- Endpoint: `https://api.github.com/repos/Nycolazs/ACNHRecomp/releases/latest`, fetched with `curl` (`launcher/desktop.cpp`, around line 340). Timeout 10 s connect, 20 s max.
- Download: The asset URL from GitHub's answer is used only if it passes `is_project_url()` in `launcher/update_url.h`. That accepts only `https://github.com/Nycolazs/ACNHRecomp/` or `https://github.com/Nycolazs/ProjectDodo/` prefixes, with no `..` and no `%`. Otherwise the fallback is `https://github.com/Nycolazs/ACNHRecomp/releases/latest`.
- Install: The download is checked against `u.asset_sha256` (`file_sha256`) before the package is unpacked (`launcher/desktop.cpp`, around lines 478-492). curl runs with `--proto =https --proto-redir =https`.
- Tests: `tests/update_url_test.cpp`, `tests/recomplauncher_test.py`.

**Bundled mods (release packaging, not a runtime fetch):**
- `tools/bundle_mods.sh` downloads mod archives from `https://github.com/Nycolazs/ACNHRecomp/releases/download/mods` at packaging time. The release then carries `mods/` and `mods/bundle.txt`, and the runtime copies them to the game folder (`runtime/src/mod_fetch.cpp`). The runtime does not download mods. Disable the copy with `NX_MOD_FETCH=0`.
- Mods include the pt-BR fan translation (`mods/ptbr`) and the 60 FPS SpeedFix parameter files (`mods/speedfix60`).

**NookKit (format reference, not a service):**
- `runtime/src/nookkit.cpp` applies JSON patches in the style of `https://github.com/acnhmodding/nookkit`. Patches ship as files in a mod's `romfs/NookKit/`. The Message `*.sarc.zs` archives are unpacked and repacked in memory with zstd.

**Discord Rich Presence (local client IPC, no internet):**
- Purpose: Shows "Playing ..." and the island, season, and place in the player's Discord profile.
- Transport: Discord client's local IPC socket, not the Discord web API. Windows uses `\\.\pipe\discord-ipc-N`. Linux and macOS use `discord-ipc-N` under `$XDG_RUNTIME_DIR`, `$TMPDIR`, or `/tmp`, with Flatpak (Discord, Canary, Vesktop) and Snap folders checked too (`runtime/src/discord_presence.cpp`).
- Config: `config.ini`, section `[discord]`: `enabled`, `client_id` (default is the project's own Discord application ID), `island`, `hemisphere`, `large_image` (default `kEmblem`), and seasonal small images. Settings are read from the settings page within 2 s.
- Images: Art assets are named keys of the Discord application. The default large image is referenced by URL `https://raw.githubusercontent.com/Nycolazs/ProjectDodo/<commit>/assets/acnhrecomp.png` (`runtime/src/discord_presence.cpp`, around line 278). Discord fetches it. The runtime does not.
- Discord community link: `https://discord.gg/VJW9Dtdu7a` appears in documentation and the settings UI only.

**Discord Bot API (CI moderation only, not in the player build):**
- `.github/workflows/discord-guard.yml` runs every 5 minutes (`cron: "*/5 * * * *"`) and on `workflow_dispatch`. It runs `tools/discord_guard.py`, which calls `https://discord.com/api/v10` with the bot token in the `DISCORD_BOT_TOKEN` repository secret. It bans users who post in the spam-trap channel. The workflow only runs for the `Nycolazs/ACNHRecomp` and `Nycolazs/ProjectDodo` repositories.
- The token is read from the environment in CI only. Nothing in `runtime/`, `launcher/`, or `android/` uses it.

**Local-network multiplayer (ldn_mitm-compatible LAN protocol):**
- Purpose: Local play (visiting another island nearby, receiving visitors, up to 8 players) between computers running this project and with a Switch running `ldn_mitm` on the same network. The protocol is reimplemented from its description (`docs/LOCAL_PLAY.md`).
- Transport: UDP on port `11452` (`kLanPort` in `runtime/src/ldn_net.h`), bound to the local network. `NX_LDN_IP` sets the bind address (`runtime/src/ldn_lan.h`). Peers are found on the LAN. Android requests `CHANGE_WIFI_MULTICAST_STATE` in `android/AndroidManifest.xml`.
- Client code: `runtime/src/ldn_lan.cpp`, `runtime/src/ldn_link.cpp`, `runtime/src/ldn_net.h`, `runtime/src/hle_ldn.cpp` (the `nn::ldn` API), `runtime/src/hle_hostnet.cpp`.
- Enabled only with `online.enabled=1` or `NX_LDN=1`.
- Tests: `tests/ldn_net_test.cpp`.

**Build-time downloads (network needed only to build):**
- GitHub release and source archives, each pinned by version and SHA-256 in CMake or setup scripts:
  - mbedTLS 3.6.7: `https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.7/mbedtls-3.6.7.tar.bz2` (`CMakeLists.txt`).
  - zstd 1.5.7: `https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz` (`CMakeLists.txt`).
  - SPIRV-Cross, Apple only: `https://github.com/KhronosGroup/SPIRV-Cross.git` at tag `vulkan-sdk-1.4.309.0` (`CMakeLists.txt`).
  - libadrenotools, Android: `https://github.com/bylaws/libadrenotools.git` at a pinned commit (`CMakeLists.txt`).
  - Dear ImGui 1.91.9: `https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9.tar.gz` (`tools/setup_acnh.py`).
  - SDL3 3.4.16: `https://github.com/libsdl-org/SDL/releases/download/release-3.4.16/` (`tools/setup_acnh.py`, `.github/workflows/build.yml`).
  - Vulkan-Headers 1.4.357: `https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.357.tar.gz` (`.github/workflows/build.yml`).
  - LLVM 23.1.3 (clang-cl, Windows): `https://github.com/llvm/llvm-project/releases/download/llvmorg-...` (`tools/setup_acnh.py`).
  - libsdl and vcpkg sources: `https://github.com/microsoft/vcpkg.git` (`tools/setup_acnh.py`, cloned and bootstrapped).
  - AMD FidelityFX SDK and NVIDIA DLSS SDK (optional, Windows): placed by hand under `private/third_party/ffx` and `private/third_party/dlss`. The build does not fetch them.
- Zig 0.17.0: `https://ziglang.org/download/index.json` and `https://ziglang.org/download/<version>/...`, verified by SHA-256 (`tools/fetch_zig.py`).
- Python packages from PyPI through pip: `capstone==5.0.7`, `lz4`, `zstandard`, `fonttools`, `cmake`, `ninja`, `unicorn`, plus optional `pillow` (`tools/setup_acnh.py`).
- Package managers: vcpkg (libvpx, libvorbis, zlib), Homebrew (`brew install ninja sdl3 molten-vk vulkan-loader vulkan-headers libvpx libvorbis`, macOS CI), apt (Ubuntu CI, `apt.llvm.org/llvm.sh` for clang 18), and the Android SDK (`ndk;28.2.13676358`).
- .NET 10 SDK via `actions/setup-dotnet@v5` in CI, and locally through `tools/build_shader_tool.py`.
- Font sources referenced by the scripts in `tools/fonts/`.

**GitHub Actions (CI):**
- `.github/workflows/build.yml` - manual `workflow_dispatch` only. Builds Windows, macOS, and Linux release packages. Uses `actions/checkout@v7`, `actions/setup-dotnet@v5`, `actions/upload-artifact@v7`, and `ilammy/msvc-dev-cmd@v1`.
- `.github/workflows/discord-guard.yml` - see the Discord Bot API section.

## Data Storage

**Databases:**
- None. The project has no database and no ORM.

**Local filesystem (the only persistent store):**
- Game data folder, set by the launcher with `NX_DATA_ROOT` (`recomplauncher.json`: `{data}/game`). It holds the prepared game (`game.ini`, `.import/complete`), `mods/`, the `user/` saves folder, `nx_play.log`, and `discord_trace.txt` (when enabled).
- Saves: Read and written by `runtime/src/saves.cpp`, `runtime/src/save_storage.cpp`, `runtime/src/save_profiles.cpp`, `runtime/src/save_lock.cpp`. Saves are the player's own data. Do not read or commit them.
- Shader and pipeline caches: `runtime/src/nvn/nvn_pipeline_cache.cpp` writes the Vulkan pipeline cache. On macOS, `runtime/src/mtl/mtl_shaders.cpp` keeps an `MTLBinaryArchive`.
- Prepared shader pack: `prepare/io/spirv_pak.cpp` and `prepare/io/spirv_pak.h` handle the SPIR-V pack during preparation.
- Launcher settings: `launcher.ini` (`launcher/ini.cpp`). Game settings: `config.ini`.
- Bug reports: `runtime/src/bug_report.cpp` writes a zip of the session logs and `config.ini` locally (`NX_REPORT=1`). The code has no upload step.

**File storage:**
- Local filesystem only. The Android app uses `MANAGE_EXTERNAL_STORAGE` to reach the player's chosen game folder (`android/AndroidManifest.xml`, `android/java/io/github/acnhrecomp/Picker.java`).

**Caching:**
- None external. The shader and pipeline caches above are local only.

## Authentication & Identity

**Auth provider (online services only):**
- Nextendo Network account, via OAuth 2.0 PKCE in the system browser (see the Nextendo section). The app stores the resulting tokens under the data root.
- No credentials are needed for local play or single-player.

**Platform identity:**
- None. There are no user accounts in the launcher, the Android app, or the runtime beyond the Nextendo account.

**Nintendo identity surface:**
- The guest calls `nn::account` and related services through `runtime/src/svc_account.cpp`, which forwards the Nextendo `id_token` when online.

## Monitoring & Observability

**Error tracking:**
- None. No Sentry, Crashlytics, or similar. Crash diagnostics are local: `runtime/src/bug_report.cpp`, `runtime/src/cpu_profile.cpp`, `runtime/src/frame_stats.cpp`, `runtime/src/memguard_*.cpp`.

**Logs:**
- Local text log. The launcher sets `NX_LOG` to `{data}/game/nx_play.log` (`recomplauncher.json`). The runtime writes through `runtime/src/save_log.h` and related helpers. `*.log` and `nx.log` are git-ignored.
- Tools: Developer scripts such as `tools/symbolize.py` and `tools/cpu_profile.py` work on local logs and captures.

**Telemetry:**
- None. No analytics SDK is present (a repository-wide search for telemetry or analytics libraries found none in the runtime, launcher, or Android code).

## CI/CD & Deployment

**Hosting:**
- Release packages are published as GitHub release assets (`https://github.com/Nycolazs/ACNHRecomp/releases/latest`). Mods are attached to the `mods` release.
- Android is not published through a store. The APK is built locally with `tools/build_android.sh` and installed by `tools/android_install.sh` over `adb`.
- The website for the launcher schema is `https://recomplauncher.com/schema/recomplauncher.json` (`recomplauncher.json`).

**CI Pipeline:**
- GitHub Actions. Two workflows: `build.yml` (manual release build for three platforms, artifacts uploaded) and `discord-guard.yml` (scheduled moderation).
- No automated test job runs on push or pull request. Tests (CTest, Python `unittest`) run locally.

## Environment Configuration

**Required env vars (for the packaged player):**
- Set by the launcher, not by the user: `NX_DATA_ROOT`, `NX_LOG`.
- Optional: `NX_LDN_IP`, `NX_MOD_FETCH`, `NEXTENDO_API`, `NEXTENDO_BAAS_SIGNING_KEY`, `NX_LDN`, `NX_RELEASE_VERSION` (build).

**Required env vars (for building and tooling):**
- `VULKAN_SDK` (optional Windows Vulkan SDK root).
- `ANDROID_SDK_ROOT` or `ANDROID_HOME`, `JAVA_HOME` (Android).
- `CC`, `CXX` (Linux CI compiler selection).
- `DISCORD_BOT_TOKEN` (CI secret for `discord-guard.yml` only).

**Secrets location:**
- Nextendo session tokens: `<data root>/` account file, written by the runtime on sign-in.
- Nextendo BAAS signing key: `NEXTENDO_BAAS_SIGNING_KEY` env var or `<data root>/nextendo_baas.pem`. Optional. A key is generated per run if absent.
- Discord bot token: GitHub Actions repository secret `DISCORD_BOT_TOKEN`.
- Local signing key for the debug APK: created by `tools/build_android.sh` on the developer's machine. Not in git.
- The `.gitignore` excludes `private/` and `*.keys`, but not `*.pem`, so keep signing keys out of the repository by hand.
- `.npmrc`, `.env`, and credential files are not present in the repository.

## Webhooks & Callbacks

**Incoming:**
- Nextendo OAuth callback: a loopback HTTP listener on `127.0.0.1` for a random port, active only during sign-in (`runtime/src/nextendo.cpp`, `oauth_listen`). It accepts one redirect and rejects it unless `state` matches (`oauth_listen` in `runtime/src/nextendo.cpp`).
- LAN local play: UDP on port `11452` from other peers on the local network (`runtime/src/ldn_lan.cpp`).
- None from the internet. No webhook endpoints are served.

**Outgoing:**
- Nextendo API requests over HTTPS (listed above).
- GitHub update check and release asset download (launcher, desktop only).
- Discord client IPC (local socket, no network).
- Discord REST API from CI only (`tools/discord_guard.py`).
- Guest game traffic through the host sockets (`runtime/src/hle_hostnet.cpp`), only when online services are active.

---

*Integration audit: 2026-12-16*
