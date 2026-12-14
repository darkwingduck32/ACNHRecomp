# House body capture

The opt-in overlay adds live house body observations to an existing ACNH 3.0.3 reference capture overlay. Use a new private terrain overlay as the output directory.

```powershell
py -m tools.native_scene.house_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --terrain-overlay private/<new-overlay>
```

The live observation at guest `2967d38` follows the game's handle lookup and state checks in `StructureActorComponentHouse`. It copies the XYZ passed to the position setter, current body XYZ, and the live actor's spawn XYZ. The setter's base implementation `602480` delegates to the three verified stores to `body+278/+27c/+280`. The second observation copies the full three-row matrix after the orientation composition and XYZ stores at `602478` in the body getter. Both hooks require the concrete house wall actor vtable and body back-pointer. They consume pointers only inside the original live callbacks.

| Kind | Fixed fields after frame | Payload |
| --- | --- | --- |
| 40 | component, typed actor, body, call site, body setter | Requested XYZ, current XYZ, spawn XYZ, body scale, raw rotation words, raw actor option words. Each group is 12 bytes. |
| 41 | typed actor, body, matrix write site | Three row-major float32 vec4 rows. |

`placement.read_player_house(device_save, game_root)` independently reads the first-player building record and saved customization from the corresponding 3.0.3 copied save. It resolves wall, roof and door resource names through the local `StructureHouse*Param.bcsv` files. This uses the same Python `cryptography` dependency as the shoreline save parser. `select_roots(capture)` and `select_matrices(capture)` validate live records from the selected frame only.

`shell.load_house_shell(capture, device_save, game_root)` returns a snapshot mesh and instance for each of the primary house's rigid wall and roof sections, plus a verified closed door when available. It joins the zero-angle save record to the live matrix by the observed grid-to-world X/Z placement and preserves the captured matrix. It verifies the model's identity root bone and unskinned sections. The optional albedo catalog provides authored colors, with flat colors as the default.

The held copied-save scene contained six typed matrices in each of three adjacent guest frames. The live world-matrix getter supplied those rows while the house body setter produced no in-window records. The normalized shell uses the live getter, independent of actor initialization timing.

The door palette observation runs after the SkeletonObj world-matrix evaluator at guest `38d6dac`, in the synchronous update scope of the resident StructureDoorActor component. Kind 43 fixed fields include the actor, model, skeleton, call site and bone count. The subtype identifies Root, Door and the optional Knob by indices 0–2. Older rows carry an implicit three-bone count. The payload contains four column vectors with the fourth lane padding each column. The observer uses the actor, component and body back-pointers during the original update call. The resident fixture used the palette path and emitted no kind 42 rows from the shared body getter.

The authored doors use one rigid influence per vertex with a remap to the Door bone and, in three-bone models, the Knob. The independent closed-pose preview verifies a unique same-frame world palette against the authored wall socket, hinge and optional knob before posing vertices. It uses the opaque surface of the saved door variant. Pass `include_door=False` to produce wall and roof geometry only.


## Live house slice

`house_capture.live_assets.append_house_catalog` resolves the copied save's primary wall, roof and optional door from the authored resource tables and BFRES assets. Catalog generation uses the saved exterior even when no house pose is present in the resident capture. `cpp_house_catalog` emits the identities, placement and authored door socket transforms. The launcher checks the selected save's placement and exterior against those identities. `pose_house_instances` uses frame-matched raw observations for an independent comparison. The benchmark resident profile uses `HouseWallPA00StandardA`, `HouseRoofPA00StandardC`, and `HouseDoorWindowAR`. The door's opaque section partitions into 1,012 Door triangles and 304 Knob triangles, each rigid and retaining its original index winding and UVs. The split reproduced the original CPU-baked world triangles on frames 1379?1381.

`house_capture.overlay --live-catalog <live_house_catalog.h>` installs the live observer in a private existing live scene overlay. The wall copies the verified affine at main +0x602478. The roof has concrete vtable +0x49a0838 and copies its model root after publication at +0x63c208. Wall and roof share the game's primary house identity check through actor +0x280 and the first entry of the eight-resident key table used at +0x2a673a0. Both actors must have a current registry generation and the exact named loaded FMDL. The optional door uses the synchronous actor scope and +0x38d6dac evaluator. The live path validates the root against the authored wall socket and sends the hinge and optional knob world matrices as rigid instances. The authored rest poses also identify closed frames for verification.

`native_house_live::append(frame, base, first_house_mesh, instances, palette_offsets)` emits the current wall and roof when `NX_NATIVE_SCENE_LIVE_HOUSE=1`. The shell requires coherent current-frame callbacks and a common world affine. The door also requires the current actor, named model, expected rig and anchored world matrices. Each published mesh uses the `UINT32_MAX` palette-offset sentinel.

The desktop walkthrough retained the door in all 121 archived exterior frames, showed 47 frames of motion past three degrees and peaked at 88.4 degrees before returning to the closed pose. The game bypassed 2,121 guest GPU submissions and never loaded Vulkan. The local asset check decoded the rigid mesh groups of 150 two-bone doors and 96 three-bone doors. The three-bone model ran live, and a two-bone variant was rendered in standalone Vulkan. Window glass and the view through the open doorway remain incomplete. The verification and rendered frames are in `private/native-room-route/proof/animated-door`.
