# Standalone native Vulkan viewer

The Windows viewer presents typed scene frames from a matching asset catalog. The game source supplies camera matrices, transforms, and material inputs. The viewer owns Vulkan submission and presentation.

## Build on Windows

Use Visual Studio, CMake, Vulkan headers, and `glslang` or `glslangValidator`. Set `VULKAN_SDK` or supply the locations with `NATIVE_SCENE_VULKAN_INCLUDE` and `NATIVE_SCENE_GLSLANG`.

Each viewer pass maps to its GLSL sources and generated modules. [Shader inventory](SHADERS.md)

```powershell
$build = 'private/native-viewer-build'
cmake -S tools/native_scene -B $build -G 'Visual Studio 17 2022' -A x64 -DNATIVE_SCENE_BUILD_VIEWER=ON -DNATIVE_SCENE_BUILD_TESTS=ON
cmake --build $build --config Release --parallel 4
ctest --test-dir $build -C Release --output-on-failure
python tools/native_scene/test_renderer.py "$build/Release/native_scene_renderer.exe"
```

Run `native_scene_viewer.exe <catalog.nxs> --follow <channel>` with a compatible typed scene publisher, or use `--stream <frames.nxf>` to review recorded scene data. Live play uses one view per received 30 Hz game frame. `--camera-trace <file>` records the camera matrix of each submitted live frame.

The scene channel holds the latest frame and one consecutive predecessor. The viewer can recover a single overwritten game frame and jumps to the latest frame after a longer gap. Rebuild the viewer and publisher together to use the three-slot channel. The rebuilt viewer also accepts older publishers. Its exit log reports the channel version and how many frames it recovered.

**Shelved experiment.** Frame interpolation is on hold. The desktop trial reached 72 camera updates per second with about 37 ms of camera buffering. The live trial recorded 35 late game frames. Keep the original 30 Hz game camera path for play and retain those results for any future revisit.

## Stock-renderer acceptance in motion

Compare native playback side by side with the stock renderer over matched game state, camera motion, and actions. Include representative object families, materials, expressions, and animations. Enable all graphical features the native viewer supports and play both captures at 30 fps with interpolation disabled.

Accept a change when placement, silhouettes, material cutouts, animation and effect timing, and stability during camera movement look consistent with the stock renderer. Minor color differences are acceptable when they are hard to notice in normal play.

Drive native rendering from scene data. Reuse translated shader logic when supplying its inputs is simpler. When a visible mismatch points to missing state, capture the specific game input that drives the effect. The native path must run without guest command recording or replay.

Run tests in the background and parallelize independent runs with up to four test instances. Record p99 time per frame, p99 deadline slack, and missed deadlines for each measured run against the 30 fps frame budget.

## On-demand furniture and held tools

Install the discovery hooks on a composed exclusive player overlay before relinking.

```powershell
python -m tools.native_scene.model_capture.furniture_overlay private/my-exclusive-player
```

Pass `--live-assets` to the managed launcher to enable on-demand furniture and equipment with a static bootstrap. Streaming profiles enable it automatically. When running the viewer directly, pass `--game-assets <romfs>` with `--follow`. The C++ worker reads and decodes the original game archives. The viewer thread uploads the meshes and textures to Vulkan and retains them for reuse during the session.

The live path handles rigid and skinned furniture in player houses. The source publishes evaluated bone transforms for furniture with an articulated skeleton. The viewer loads the authored weights and inverse binds, and uses the same palette for the color and shadow passes. New instances can arrive before the worker finishes, so the viewer presents the surrounding scene while it waits for the asset. The live asset registry travels beside the frame channel. Recorded streams still require their fixed catalog.

Recolor selection compares the evaluated material's active texture and view with the binding that supplied the tiled texture bytes. When the game supplies that binding, the decoder checks its bytes against the authored body and fabric variants. Otherwise a single successful archive open can identify a variant. Ambiguous archive opens require the evaluated binding. It uses the existing opaque, alpha-cutout and supported alpha-blend material passes. The viewer retains uploaded assets for reuse within the session and bounds that graphics cache to 512 MiB.

Held tools use the live held-slot item ID, visible shapes and evaluated skeleton to select the local model. The decoder matches the bound recolor textures to the authored archives and loads each visible section with its own material and bone attachment. The viewer uses the source frame's bone transforms for both rigid attachments and skinned sections. Fishing bobbers and slingshot pellets use the evaluated poses of their own actors, linked to the active tool by the game's actor handles. Paired tools such as the festival maracas use the second actor's own pose and shape visibility when it belongs to the same resident and item. Single-section companion meshes and pooled pellets can load before the action makes them visible. These models can load with no tool meshes in the bootstrap catalog. Rebuild both the viewer and the source when installing the asset registry for held tools.

Use `--stream-clothing` when creating the player bootstrap to omit its worn meshes. The game reports the equipped cap, top, bottoms, face accessories, shoes and bag by slot, item ID and evaluated model. Their local geometry, color and opacity textures, and authored skin bindings load through the same registry as held tools. Eyewear and mouth accessories can appear together and follow their own evaluated attachments. Glasses can use separate opaque frames and straight-alpha lenses, and supported masks use their authored cutout threshold. Shoes and bags use their own evaluated bones for both color and shadows.

Basic Custom Designs worn as a top use the design's current 32×32 colors. The source pairs the completed design with the texture and view bound to the worn shirt. The viewer loads the shirt's authored mesh and opacity mask, applies the evaluated skeleton, and caches the combined material by the design pixels and game archive contents. Reinstall the furniture discovery hooks and rebuild the source and viewer to enable this path.

Mannequins displaying a Basic Custom Design use the same shirt decoder. The native scene verifies that the garment and stand belong to the same mannequin actor. The stand uses its authored furniture mesh, while the garment uses its own placement bones and design binding.

Rigid clothing displays load their own garment geometry. Tops and bottoms use the color and opacity textures bound to the display. Caps use the matching texture in their model archive, and sock displays use the alpha in the bound sock texture. The source verifies the display actor and its stand for separate garment models, then sends the visible sections and evaluated placement.

Headwear uses the equipped model's evaluated bone transforms. The native passes handle masked fabric, separate straight-alpha visors, and supported wigs whose grayscale hair texture takes its base color from the live material.

The resident's leg mesh shares the body skeleton. The worker resolves the active sock item to its authored texture archive and composites the sock albedo over the skin-tinted leg texture using its alpha channel.

The live hair slot reports the evaluated hair model, bone transforms, base color and hat coverage for each material. The worker loads the matching hairstyle from the game archives. Scalp materials use their own live hair and skin tints and the authored color blend. The viewer interpolates vertex coverage on the animated mesh and applies the same front-face cutout in color and shadows.

Use `--stream-faces` to load the resident's body skin, eyes and mouth on demand. The source uses one live skin selector for the body, facial materials and legs. It also sends the active eye and mouth albedo and Mix fingerprints with the iris selector. The worker reads `PlayerBody` and the matching facial archives, and each section uses the resident's palette from that frame. The viewer keeps the previous appearance visible while decoding a new skin tone. The bootstrap keeps the actor and bind identifiers.

During reactions, the worker tries the eye or mouth archive most recently opened by the game. Both active texture fingerprints must match. If the archive is missing or either fingerprint differs, the worker searches the corresponding facial archive family. Active expressions take priority over queued scene assets.

The same profile loads the resident's cheek, ear, and nose meshes from `PlayerBody` as they become visible. Cheeks use the current cheek preset and the game's live color constants. Ears and the selected nose use the evaluated head transform and live skin or nose tint.

Basic Custom Designs worn as face paint use the design pixels bound to the resident's paint material. The viewer applies them to the authored head mesh with its alpha cutoff. Changing or removing the design follows the game's current material binding, and the decoded asset is cached by the design pixels and the body archive.

## Live island layout

The running game reads the current island layout from its active field data. It publishes the terrain and path grid together with the exterior acre IDs, and advances the layout revision when any of those inputs change. Live shoreline and minimap generation can start with an empty cache and needs no copied layout file.

The 3D shoreline worker uses the exterior acre IDs to select and place authored shore and ocean sections. The minimap worker uses those same acre IDs plus the terrain and path grid to draw the island's geography. Standard paths use the selected shapes, rotations, and average albedo of the authored road surfaces. A frame can display only the minimap atlas for its own revision. An inland edit can rebuild the map while reusing the shoreline. Both workers generate their outputs on demand and cache them by their layout inputs and source archive contents.

The resident pin and landmark icons use the positions and visibility from the running game's minimap layout. The viewer loads their artwork on demand from the game archives and caches it separately from the geography. The resident pin can move while the viewer keeps the same island atlas uploaded.

The running game also supplies the plaza, bridge, and incline placements for the map's geography layer. The worker loads their artwork from the game archives, applies the evaluated positions and rotations, and preserves the authored end caps as bridges change length. Infrastructure edits invalidate the minimap while the loaded shoreline remains keyed to the exterior acres.

To run without a baked minimap, omit `--minimap-from` when generating the bootstrap. A `--stream-terrain` bootstrap with live shoreline includes the live field grid automatically. To enable that grid explicitly, pass `--live-field` to the scene overlay. Install the live minimap observers before relinking.

```powershell
python -m tools.native_scene.hud_capture.stream_minimap_overlay private/my-exclusive-player
```

On the managed launcher use `--live-minimap`.

To load the coast from live exterior acres, omit `--shoreline-from` from the bootstrap and launch with `--live-shoreline`. The viewer loads the authored shore and ocean for those acres. Inland tile changes keep the uploaded shore in use, while a change to the exterior acreage requests a new shore. The live terrain, shoreline, and minimap can use the same build across islands. A catalog with a prebuilt shoreline still uses `--live-field-from` to verify the copied layout.

To stream the primary house, leave `--house-from` out of the bootstrap and install the house observers on the composed scene before generating the exclusive player.

```powershell
python -m tools.native_scene.house_capture.stream_house_overlay private/my-composed-scene
```

Launch with `--live-house`. The wall and roof use the primary house actor's evaluated transforms. Each rigid door section uses its evaluated hinge or knob transform from the same source frame.

Use `--stream-terrain` to generate a bootstrap with lightweight terrain identifiers and the shared material inputs. The viewer requests only the geometry referenced by the current scene and reads those BFRES sections from the game. The existing native grass, cliff, water and shadow passes use the same material inputs when the geometry arrives.

For standard Island Designer paths, omit `--roads` from the bootstrap and launch with `--live-roads`. The native scene uses the model selector, variation, rotation and elevation of each evaluated land cell. Only path variants present in those cells are requested.

Basic Custom Designs displayed on the ground use a separate layer in the live island layout. With the live field grid and on-demand assets enabled, the source pairs each placed tile with the game's 32×32 palette-expanded design. The viewer loads the authored ground mesh from `FldUnitRoadMyDesign` and uses the design's alpha to show the surface underneath.

## Room, facility, and outdoor models

Use `--stream-rooms` and omit `--room-from` to load house interiors as you visit them. The source sends the evaluated shell shapes and the flooring, wallpaper, stair, curtain, and trim textures bound to each surface. The viewer reads the original archives, applies the evaluated curtain bones, and keeps the camera-facing wall cutaway.

The viewer keeps the loading card up on startup and at scene changes while it finishes the room shell, the resident's visible appearance, and furnishings near the entrance view. It gives those requests priority using the first live camera and resumes ordinary background loading when the first view is ready.

Generate the bootstrap with `--stream-world-models` alongside the room, facility or field metadata you want to use. This retains section, material and skeleton identifiers. Evaluated models request the needed sections, including NPC expression changes. The viewer loads their geometry, color and opacity from the game archives. It retains them in Vulkan memory during play and reuses decoded sections on later launches when the source archives match.

Outdoor villagers with `NpcNml` body archives load without catalog entries. The source sends the admitted sections, evaluated bones and active eye or mouth albedo. The viewer verifies each expression against the villager's embedded textures and uses the authored base expression while loading a new one. The game can also select between distinct beak meshes through its evaluated shape visibility.

Outdoor special characters with `NpcSp` body archives use the same on-demand path, including alternate authored body variants. Their supported translucent sections also use the authored face direction and opacity map or embedded albedo alpha.

Public interiors use the current facility shell and the actors' shared scene heap to admit character bodies and expressions. Separately evaluated garments join the wearer by authored character identity and current root position. With `--stream-world-models`, those meshes and textures load directly from the game archives. The decoder matches shirts and bottoms to the live color and opacity fingerprints. Shoes use the textures embedded in the authored model.

Use `--stream-facilities` and omit `--facility-from` to discover the airport, shop, tailor, Resident Services and studio room shells during play. The source checks that each fixture belongs to the active shell's allocation group and sends evaluated bones for moving parts. The viewer loads their meshes and supported opaque, cutout and straight-alpha materials from the game archives.

Villager shirts and dresses use the evaluated garment skeleton. The source reports the bound albedo and opacity fingerprints, and the worker matches them to a `TopsTex` archive opened by the game. The native color and shadow passes use the garment's authored alpha cutoff. A new outfit can load during play with the same bootstrap.

Tools, hats, and accessories with their own model archives can follow outdoor NPCs. The source verifies the evaluated actor assembly and publishes its admitted sections. The worker uses each section's authored bone attachment, skin bindings, and supported material state. For recolored sections it matches the live texture fingerprint to the authored variant. Resident equipment uses the held and worn item slots.

Combine `--foreground` with `--stream-world-models` to load supported plants and stones when their item placements appear. The foreground pass uses the existing foliage atlas rows and the authored gradient and opacity maps, including the opacity test in the directional shadow pass.

With the live field grid and foreground streaming installed, fences load from the current island item layers. The renderer uses the field's world origin and terrain elevation to place each segment. When the game adds or removes a fence, neighbors on the same level and in the same authored family select the new end, straight, corner, three-way, or four-way mesh. Painted variants share the model and select their color from the authored gradient. The current materials cover the regular fence surfaces. Winter snow caps are still pending.

Generate a bootstrap with `--stream-field-props` for on-demand outdoor structures. The source discovers models in opened archives and publishes their evaluated transforms and bone palettes. The viewer loads the authored geometry, materials and bindings, including rigid sections attached to moving bones. Use `--live-field-props` with an existing player that already has the field observers to stream additional structures alongside its catalog entries.

Seasonal tents, stalls, garlands and decorations use the same on-demand path. For event props the source sends the evaluated shape mask, which lets the viewer load the active sections with their own materials and bone bindings. The New Year's countdown board also sends evaluated texture transforms. The viewer loads the LED mask, the digit atlases and the localized scrolling text directly from the game archives.

The same outdoor stream handles placed furniture absent from the bootstrap. The source verifies that the furniture actor belongs to the island's current scene and sends its placement, active recolor textures, and evaluated bones. The viewer loads the furniture directly from the game archives using the same decoder as house furniture.

Localized outdoor signs use the game's active albedo binding. The viewer matches it to an authored language archive and loads that sign section separately. When the bootstrap has field shape metadata, the live sign can replace its catalog counterpart.

The flags at Resident Services and the airport dock use the design pixels bound to their cloth and the bones evaluated for the current frame. Each cloth mesh loads independently from its authored archive, alongside either streamed or catalog-backed outdoor structures.

Standing easels placed from Basic Custom Designs use the game actor's placement and the design bound to each canvas. The viewer loads the wooden frame and canvas meshes from the original easel archive. Each distinct design and visible shape selection gets its own cache entry, so multiple easels with different designs can share the scene.

Supported furniture glass can use an authored constant tint and a separate opacity map. The material worker reads both directly from the archive and preserves the section's live bone transforms. Grayscale glass backing keeps its authored front-face rule so the inside of the cabinet or vessel remains visible. The native translucent pass tests opaque depth with shadows enabled, including when the first glass mesh arrives after launch.

## Reaction particle assets

The live particle reader opens the original outdoor `Park_Static` archive. It resolves texture IDs in emitter order, reads sampling fields for each binding, and decodes the authored color and mask channels.

Install the reaction observer on a composed player and relink. Launch with `--reaction-particles` to enable the native effects.

```powershell
python -m tools.native_scene.reaction_particles_overlay private/my-exclusive-player
```

When the game opens the effect archive, the viewer loads the flower primitive and primary color texture, the ripple's glow and ring masks, and the five authored frames of the Surprise exclamation mark. The observer checks the live emitter bindings and reads per-particle birth positions, velocities, sizes, and lifetimes. World-space particles use the birth transform. Local billboards follow the emitter's current transform. Surprise advances through the sprite atlas on the 30 Hz source clock and holds the last frame until the particle fades.

The worker reads standard single-texture billboards by emitter set and live texture binding. Fixed-UV sprites use their authored origin and particle birth rotation. The viewer reuses uploaded textures and geometry during the session.

The left and right shock effects use the authored sprite offset and individual birth rotations to fan three lines around the live emitter anchor. The native material uses the line silhouette for coverage and varies the authored yellows with the watercolor and gradation maps. Both sides reuse the decoded pixels in memory. Exact stock shader blending for the shock lines, the ripple's noise-driven refraction, and the flower's auxiliary material layers remain open.
