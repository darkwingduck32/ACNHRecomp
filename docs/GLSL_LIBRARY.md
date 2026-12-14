# Vulkan GLSL shader library

`tools/maxwell/export_glsl.py` converts the audited SPIR-V cache to individual Vulkan GLSL 4.50 stages. Each filename uses the inventory's Maxwell code hash and the GLSL stage suffix, such as `<hash>.vert` or `<hash>.frag`. Keep generated files under `private/` or in a local install directory, as with the SPIR-V cache.

Run the exporter with Python 3.10 or later, SPIRV-Cross, glslang and SPIRV-Tools. This PowerShell example uses the local Windows tools. With the tools on `PATH`, omit the last three flags.

```powershell
python tools/maxwell/export_glsl.py `
  --inventory private/game/spirv/summary.txt `
  --supplemental private/shader-library-audit/scan_supplemental.json `
  --out private/game/glsl-library `
  --spirv-cross private/build/spirv-cross/spirv-cross.exe `
  --glslang private/third_party/glslang-16.6.0/bin/glslang.exe `
  --spirv-val private/build/spirv-tools/tools/spirv-val.exe
```

Use a new directory for each export. The exporter reads `results.tsv` and the `.spv` files next to the inventory summary. `manifest.tsv` maps each hash back to its inventory row, including descriptor mappings, translator messages and draw-time queries. `coverage.json` reconciles distinct blocks and stage references with the two audits. An unsuccessful stage is listed with its failing step and diagnostic in `manifest.tsv`, and the exporter exits with an error.

Validation recompiles each stage for the inventory's Vulkan target, runs `spirv-val`, and checks the shader stage, execution modes, descriptor set and binding pairs, and user input/output locations. The source reflects the draw-time assumptions used to produce the SPIR-V cache. Rendering equivalence requires execution with the original inputs and pipeline state.

The supplied inventory has one upstream translation warning on the `clear_geometry_culling` vertex shader (`a2faa58bd254890c`). Its SPIR-V contains an empty helper where the Maxwell program's indirect global store should run. The exported GLSL inherits that missing store. Restoring it requires resolving the guest GPU addresses read from the culling records.
