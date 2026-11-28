# ACNH visible groups

This opt-in Windows experiment groups consecutive ACNH visibility-loop calls that draw the same command-list leaf with different instance uniforms. The replay resolves the leaf once, then consumes the ordered uniform addresses. It keeps ordinary replay for unsupported cases and retains the per-instance texture, camera, and write-back checks.

It targets ACNH 3.0.3 and AMD Phoenix (PCI ID `1002:15bf`). The builder checks the executable build ID and the instruction-region hashes against your local game. At runtime the experiment also checks the call sites, HLE targets, and replay mode. The experiment stays off in parallel replay and the affected debug modes.

The game still makes the visibility and material decisions. At the original bind site the recorder saves the 192-byte uniform's GPU address under its usual lock. At the call site it copies the handle and extends the group only when the immediately preceding command permits it. An intervening command or memory query materializes a pending bind. The published command list owns the ordered address array. Uniform **bytes** are read at the same replay point as ordinary draws, preserving the existing upload and compute-write ordering.

## Ally measurements

Two internal-panel runs used the evening orbit and walk through frame 5846, then held the camera at 2×. Each run alternated original and grouped recording in 120-frame blocks, with opposite starting modes and the final 60 frames scored in each block. Across the eight four-block comparisons, grouped recording lowered game-thread CPU by 1.01 ms per frame. Mean guest frame period changed by +0.05 ms, replay elapsed by +0.45 ms, and p95 guest frame period by +0.93 ms. Excluding the two groups with capture requests changed the mean frame-period difference to −0.01 ms. The moving segment ran near 30 fps with either setting in these runs.

An additional stress build temporarily restored the earlier 3× zoom range. At the verified fixed 3× pose, four paired comparisons averaged −1.24 ms of game-thread CPU, −0.30 ms of frame period, and −0.14 ms of p95 frame period. Three of the four groups improved mean frame period. The playable experimental build uses the regular 2× camera cap and completed the evening route through frame 6285 on a copied save.

The correctness checks expanded 571,778 logical commands from 12 captured lists and compared every command and ordered address. A separate fixture compared the bulk and ordinary consumers on 4,096 spans. These checks cover command equivalence and tested state transitions. The live runs sampled one island.

## Build and play

From the checkout root, use the regular setup to build with your own ACNH 3.0.3 files. Use the default `private/acnh` location for this experiment.

```powershell
py tools/setup_acnh.py --game 'C:\path\to\your\ACNH'
py tools/experiments/acnh_visible_groups/build.py --build
```

Running the experiment builder without `--build` generates the overlay and checks the Ninja target with a dry run. The builder applies [runtime.patch](runtime.patch) to private source copies and overlays one locally generated guest chunk. The alternate executable, runtime DLLs, generated sources, and replacement objects are under `private/acnh-visible-groups`.

```powershell
$env:NX_DATA_ROOT = (Get-Content -Raw .\private\acnh\game_source.txt).Trim()
$env:NX_VISIBLE_GROUP = '1'
& .\private\acnh-visible-groups\acnh.exe
```

`NX_DATA_ROOT` selects the saves and settings. The example uses the prepared game folder recorded by setup. If you play from a different folder, set it to that path. To play with the experiment off, remove `NX_VISIBLE_GROUP` from the launch environment. You can also use the normal executable in `private/acnh/build`.
