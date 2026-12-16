# Coding Conventions

**Analysis Date:** 2026-12-16

## Naming Patterns

**Files:**
- C++ runtime sources are `snake_case` with a subsystem prefix: `runtime/src/hle_audio.cpp`, `runtime/src/hle_album.cpp`, `runtime/src/nvn/nvn_tiling.cpp`, `runtime/src/nvn/nvn_frame_cap.h`, `runtime/src/finger_queue.h`.
- Headers are `.h` (no `.hpp`). Source is `.cpp` for C++, `.c` only for the vendored-style `prepare/gamelib/soft_fma.c`, and `.mm` for Metal/Objective-C++ (`runtime/src/mtl/`).
- Standalone unit tests are `tests/<topic>_test.cpp` (`tests/pacing_test.cpp`, `tests/config_test.cpp`); Python tests are `test_<topic>.py` next to the code they cover (`tools/native_scene/feedback/test_compare.py`) or `tests/<topic>_test.py` (`tests/recomplauncher_test.py`).
- Python tool modules are `snake_case.py`, grouped in per-capture directories under `tools/native_scene/<capture>/` (for example `tools/native_scene/hud_capture/`, `tools/native_scene/player_capture/`).
- Shader sources use the extensions `.vert`, `.frag`, `.comp`, `.glsl`, `.inc`, `.hlsl` under `tools/shaders/` and `tools/native_scene/`.
- Java sources follow package layout: `android/java/io/github/acnhrecomp/*.java`.

**Functions (C++):**
- `snake_case` for free functions and methods: `copy_gob`, `deswizzle_block_linear` (`runtime/src/nvn/nvn_tiling.cpp`), `game_clock_apply_config`, `read_ini` (`runtime/src/config.cpp`, `runtime/src/ini_file.h`).
- Class methods are `snake_case` too: `FrameCap::frame()`, `FrameCap::timer()` (`runtime/src/nvn/nvn_frame_cap.h`).
- Game-facing HLE handlers are registered by ABI symbol name, not renamed: `NX_HLE("_ZN2nn5album14SaveScreenshot...", SaveScreenshot);` (`runtime/src/hle_album.cpp`).
- Python functions are `snake_case`, with leading underscores for private helpers (`tools/native_scene/feedback/test_compare.py` uses `capture()`, `row()` helpers).

**Variables and members:**
- Private data members of classes carry a trailing underscore: `hidden_`, `hidden_since_`, `next_`, `timer_`, `shown_`, `asked_` (`runtime/src/nvn/nvn_frame_cap.h`).
- File-scope/global state carries a `g_` prefix: `g_lock`, `g_entries`, `g_generation`, `g_loaded`, `g_unread` (`runtime/src/config.cpp`); test globals `g_failed`, `g_ns`, `g_frame_ms` (`tests/finger_queue_test.cpp`).
- Constants use `k` plus CamelCase: `kReserve`, `kTick`, `kMs`, `kShownRetry` (`runtime/src/nvn/nvn_frame_cap.h`, `tests/pacing_test.cpp`). Compile-time numeric constants in tests are `constexpr`.
- Python module-level constants are `UPPER_CASE` (`ROOT` in `tests/recomplauncher_test.py`); locals are `snake_case`.

**Types:**
- Types are `PascalCase`: `FrameCap`, `SlowPresents`, `VblankMeasure`, `FingerQueue`, `ConfigEntry`, `IniRead`, `HleRegistrar`.
- Enum classes are `enum class` with `snake_case` enumerators: `ClockSource::runtime_monotonic`, `Stage::outer_begin` (`tests/*`, `tools/native_scene/feedback/`), but the touch queue uses `PascalCase` enumerators: `State::None`, `State::Start`, `State::Held`, `State::End` (`tests/finger_queue_test.cpp`). Follow the enum style of the file you are editing.
- Structs in the NVN layer are declared as plain `struct` with `PascalCase` (`runtime/src/nvn/nvn.h`: `Object`, `ObjectsLock`, `Texture`).

**Namespaces:**
- All runtime code lives in `nx` (`runtime/src/config.cpp`: `namespace nx { namespace { ... } }`). Sub-areas nest: `nx::nvn` (`runtime/src/nvn/nvn_frame_cap.h`), `nx::plat` for platform shims (used in `tests/config_test.cpp`).
- Test-only helper namespaces are anonymous: `namespace { int g_failed = 0; ... }` (`tests/pacing_test.cpp`).
- Use `using` declarations at the top of tests to pull in the names under test: `using nx::VblankMeasure;` (`tests/pacing_test.cpp`).

## Code Style

**Formatting:**
- No `.clang-format`, `.editorconfig`, `.prettierrc`, or `pyproject.toml` is committed. Style is set by the existing code.
- C++: 4-space indentation, no tabs (no tab characters found in `*.cpp`/`*.h`). Braces on the same line (`if (!ok) std::printf(...);`). Single-statement `if` bodies are often written on one line without braces (`tests/pacing_test.cpp`: `if (!ok) std::printf("FAIL line %d: %s\n", line, what), g_failed++;`).
- Soft line limit around 120 columns in headers and most sources; a minority of lines exceed it (about 2% of `runtime/src/*.cpp` lines; longest headers ~200 characters). Comment blocks are hard-wrapped near 120.
- Python: 4-space indentation, double-quoted or single-quoted strings used interchangeably (`tools/native_scene/feedback/test_compare.py` uses single quotes for dict keys; `tests/recomplauncher_test.py` uses double quotes). Keep the surrounding file's quote style.
- Digit separators for large literals: `1'000'000'000`, `16'666'667` (`tests/pacing_test.cpp`) and `1'000'000'000'000` (`tests/finger_queue_test.cpp`) in C++; `1000000` style elsewhere is also present.
- Hex literals are written in lowercase with a `0x` prefix: `0x1000`, `0xD`.

**Linting:**
- No linter is configured in the repository (no ESLint, Ruff, flake8, clang-tidy config files found).
- No warning-level flags (`-Wall`, `-Wextra`, `/W4`, `-Werror`) are set in `CMakeLists.txt`. The CMake build sets `CMAKE_CXX_STANDARD 20` and `CMAKE_CXX_STANDARD_REQUIRED ON` (lines 33 and 43). Windows release builds use clang-cl (`.github/workflows/build.yml`, `ilammy/msvc-dev-cmd` with `clang-cl`).
- Forced includes can be injected by the build via `/FI` or `-include` (`CMakeLists.txt` lines 116-118).
- Position-independent and soft-FMA code is compiled with `-ffp-contract=off` (`CMakeLists.txt` lines 126-128, 274). Do not change this for floating-point reproducibility code.

## Comments

**File header comments:**
- Nearly every source file opens with a plain-prose comment (no Doxygen tags) that states what the file is for, what it reads or writes, and where it is used. Examples:
  - `runtime/src/config.cpp`: `// <data root>/config.ini: see config.h.`
  - `runtime/src/nvn/nvn_frame_cap.h`: explains the frame rate cap and points to `tests/pacing_test.cpp`.
  - `tests/pacing_test.cpp`: includes the exact standalone compile command: `c++ -std=c++20 -Iruntime/src -Iruntime/src/nvn tests/pacing_test.cpp`.
  - `tests/config_test.cpp`: states the invariant under test.
- Python tests and tools open with a module docstring: `"""recomplauncher.json against the code it names: ..."""` (`tests/recomplauncher_test.py`), `"""Measure local game feedback independently of its rendering work."""` (`tools/native_scene/feedback/__init__.py`).

**When to comment:**
- Comments explain why a rule exists, and record the failure mode that forced it (for example, the frame cap comment in `runtime/src/nvn/nvn_frame_cap.h` explains the 5% reserve and the 1-minute retry schedule). Keep this style for new logic with timing, hardware, or ABI assumptions.
- Inline trailing comments label meaning, not mechanics: `uint64_t now = 1'000'000'000, shown = 0;  // in ticks, what the display does`.
- Issue or doc references are written in plain text, e.g. `(#76)` in `.github/workflows/build.yml`, `(docs/nvn/WINDOWS-PLAN.md, "Test plan")` in `CMakeLists.txt`.

**JSDoc/TSDoc (Doxygen):**
- Not used. Doc comments are free-form `//` prose. Do not introduce `@param`/`\brief` tags into files that do not already use them.

## Function Design

**Size:** Functions are kept short in headers and tests. Long monolithic handlers exist in HLE modules (`runtime/src/hle_*.cpp`); when adding a handler, follow the existing module's per-function pattern rather than extracting shared frameworks.

**Parameters:**
- Pass timestamps and sizes explicitly; the code avoids reading global clocks inside pure logic. `FrameCap::frame(uint64_t now, uint64_t asked, uint64_t shown, bool presented)` takes all inputs (`runtime/src/nvn/nvn_frame_cap.h`). Clock access is injected in tests: `static uint64_t test_clock() { return g_ns; }` (`tests/finger_queue_test.cpp`).
- Use `const&` for read-only strings and containers (`parse(const std::string& text, std::vector<ConfigEntry>& out)` in `runtime/src/config.cpp`): output parameters are non-const references placed last.
- Default arguments are used for test-fixture knobs (`explicit Game(bool capped = true)`, `double run(double seconds, uint64_t work = 4 * kMs)` in `tests/pacing_test.cpp`).

**Return values:**
- Return `bool` or small enums for outcomes (`IniRead::Missing`, `IniRead::Ok` in `runtime/src/config.h`/`runtime/src/ini_file.h`). Use `std::optional` sparingly (one runtime file uses it, `grep` count 1).
- Mark pure helpers and results that must not be ignored with `[[nodiscard]]`. Usage is rare (`runtime/src/`), so add it only where a dropped result is a bug.
- Use `static_assert` for layout and ABI invariants (131 uses in `runtime/src/`); prefer this to runtime checks for ABI structs.

## Error Handling

**C++ runtime (`runtime/src/`):**
- Exceptions are not the norm. Most errors are reported with return codes, `bool`, or enums, and logged. Only 4 `throw` statements exist in `runtime/src/*.cpp`.
- Log with the game's logger `nx::log(...)` (declared in `runtime/src/loader.cpp`, `runtime/src/nextendo.cpp`, and similar). Log lines are prefixed with a subsystem tag and a colon: `log("config: %s can be read now: its settings ...")`, `log("cpu profile: thread %s sampled ...")`, `log("report: creating a problem report ...")` (`runtime/src/config.cpp`, `runtime/src/...`). Keep this `subsystem: message` format.
- Launcher-side code writes diagnostics to stderr (`runtime/src/ldn_lan.cpp`: "the launcher's goes to stderr").
- Configuration saves must never lose existing settings: `runtime/src/config.cpp` re-reads and merges before writing, and a file that cannot be read is tracked with `g_unread` rather than overwritten.

**Test harnesses:**
- Failures are counted, printed, and reflected in the exit code (see TESTING.md). Use `FAIL <what>` output followed by a non-zero exit.

**Python (`tools/`, `tests/`):**
- Validation scripts report with `print("FAIL", what)` and a counter (`tests/recomplauncher_test.py`).
- Tools that take paths validate them early and print `usage:` text in the module docstring (`tests/recomplauncher_test.py`).
- Use `raise` with a clear message for unrecoverable input errors in capture tools; `unittest` assertions in tests.

## Logging

**Framework:** Custom `nx::log(const char* fmt, ...)` (printf-style) in the runtime; `print()` in Python tools; `std::printf` in standalone tests.

**Patterns:**
- Prefix every runtime message with its subsystem: `config:`, `cpu profile:`, `report:`, `ldn:`, `nextendo:`.
- Use `printf` format specifiers, not `std::format` or streams, in runtime code.
- Do not log secrets, tokens, or save contents. The launcher and runtime log paths and settings names, not values from `.env`-style credentials (none are committed).
- Profiling output is gated behind environment variables (`NX_GPU_PROFILE`, `NX_ASYNC_GPU`, `NX_FFX` appear as the most-used `NX_*` switches). Add new diagnostics behind an `NX_*` variable rather than unconditional logging.

## Environment and Feature Switches

- Runtime behavior is toggled with `NX_*` environment variables and `config.ini` keys. The most referenced identifier family is `NX_HLE` (the HLE registration macro, `runtime/include/nx/runtime.h`), followed by `NX_GPU_PROFILE`, `NX_ASYNC_GPU`, `NX_FFX`, `NX_PRODUCT_NAME`.
- Build-time options use CMake `option(...)` with `OFF` defaults and `NX_` or `NATIVE_SCENE_` prefixes: `NX_TESTS` (`CMakeLists.txt` line 138), `NATIVE_SCENE_BUILD_TESTS` (`tools/native_scene/CMakeLists.txt` line 719), `NATIVE_SCENE_BUILD_VIEWER`, `NATIVE_SCENE_BUILD_LIVE_PROBE`.
- Gate platform-specific code with `#if defined(_WIN32)` / `#if !defined(_WIN32)` (`runtime/src/config.cpp` uses `#if !defined(_WIN32)` for `environ`) and `defined(ANDROID)` guards (`runtime/src/amiibo_import.cpp`, `runtime/src/bug_report.cpp`). CMake test targets are skipped with `if(NX_TESTS AND NOT ANDROID)`.

## Import Organization

**C++ order (as in `runtime/src/config.cpp`):**
1. The file's own header first: `#include "config.h"`
2. Standard library headers (`<cerrno>`, then a blank line, then `<algorithm>`, `<atomic>`, `<cstdio>`, ... sorted alphabetically)
3. Project public headers in angle brackets: `#include <nx/runtime.h>`
4. Project-internal headers in quotes, sorted: `"brand.h"`, `"game_clock.h"`, `"ini_file.h"`, `"ini_key.h"`, `"platform.h"`
5. Platform conditionals last.

Headers use `#pragma once` (95 headers in `runtime/src`). Only one header uses a classic `#ifndef ..._H` guard, so use `#pragma once` for new headers.

**Python:**
- Standard library first, then local imports. Tests use a dual import block so they work as a package or a plain script:
  ```python
  if __package__:
      from .compare import compare
      from .test_report import row
  else:
      from compare import compare
      from test_report import row
  ```
  (`tools/native_scene/feedback/test_compare.py`). Follow this pattern in new test modules that live in packages.

**Path aliases:** None. Includes are relative to the include roots set in `CMakeLists.txt` (`runtime/src`, `runtime/src/nvn`, `runtime/include`, `launcher`).

## Module Design

**Exports:**
- C++ modules expose free functions and small classes in headers, with implementation in the matching `.cpp` (`runtime/src/config.cpp` / `runtime/src/config.h`). Helpers stay in an anonymous namespace (`runtime/src/config.cpp` `namespace { ... }`).
- Header-only logic is used where a unit test must compile without the game: `runtime/src/nvn/nvn_frame_cap.h` has "No OS calls here", so `tests/pacing_test.cpp` can include it standalone.

**Barrel Files:** Not used. Python packages contain an `__init__.py` with a docstring only (`tools/native_scene/feedback/__init__.py`).

## Platform Shims

- OS-specific calls are isolated behind the `plat::` namespace (`plat::data_root()`, `plat::device_locale()`, `plat::fopen_utf8()` used in `runtime/src/config.cpp`). Code above the shim must not call OS APIs directly, so unit tests can provide stub `plat::` functions (`tests/config_test.cpp`).
- File paths are built with `std::filesystem` and `+ "/config.ini"` concatenation in `runtime/src/config.cpp`; use `plat::fopen_utf8` for any file the Windows build opens so UTF-8 names work.

## Writing Guidance (for new code)

- Match the surrounding file's style first; this codebase has no enforced formatter.
- Put new runtime logic in a header with no OS calls when it can be tested standalone, and add a `tests/<topic>_test.cpp` plus a `CMakeLists.txt` `add_test` entry under the `NX_TESTS` block.
- Use `snake_case` names, `g_` for globals, a trailing `_` for private members, and `k` for constants.
- Open each new file with a short prose comment stating its purpose and the test that covers it.

---

*Convention analysis: 2026-12-16*
