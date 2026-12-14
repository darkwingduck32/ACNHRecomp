# Native room scenes

The shared G3D evaluator supplies authored model names and evaluated world transforms before command encoding. The room catalog joins those names to the local BFRES meshes and to the room and furniture variants observed in the resource open log. The live source publishes the room shell, rigid and skinned furniture, the resident's skin palette and the clock to the same Vulkan viewer used outdoors. View-space wall visibility keeps the near wall from hiding the room.

The desktop route entered the copied house and walked through it with guest command recording and replay disabled from startup. The viewer presented 104 exterior frames and 243 room frames with Vulkan synchronization validation enabled. The room source supplied 25 placed objects and 32 rigid mesh instances at its peak. The typed export covers 109 indoor frames with 108 distinct resident positions. The runtime bypassed 1,749 guest command submissions through the last verified indoor frame.

The viewer held the last exterior frame for 24 source frames while the game loaded the room. That first room profile used authored base textures and a simplified material pass. Lighting effects, garments on hangers, rigid furniture attachments on non-root bones and shoe and hair meshes remain incomplete.

## Graphics isolation and return to the island

In launch-exclusive mode the game process keeps CPU-side NVN bookkeeping and the frame clock. Its hidden SDL window uses ordinary window flags, and present skips creation of the Vulkan instance and device. The independent viewer owns the Vulkan loader, command submission and window presentation. A delayed handoff still uses the legacy backend before the chosen frame.

The round trip presented 594 source frames with Vulkan synchronization validation enabled, including 389 room frames and 101 outdoor frames after leaving the house. The source bypassed all 2,021 guest GPU submissions through the final frame. Sampled game-process state showed no Vulkan loader, instance or device. The viewer held the previous image for 24 frames on entry and 25 on exit while the scene loaded.

In one paired entry run, removing the legacy Vulkan backend reduced the game's sampled peak private commit from 3.86 to 3.54 GiB. Across frame intervals 60 through 1740, the game process averaged 29.3 ms of CPU time per frame with the legacy device and 30.9 ms with it removed. Both runs stayed near the 30 FPS cap and used the same independent viewer.

The launch-exclusive source also keeps command memory usage as scalar counts and returns opaque command handles without storing a legacy list. The simulated submit completes at the guest API boundary, and a queue fence signals immediately. The round trip exercised 171,826 issued handles through source frame 1980 with no legacy list access or discarded legacy lists. The viewer presented 596 source frames and returned to the island. Across frame intervals 60 through 1980, this single pair averaged 29.0 ms of game-process CPU time per frame with empty legacy lists and 29.4 ms with CPU-only handles. Both runs stayed near 30 FPS.

## Keyboard walkthrough

The viewer's keyboard input drove the same round trip on the desktop. The test sent key events to the viewer window to walk up to the door, open it, cross the room, and return to the island. The viewer presented 694 frames with Vulkan synchronization validation enabled. The game bypassed 2,121 guest GPU submissions, accessed zero legacy command lists, and never loaded Vulkan. The game cleared the held stick on the next source frame after the viewer received a focus-loss message. The title and save selection used the startup script.

The route driver and captured evidence are in `private/native-room-route/proof/run-viewer-input.py` and `private/native-room-route/proof/viewer-keyboard`. [Viewer controls](../presentation_capture/README.md#play-from-the-standalone-window)

The status-enabled run presented a waiting card, a loading card on entry, and a second loading card on exit. It resumed the room at source frame 1528 and the island at frame 1944. The viewer presented 695 gameplay frames in addition to the three cards. The Vulkan backend test reads back both card images and checks that each contains distinct text. The round-trip proof is in `private/native-room-route/proof/viewer-status`.

## Standard room shell family

Add `--room-shell-family` when building the resident catalog to include the authored standard floor, stair, entrance, arch and window models. The importer uses the captured room's material profile and the assets' own textures. Sections with an unresolved color map use the flat pass and are listed in the catalog report. Mixed entrances use separate landing and wall meshes so the front-wall cutoff keeps the landing visible.

The expanded island and room catalog has 610 meshes and 140 textures. It enrolled 55 shell variants absent from the capture, covering all 16 standard floor plans. Standalone Vulkan rendered the 4×10, 6×6 and 10×10 floors at the same scale. The live copied-house round trip presented 694 gameplay frames. The arch and entrance appeared in all 109 archived indoor frames, and the game accessed zero legacy command lists and never loaded Vulkan. The live run used the existing 6×6 house. The wider floor renders and route evidence are in `private/native-room-route/proof/room-shell-family`.

## Skinned room objects

The live catalog imports packed BFRES vertex weights, remaps and inverse binds for supported textured room models. The source reads each model's current G3D bone transforms and composes them with the authored binds. Each observed object gets its own palette, shared by its mesh sections. Room objects and the resident render with the same native Vulkan skinning pass.

The desktop window interaction first moved the east curtain six source frames after the A press. The west curtain stayed in its initial pose and the plant's palette changed throughout the 172-frame indoor archive. Each frame carried four skinned room sections and 23 room matrices alongside the resident palette. The viewer presented 695 gameplay frames during the round trip. The game bypassed 2,121 guest GPU submissions, accessed zero legacy command lists and never loaded Vulkan. The entrance landing still uses the flat material fallback. See `private/native-room-route/proof/room-skin` for before and after renders, the archived inputs and the route report.

## Public interiors

Add `--facility-from <scene.raw> --facility-open-log <stdout.log>` to the resident catalog build. Repeat the pair for each public interior. The current frame's evaluated shell selects the matching placement and material tables, so two interiors can use different variants of a model with the same name. Each scene uses its own active camera and publishes the current props, staff palettes and resident pose through the existing typed stream. The importer resolves split material archives and staff garments from the observed resource paths.

The desktop walkthrough entered Resident Services, moved inside and returned to the island. The native viewer presented 1,074 gameplay frames, including 373 in Resident Services and 205 back outdoors. The source reported zero guest recorder entries, command handles and legacy command-list accesses. The office materials use the native color, opacity and glass passes. Interior lighting remains open. [Resident Services desktop route](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/resident-services/resident-services.json)

One weekday desktop run used the same catalog and viewer for the morning announcement studio, the island, Resident Services and the return outdoors. The viewer presented all 3,949 frames the source sent. Two studio frames found the channel busy. Each interior published placements from its own mesh range. The game reported zero guest recorder entries, command handles or legacy list accesses and never loaded Vulkan. The studio window backdrop remains open. [Combined interior route](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/public-interiors/public-interiors.json)

A later desktop run added the native dialogue panel to the morning announcement. The viewer presented 3,090 frames from the studio to the island. One frame found the channel busy. The verification matched the native glyphs to the evaluated dialogue in 26 partial-page and 35 completed-page samples. The final 30 outdoor frames contained no dialogue sprites. The source reported zero guest recorder entries, command handles or legacy list accesses and never loaded Vulkan. [Completed dialogue page](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/native-dialogue/completed-page.png) ? [Dialogue route report](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/native-dialogue/native-dialogue.json)

## Evaluated outdoor models

Add `--field-from <scene.raw> --field-open-log <stdout.log>` to the resident catalog build using an outdoor observation. The importer resolves structures, bridges, plaza objects, outdoor furniture and NPCs from their authored model names. It also resolves moving parts stored on non-root bones. Skinned characters and rigid attachments share the same palette path. The standalone live runner accepts `--field-models`. The exclusive runner enables it for a matching catalog.

The desktop catalog added 61 sections across 20 outdoor model types. The independent viewer received 19 of those types during a 601-frame island walk, including the airport, airplane, museum, stores, plaza and bridge. The airplane and NPC matrices changed across the route. All 601 source frames reached the viewer with native shadows and zero guest recorder entries or handles. The house round trip presented 579 gameplay frames and resumed the island after loading. NPCs use their authored base expressions. Some clothing variants and translucent sections remain open.

The route and rendered views are in `private/native-room-route/proof/evaluated-field-models`. The overview views use the captured object poses and can extend their terrain beyond the original camera with the saved field tool below.

## Translucent model sections

The room and outdoor catalog builders include sections with authored base color and opacity maps and the supported straight-alpha render state. The native pass handles rigid surfaces and skinned sections such as the shop window. It sorts placed sections back to front by posed bounds, with depth tests against opaque geometry and no depth writes. Shadow maps use opaque and masked geometry.

The desktop catalog imported 19 interior window variants, airport glass and the tailor's shopfront. Authored reflection maps, view-dependent glass response and other blend states remain open.

The desktop house round trip presented 593 gameplay frames, including 388 indoors. Its archived window variant supplied two glass placements on each of the 109 indoor sample frames. Paired renders kept the same scene and removed only those glass instances to verify the window pixels. The game reported zero legacy recorder entries, command handles and legacy list accesses. [House route and render comparison](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/alpha-blended-models/room.json)

The wider desktop orbit presented all 601 frames with native shadows and the full live field. Both exterior glass sections appeared in every typed scene frame. Paired renders of the same frame isolated the airport and shopfront glass. The game reported zero legacy recorder entries, command handles and legacy list accesses. [Island route and render comparison](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/alpha-blended-models/island.json)

## Wider saved field views

Run `python -m tools.native_scene.reference_capture.saved_field` with `--device-save`, `--romfs`, `--catalog`, `--stream`, `--frame` and a new `--output` path. The output is a one-frame typed stream for the same catalog. The tool checks the saved tile identities and transforms against the captured field, then adds missing island cells using the existing authored geometry. The original live placements and camera stay in the stream. Matching ordinary river depths supply surfaces for missing river tiles.

The island overview matched 2,396 live terrain cells and added 3,644 saved cells, including terrain beyond the game producer's current region. Grouping the saved cells by mesh reduced the overview from 4,721 to 2,647 geometry draws. The plaza view filled the gaps around Resident Services and the river. The saved field command operates on archived frames.

### Live terrain outside the camera region

Pass `--live-field-from <device_save>` to `scene_overlay` and compose the result through `exclusive_overlay`. Enable `--live-field` in the exclusive runner. The terrain job supplies the active grid in memory. The publisher checks its exterior acres against the catalog's copied island and checks overlapping cells against the game's visible placements. The current land eligibility flags determine where to place missing tiles. Authored terrain and live river surfaces still take precedence where present.

The source refreshes the field geometry when the live tile records or land coverage change. It batches the added opaque geometry by mesh and retains the original placements, camera, lighting and resident poses. Grass clumps and foreground objects follow their existing active regions.

The desktop orbit displayed all 601 source frames at 30 FPS. The live grid added up to 4,893 terrain instances and 463 river surfaces per frame. The game reported zero guest recorder entries, command handles and legacy list accesses. In a reframed view of the same live source frame, the harbor's uncovered area fell from 198,830 pixels to one. The wide images and route evidence are in `private/native-room-route/proof/live-field-ownership`.

Offscreen profiles of the same 601 source frames had a median of 1,220 color draws with or without the added terrain. Median Vulkan time with shadows rose from 0.45 ms to 0.48 ms on the desktop RTX 4090. The repeated house route displayed all 594 published frames, including 389 indoors, and resumed the live grid outdoors. The first attempt missed 48 published frames across the transitions.

### Standard island paths

Add `--roads` to the resident catalog build and enable the live field grid in the exclusive runner. The catalog imports 160 authored surface meshes across eight standard path materials. The live publisher uses each cell's path selector, variant, rotation and elevation to place the mesh, including beyond the original terrain producer's region. It batches the placements by mesh and refreshes them when the grid changes.

The desktop viewer displayed all 301 frames of a walk on a copied benchmark island with 859 path records imported from the path QA save. The import used cells with matching ground records. Every native path mesh and transform matched the saved grid. Two matched offscreen profiles of the same frames measured about 0.50 ms median GPU time with paths and 0.49 ms with their instances removed. Both profiles included shadows on the desktop RTX 4090.

A separate controlled change to the copied island's loaded grid added eight paths at source frame 1450 and cleared them at frame 1550. The typed scene matched all eight expected meshes and transforms throughout the 100 changed frames. Both walks delivered all 301 frames with zero guest recorder entries, command handles or legacy list accesses. Vulkan loaded only in the viewer. The controlled run wrote the road fields directly in the diagnostic build.

The paths use authored opaque geometry. The dirt and sand materials use a fixed row of their authored color gradients. Custom-design paths, translucent grass borders and live minimap updates remain open. [Desktop renders and typed-scene evidence](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/live-standard-paths)

### Island Designer edits

A desktop route used the game's Island Designer controls to dig a one-tile pond and lay a dirt path on a copied island. The native frames matched the exact cells and model selectors from an independently saved stock run. The new riverbed and surface appeared at frame 4799, and the path appeared at frame 5160. The viewer displayed the full field throughout all 601 frames at 30 FPS. The game reported zero guest recorder entries, command handles and legacy list accesses.

On the pond edit frame, the grid already described the pond while the terrain producer still supplied the previous grass mesh. The live field now accepts the previously verified mesh and transform for that cell on the edit frame. It retains the evaluated tile while updating the wider field. A visible riverbed can also receive a missing water surface when the live river placements agree on the surface height offset.

The resident body stayed visible throughout construction. The standard outfit retained all four catalogued resident parts throughout a separate 121-frame walk. [Terrain edit evidence](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/island-designer)

The appearance catalog added `CapHatHelmetRco`, `PlayerTopsTopYshirtsL` and `PlayerBottomsPantsHot` from an independent equipment capture. It resolved the upgraded wall, roof and door from the selected QA save. All three equipment meshes and all four opaque house meshes appeared throughout the repeated 601-frame desktop route at 30 FPS. The pond and path edits matched the previous run, with zero guest recorder entries or command handles. Hair, shoes and window glass remain open. [Appearance renders and route evidence](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/island-designer-appearance)

The held-tool route added the waterscaping and cliff shovels from their authored attachments. The viewer tracked the shovel through the pond-digging motion, cleared it during path work and displayed the cliff shovel after it was selected. Tool presence and selected model matched the stock trace on all 775 comparable frames. The viewer displayed all 791 native frames at 30 FPS with zero guest recorder entries, command handles or legacy list accesses. [Held-tool renders and route evidence](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/island-designer-tools)

The native picker displayed the game's focus and availability across both openings. The viewer's Enter key reopened the picker and Right moved focus from Dirt to locked Stone. All 152 picker frames kept the same six available options while the panel faded in and out. The desktop viewer displayed all 791 native scene frames at 30 FPS with zero guest recorder entries, command handles or legacy list accesses. The NookPhone, construction dialogs and custom-design submenu remain open. [Picker renders and route evidence](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/island-designer-picker)

## Build and verify

Use a stock run of the copied save to collect `scene.raw` at the shared model evaluator and the matching resource log with `NX_TRACE_FS=1`. The wide exterior player already has the capture sink and camera observations. Add the model observer with `python -m tools.native_scene.model_capture.overlay`, supplying the pinned ExeFS and analysis inputs and the composed `code_1241.cpp` as `--source`. Link that generated source into the stock reference player. `NX_NATIVE_TERRAIN_CAPTURE` selects the raw file and `NX_NATIVE_TERRAIN_FRAME` selects the indoor or outdoor reference frame.

Add `--room-from <scene.raw> --room-open-log <stdout.log>` to the resident catalog build. Build a new `scene_overlay` with the result, compose it through `exclusive_overlay --scene`, and relink against the pinned static build. The normal standalone scene runner enables this catalog with `--room`.

The scripted desktop walkthrough and its evidence are in `private/native-room-route/proof`. Run `run-house.py --player <linked-player> --case <new-case>` from the repository root in the prepared Python environment. Add `--roundtrip` to walk out of the house and verify the return. The standalone verifier can also check a completed case with `python -m tools.native_scene.model_capture.verify_room --case <case> --assets <live-player-assets.nxs> --viewer-log <log> --require-no-vulkan --require-return --require-logical-handles`.
