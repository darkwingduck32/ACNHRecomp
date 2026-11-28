# ACNH recorder idle experiment

This separate Windows player uses 8 KiB publication batches and short atomic waiting for Vulkan recording on AMD Phoenix. It keeps the ordinary direct/ordered replay selection. Devices without the Phoenix guard or C++20 atomic-wait support use the ordinary recorder. The log reports `recorder idle experiment active` when the experimental configuration is selected.

On the Ally's held 2× scene, the fixed policy reduced process CPU by **15.06 ms per replay-present interval** and changed the mean interval by **+0.003 ms**. In the 3× stress scene it reduced process CPU by **18.14 ms per replay-present interval**, while the mean interval rose by **0.784 ms**. These are paired measurements on one island and device. The playable experiment uses the regular camera zoom limit. The 3× stress test used a separate camera build.

## Build and play

From the checkout root, prepare a Windows Release build with your own ACNH files, then build the overlay.

```powershell
py tools/setup_acnh.py --game 'C:\path\to\your\ACNH'
py tools/experiments/acnh_recorder_idle/build.py --build
```

Omit `--build` to prepare the overlay and dry-run its Ninja target. The builder applies [runtime.patch](runtime.patch) to a private source copy and uses the regular Ninja graph to keep shared objects current. The overlay object, alternate link outputs, and copied DLLs go under `private/acnh-recorder-idle`. It does not copy game assets.

```powershell
$env:NX_DATA_ROOT = (Get-Content -Raw .\private\acnh\game_source.txt).Trim()
& .\private\acnh-recorder-idle\acnh.exe
```

`NX_DATA_ROOT` selects the game data, settings, and saves. No benchmark flags are required. Use `private/acnh/build/acnh.exe` to return to the regular recorder.
