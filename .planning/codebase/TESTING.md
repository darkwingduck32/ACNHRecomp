# Testing Patterns

**Analysis Date:** 2026-12-16

## Test Framework

**Runners:**
- C++: no third-party framework (no GoogleTest, Catch2, or doctest anywhere in the repository). Each test is a standalone executable with its own `main()` and a hand-written `CHECK`/`EXPECT` macro. Registration is through CMake `add_test` (`CMakeLists.txt`, block starting at line 138).
- Python: standard library `unittest` (`import unittest`, `class ...(unittest.TestCase)`), with `unittest.mock.patch` for stubbing. Found in 59 `test_*.py` or `*_test.py` files.
- Java: a standalone `main()`-style test, `tests/DriverFileTest.java`, compiled and run by CMake (`CMakeLists.txt` lines 236-247).
- Config: `CMakeLists.txt` option `NX_TESTS` (default `OFF`) and `NATIVE_SCENE_BUILD_TESTS` (`tools/native_scene/CMakeLists.txt` line 719, default `OFF`). CTest is the C++ runner.

**Assertion Library:**
- None. Assertions are local macros:
  - `tests/pacing_test.cpp`: `expect(bool, const char*, int)` and `#define EXPECT(x) expect((x), #x, __LINE__)`
  - `tests/config_test.cpp`: `#define CHECK(c) ((c) ? void() : void((std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), failures++)))`
  - `tests/finger_queue_test.cpp`: `#define CHECK(c) do { if (!(c)) { ... } } while (0)`
  - Python: `self.assertEqual`, `self.assertTrue`, `self.assertFalse`, `self.assertIn` via `unittest`.
- Some C++ tests throw `std::runtime_error` from a `check()` helper and catch it in `main()` (`tools/native_scene/feedback/frame_clock_test.cpp`).

**Run Commands:**
```bash
# C++ standalone tests (no CMake), from the repository root
c++ -std=c++20 -Iruntime/src -Iruntime/src/nvn tests/pacing_test.cpp -o pacing_test && ./pacing_test

# C++ unit tests through CMake and CTest
cmake -S . -B build -DNX_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

# Native scene regression (Windows, per tools/native_scene/README.md)
cmake -S tools/native_scene -B private/native-terrain-proof/build -G 'Visual Studio 17 2022' -A x64 -DNATIVE_SCENE_BUILD_TESTS=ON -DNATIVE_SCENE_BUILD_VIEWER=ON
cmake --build private/native-terrain-proof/build --config Release --parallel 4
ctest --test-dir private/native-terrain-proof/build -C Release --output-on-failure

# Python tests for the native scene tools (from the repository root, PowerShell)
$env:PYTHONPATH = "$PWD/tools/native_scene;$PWD/tools/native_scene/terrain_bypass"
$modules = rg --files tools/native_scene -g 'test_*.py' | ForEach-Object { ($_ -replace '\.py$', '') -replace '[\\/]', '.' }
python -m unittest @modules

# A single Python test module (runtime config file validator)
python -I tests/recomplauncher_test.py .

# Single Python test file, direct execution (each file ends with unittest.main())
python tools/native_scene/feedback/test_compare.py
```

Commands for CI: none. `.github/workflows/build.yml` packages release artifacts only and does not run `ctest` or `unittest`. Tests run locally.

## Test File Organization

**Location:**
- C++ unit tests: separate directory. Shared tests live in `tests/` (46 C++ test files across `tests/` and `tools/`). Feature-specific tests live next to their code in `tools/native_scene/<capture>/` (for example `tools/native_scene/feedback/frame_clock_test.cpp`, `tools/native_scene/terrain_bypass/pass_source_test.cpp`, `tools/native_scene/reference_capture/test_live_frames.cpp`).
- Python tests: co-located in the same directory as the module they test (`tools/native_scene/house_capture/test_door.py` next to `door.py`, `tools/native_scene/player_capture/test_tops.py`). Repository-level Python tests are in `tests/` (`tests/recomplauncher_test.py`, `tests/difftest.py`, `tests/switch_fuzz.py`, `tests/astc_check.py`).

**Naming:**
- C++: `tests/<subject>_test.cpp`, with the CTest name matching the subject without `_test` (`add_test(NAME pacing COMMAND pacing_test)`, `CMakeLists.txt` line 147).
- Python: `test_<subject>.py` (`test_compare.py`, `test_report.py`, `test_face_variants.py`).
- Python test classes: `CamelCase` describing the subject (`class ContentComparison(unittest.TestCase)` in `tools/native_scene/feedback/test_compare.py`).
- Python test methods: `test_` plus a sentence describing the behavior, with underscores (`test_only_stable_stock_content_counts_as_matching`, `test_stable_digest_changes_and_resource_view_changes_are_visible`).

**Structure:**
```
tests/
  <subject>_test.cpp          # C++ standalone, own main(), exit 0 when all pass
  recomplauncher_test.py      # Python, runs with -I and a repository path argument
  DriverFileTest.java         # Java test compiled by CMake
tools/native_scene/<capture>/
  test_<subject>.py           # unittest.TestCase, co-located
  <subject>_test.cpp          # C++ test built only with NATIVE_SCENE_BUILD_TESTS
```

## Test Structure

**C++ suite organization (`tests/pacing_test.cpp`):**
```cpp
// Header comment: what is under test, the standalone compile line, and the exit-code contract.
#include <cstdio>
#include "nvn_frame_cap.h"

namespace {

int g_failed = 0;

void expect(bool ok, const char* what, int line) {
    if (!ok) std::printf("FAIL line %d: %s\n", line, what), g_failed++;
}
#define EXPECT(x) expect((x), #x, __LINE__)

// One test per function, named after the behavior it proves.
void cap_does_nothing() {
    for (double interval : {1.0, 2.0})
        for (double off : {0.97, 0.99, 1.0, 1.01, 1.03}) {
            // ... build the scenario, then EXPECT(...)
        }
}

}  // namespace

int main() {
    cap_does_nothing();
    // ... call each case
    if (!g_failed) std::printf("pacing_test: all passed\n");
    return g_failed ? 1 : 0;
}
```

**C++ patterns:**
- Each test function is a `void` function named after the behavior it proves (`cap_does_nothing`, `tests/pacing_test.cpp`).
- `main()` calls the cases in order and returns the failure count as the exit code (`return g_failed ? 1 : 0;`). `tests/config_test.cpp` returns `failures` in the same way.
- Some files print a success line; others print nothing on success. Keep the exit code as the authoritative result.
- Test helpers that build a scenario use local `struct` types with default member initializers (`struct Game { FrameCap cap; bool capped; double period = 1, interval = 1; ... }` in `tests/pacing_test.cpp`).
- Deterministic randomness: a fixed-seed `std::mt19937 rng(5)` (`tests/pacing_test.cpp`).
- Some tests accept `--selftest` as their argument and run an internal suite (`tests/astc_test.cpp` line 93, `tests/tiling_test.cpp` `add_test(... --selftest)`).

**Python patterns:**
- Fixture data is built by small helper functions at module scope, named for the record they produce, and the test passes overrides as keyword arguments:
  ```python
  def capture(base, first, second, *, depth_format=126, include_digest=True):
      return [row('render_target', 2, a=base + 3, ...), ...]
  ```
  (`tools/native_scene/feedback/test_compare.py`).
- Tests use `unittest.TestCase` classes, with `setUp`/`tearDown` where state is shared (26 `tempfile`/`TemporaryDirectory` uses across `tools/` and `tests/`; `setUp`/`tearDown` appear in 4 places).
- Modules that run both as a package and as a script use the dual import block shown in CONVENTIONS.md.
- Each test module ends with:
  ```python
  if __name__ == '__main__':
      unittest.main()
  ```

**Setup and teardown:**
- C++: each case builds its own state in a local variable; there are no shared fixtures. Global clocks are replaced by test-owned variables (`static uint64_t g_ns`, `tests/finger_queue_test.cpp`).
- `tests/config_test.cpp` creates a unique temporary directory with `std::filesystem::temp_directory_path()` plus a random suffix.

## Mocking

**C++:**
- No mocking framework. Substitution is done by providing the platform functions the production code calls. `tests/config_test.cpp` defines the `nx::log`, `nx::game_clock_apply_config`, `nx::mods_fetch`, and `nx::plat::data_root`/`device_locale`/`fopen_utf8` functions itself, so `runtime/src/config.cpp` links without the game or the OS layer.
- Headers that must be testable define no OS calls (`runtime/src/nvn/nvn_frame_cap.h`: "No OS calls here"); the test feeds time values directly.
- Clocks are injected through a function or variable the test moves (`static uint64_t test_clock()` and `wait_ms()` in `tests/finger_queue_test.cpp`).
- Compile-time seams use macros, such as `NX_GPU_PICK_STANDALONE` (`CMakeLists.txt` line 142) and the `NX_*_STANDALONE` family, to exclude game-only code from a test build.

**Python:**
- `unittest.mock.patch` with the full dotted import path of the target, as a decorator on the test method:
  ```python
  @patch('tools.native_scene.house_capture.door._authored_bone', return_value=IDENTITY)
  @patch('tools.native_scene.house_capture.door.select_palettes')
  def test_...(self, select_palettes, authored_bone):
  ```
  (`tools/native_scene/house_capture/test_door.py`). Note the decorator order: the bottom decorator is the first argument.
- 28 Python test files use `unittest.mock`; `from unittest.mock import patch` is the form used.

**What to Mock:**
- External capture data, device/window handles, and clocks: replace them with values the test controls.
- Platform shims in the `plat::` namespace (C++) and functions that reach into game memory or a live process (Python capture tools).
- Functions that read large model or texture assets: return small fixed records instead.

**What NOT to Mock:**
- The pure logic under test: the frame cap (`FrameCap`), the INI parser and merge logic (`runtime/src/config.cpp`, `runtime/src/ini_file.h`), tiling and ASTC decoding (`runtime/src/nvn/nvn_tiling.cpp`, `runtime/src/nvn/nvn_astc.cpp`). These tests compile the real source files (see the `add_executable` lines in `CMakeLists.txt`).
- Byte-level formats (`.nxs` catalogs, `.nxf` frame streams): tests read and write real files in a temp directory, and `tools/native_scene/README.md` requires the catalog SHA-256 and dimensions to match.
- Floating-point behavior in the soft-FMA code: tests are compiled with `-ffp-contract=off` so results are reproducible (`CMakeLists.txt` line 274).

## Fixtures and Factories

**Test Data:**
- Python records are built with a `row(kind, id, a=..., b=..., ...)` factory in `tools/native_scene/feedback/test_report.py`, with named fields `a` through `f` and a base offset parameter so multiple captures do not collide (`capture(base, ...)` in `test_compare.py`).
- C++ fixtures are inline literals: `constexpr ClockEpoch epoch{ClockSource::runtime_monotonic, 7};` and `constexpr Owners bindings{{1, 10, 21, 0x1000, 0x1010}, ...};` (`tools/native_scene/feedback/frame_clock_test.cpp`).
- Configuration fixtures are written into a temp `config.ini` with `put(ini, "...")` helpers (`tests/config_test.cpp`). Byte content with embedded NUL is written with `std::string("a\0b\r\n", 5)`.

**Location:**
- Inline in the test file. No shared fixture directory was found. Large binary test data (assets, captures) is not committed to the repository; tests that need the game data read `private/` paths and are skipped or fail when absent. The `shader_cache_test` takes a directory argument: `add_test(NAME shader_cache COMMAND shader_cache_test "${CMAKE_SOURCE_DIR}/private/wonder")` (`CMakeLists.txt` line 257).
- Do not commit save files, ROM contents, or captured game assets into `tests/`.

## Coverage

**Requirements:** None enforced. No coverage threshold, coverage tool, or coverage CI step was found (no `gcov`, `llvm-cov`, or `coverage.py` configuration).

**View Coverage:**
```bash
Not configured. Coverage must be measured with an external tool, for example clang with -fprofile-instr-generate -fcoverage-mapping, or coverage.py for the Python tools.
```

## Test Types

**Unit Tests:**
- C++: pure-logic modules, built only with `-DNX_TESTS=ON` (`CMakeLists.txt` lines 138-275). Covered areas include: pacing (`tests/pacing_test.cpp`), config and INI save (`tests/config_test.cpp`, `tests/launcher_ini_test.cpp`), touch input queueing (`tests/finger_queue_test.cpp`, `tests/touch_layout_test.cpp`), pad mapping (`tests/pad_keys_test.cpp`, `tests/pad_choice_test.cpp`), GPU picking (`tests/gpu_pick_test.cpp`), tiling and ASTC (`tests/tiling_test.cpp`, `tests/astc_test.cpp`), save profiles (`tests/save_profiles_test.cpp`), guest path mapping (`tests/guest_path_test.cpp`), mod import (`tests/mod_import_test.cpp`), update URLs (`tests/update_url_test.cpp`), and the kernel sync primitives (`tests/kernel_sync_test.cpp`).
- Python: pure functions in `tools/native_scene/*` (comparison reports, placement math, asset parsing). Examples: `tools/native_scene/feedback/test_report.py`, `tools/native_scene/hud_capture/test_minimap_roads.py`.

**Integration Tests:**
- `tests/recomplauncher_test.py` checks `recomplauncher.json` against the code it names (what the launcher runs, writes, and copies). It runs under CTest when a Python 3 interpreter is found (`CMakeLists.txt` lines 214-218).
- `tests/hostnet_test.cpp`, `tests/nextendo_test.cpp`, `tests/ldn_net_test.cpp` drive the network layers with the runtime sources they name.
- `tests/driver_trial_test.cpp` and `tests/DriverFileTest.java` cover the Android driver file, built and run by CTest when `javac` and `java` are present (`CMakeLists.txt` lines 236-247).
- `tools/native_scene/presentation_capture/test_exclusive_overlay.py` and `test_submit_audit.py` test the overlay and submit-audit logic.

**Scenario and live tests (not unit tests):**
- `tools/native_scene/` contains capture and proof tools that run the game and check outputs against stock references (`tools/native_scene/reference_capture/`, `tools/native_scene/feedback/compare.py`). These run on a Windows machine with the game installed and are not part of CTest. Use `native_scene_renderer.exe --profile-stream` for performance checks (`tools/native_scene/README.md`).
- `tests/switch_fuzz.py` and `tests/difftest.py` are not registered with CTest.

**E2E Tests:**
- Not used. Visual verification is by captured frames and comparisons, not automated end-to-end runners.

## Common Patterns

**Async Testing (C++):**
- Concurrency tests use `std::thread` and `std::barrier` to force interleavings (`tools/native_scene/feedback/frame_clock_test.cpp` includes `<barrier>` and `<thread>`). Make the timing deterministic where possible by injecting clocks instead of sleeping.

**Error Testing (C++):**
```cpp
// Case: missing file must not overwrite the existing settings (tests/config_test.cpp).
std::string text = "old";
CHECK(read_ini(ini, text) == IniRead::Missing && text.empty());
CHECK(read_ini(dir / "none" / "config.ini", text) == IniRead::Missing);
```


**Adding a new C++ test:**
1. Create `tests/<subject>_test.cpp` with a header comment that gives the subject, the standalone compile line, and the exit-code contract.
2. Use the local `CHECK`/`EXPECT` macro pattern and return the failure count from `main()`.
3. Add `add_executable(<subject>_test tests/<subject>_test.cpp <sources under test>)`, `target_include_directories(...)` as needed, and `add_test(NAME <subject> COMMAND <subject>_test)` inside the `if(NX_TESTS AND NOT ANDROID)` block in `CMakeLists.txt` (line 139).

**Adding a new Python test:**
1. Create `test_<subject>.py` in the same directory as the module.
2. Subclass `unittest.TestCase`, use the dual import block if the module lives in a package, and end with `unittest.main()`.
3. Run it with `python -m unittest <dotted.module>` from the repository root with `PYTHONPATH` set as in `tools/native_scene/README.md`.

## Gaps

- C++ tests are not run in CI; a regression in `runtime/src` is caught only when a developer runs `ctest`.
- No coverage measurement is configured.
- Most of the game-facing code (HLE handlers in `runtime/src/hle_*.cpp`, NVN/Vulkan/Metal renderers) has no unit tests; verification there is by the capture and proof tools under `tools/native_scene/`.

---

*Testing analysis: 2026-12-16*
