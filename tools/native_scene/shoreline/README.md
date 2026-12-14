# Shoreline placement from a copied save

`selection.load_shoreline(device_save, game_root)` returns shared native meshes, placed instances, and a coverage report. Give it the reference capture's copied `user/device_save` folder and the local `romfs` folder. The loader reads the encrypted save pair in place and keeps the decoded acre grid in memory. It requires Python `cryptography` for the AES-CTR blocks and the BFRES decoder's existing Zstandard support. Use an environment containing both `cryptography` and `zstandard`, or provide `zstd` on PATH.

The version check targets the ACNH 3.0.3 main save. The 72 little-endian selectors at `main.dat+0x32faac` follow nine columns by eight rows, with zero reserved for the separate interior terrain system. The offset and layout agree with the local NHSE source's `MainSaveOffsets30.OutsideField` and `MainSave.GetAcreBytes`. The game table `Bcsv/FieldOutsideParts.bcsv` supplies each nonzero selector's exact archive name. Those models use a 160-unit acre grid. Their model transforms translate by `(160*column+80, 0, 160*row+80)`, with identity rotation and scale.

The default preview uses authored beach, sand, grass, sandstone, exposed and submerged reef, and coastal bridge sections when the section has one mesh. The loader takes placements from the static save, so frame visibility and dynamic objects stay with their separate capture sources.

Pass `include_ocean=True` to add the authored `mSeaWave` and `mSeaWaveXlu` sections. Both use the standalone ocean material, with an opaque approximation for the translucent river-mouth sections. The report counts water meshes, instances, and triangles. Foam, seabed, and translucent grass sections contribute to the omission counts.

When an albedo catalog is available, the loader binds the authored UV0 base textures for sand, beach, sandstone, both reef materials, and bridge. Those textures come from the shared local `FldUnit` archive and are reused across acres.

To reproduce the placement check, use the copied save associated with the archived sea trace.

```powershell
py -m tools.native_scene.shoreline.verify_archive private/freecamera/perf-test/user/device_save private/game/romfs private/freecamera/perf-test/sea-transform.log
```

The trace supplies sixteen distinct model-matrix and indexed-draw count pairs. Each model matrix identifies a save acre at the predicted coordinates. The exact archive selected by that acre contains a sea section with the recorded index count in all sixteen observations. The sea sections serve as independent placement evidence for the same models' shoreline sections. The saved orbit fixture uses a different set of exterior selectors and resolves its own model names.
