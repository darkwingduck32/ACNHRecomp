# Player model assembly capture

The opt-in probe observes the copied-save fixture's resident slot zero after the actor component publishes its model world state at guest `63c208`. It requires the primary PlayerActor vtable, component and body back-pointers, the slot's full handle, a live registry entry, and the same actor at that index. The scope targets the existing solo outdoor reference fixture.

| Kind | Subtype | Fixed fields | Payload |
| --- | --- | --- | --- |
| 70 | 0 | Actor, body, assembly, full handle, site, component | Model assembly root as 3×4 rows, followed by leaf count |
| 71 | Assembly leaf index | Actor, assembly, model, FMDL, SkeletonObj, handle | Bone count, parent and attachment bone indices, leaf flags, exact FMDL name |
| 72 | Bone index | Same identity as kind 71 | One padded column-major world bone matrix |
| 73 | 0 | Actor | The bounded publisher count was exceeded |
| 74 | 0 | Equipment actor, body, assembly, equipment handle, site, component | World 3×4, leaf count, owning resident handle, equipment type, two item words, validity bit |
| 75 | Assembly leaf index | Same model identity fields as kind 71, keyed by the equipment handle | Same metadata as kind 71 |
| 76 | Bone index | Same identity as kind 75 | One padded column-major world bone matrix |
| 77 | 0 | Equipment actor | The bounded equipment publisher count was exceeded |
| 78 | Equipment slot ordinal | Resident actor and handle, equipment actor and handle, vtable offset, component slot offset | None |

The observer runs only in the three captured frames. It allows up to 16 publishes per frame, 32 leaves per assembly and 64 bones per selected cap or body leaf. The archive identifiers are copied while the model assembly is live. Exact geometry still comes from the corresponding local authored archive.

`selection.select_player(capture)` joins matching owner, model and bone records in the selected frame and rejects stale handles and incomplete or changing palettes.

`body.load_player_body(capture, game_root, untiler=...)` loads the authored smooth `Body__mSkin` section. It poses each vertex using the name-verified live 46-bone `PlayerBody` palette, the authored 30-entry smooth skin remap and inverse binds, and four normalized byte weights. The authored rest hierarchy reproduced all source vertices within 2.11 × 10⁻⁶ units per coordinate in the copied asset. The optional 384 × 384 BC1 texture is the authored base albedo. Runtime personalization, other body materials and light response remain outside this preview.

The equipment observer accepts a separately registered cap or tops actor only when its full live handle matches an active equipment entry of the same selected resident. Three consecutive fixture frames captured `CapHatBaseball0`, with its own rotating and translating world transform, and none captured the tested tops actor. `cap.load_player_cap(capture, game_root, untiler)` independently resolves the item ID through `ItemParam.bcsv`, checks the live FMDL and the one-bone pose, and returns the 812-triangle rigid section with its 256 × 256 BC7 albedo. The material is opaque.

The active equipment entries follow the stock reads at `224ad28` and `2249920`. Standard double-buffered records use the handle at `+0x28` and stride `0x20`, with the low bit at `+0x10` selecting the active buffer. The special record uses the handle at `+0x1c` and stride `0x14`. The roster diagnostic records types only for handles that still pass the registry's generation and active checks. It does not read unevidenced types' model or item fields.

The torso roster proved that the resident's active slot at component `+0xbde8` held the actor with vtable `4985068` in all three fixture frames. Its native initialization binds `mTops_Alb` at `2477d58`. A separate evaluator probe at `38d6dac` accepts only a named `PlayerTops` FMDL which is an exact leaf of that still-owned live actor's assembly. It captured the 20 evaluated bones of `PlayerTopsTopTshirtsH` in every fixture frame. The source site is preserved in the equipment owner row.

`tops.load_player_tops(capture, game_root, untiler)` validates item 12115's base variant and resolves it to `TopsTexTopTshirtsHHellofr0`. It emits the 676-triangle `Body__mTops` using the live torso palette and authored smooth skin data. FMAT specifies UV0 for opacity and color, both faces, LEQUAL depth, depth writes and GEQUAL alpha at 0.5. The packed preview preserves the original 256 × 256 opacity texels and bilinearly resamples the 320 × 320 color. It uses only the base mips.

```powershell
py -m tools.native_scene.player_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --terrain-overlay private/<new-overlay>
py -m tools.native_scene.terrain_bypass.relink --base private/handoff-camera/static-build --mapping private/<new-overlay>/mapping.json --output private/<new-overlay>/reference-player.exe
private/venv/Scripts/python.exe -m tools.native_scene.reference_capture.run --player private/<new-overlay>/reference-player.exe --case private/<new-case> --frame 1380 --yaw 24 --pitch 12 --zoom 1.2
```

For a combined reference, apply the reference overlay, Drum, water, house, tree and player generators in that order to the same private output. The tree and player generators extend existing mapped sources, preserving the house and tree hooks in both overlapping guest translation units.


The combined orbit fixture observed typed bottoms item `(4186, 0)` and `PlayerBottomsPantsNormal` with its 15-bone world palette on frames 1379?1381. `bottoms.load_player_bottoms(capture, game_root, untiler)` resolves `BottomsTexPantsNormalDenim1` via ItemParam and emits the 796-triangle `Body__mBottoms` section. It preserves the UV0 BC4 256 ? 128 opacity grid with GEQUAL 0.5 and resamples the authored BC7 320 ? 160 base color. The separately authored translucent `Body__mSoftmesh` section is excluded.

The same fixture observed `PlayerHairCap05` and its 18-bone palette at both the skeleton evaluator and model-root publication. The ten differing matrices stay in separate snapshots. Selection uses the complete root-publication snapshot. The hair material has front-face masking and no explicit opacity map. It requires shader attribution before the preview can draw hair. Body eye, mouth and cheek meshes can reuse the observed body palette once runtime visibility, expression and material bindings are available.


The cheek probe captures the selected BRTI identity returned at main + 0x224b284. At the same `PlayerBody` root publication as the pose, row 79 is emitted only if the still-registered resident has the same generation and selector and the named FMAT slot still contains the selected BRTI's texture/view pair. Row fields repeat the kind 71 model key. Word 0 is the selector and bytes 16?79 contain the bounded BRTI name. The probe holds copied metadata and compares pointer values without dereferencing retained resources. Missing evidence emits no row. `face.select_cheek_texture` resolves the observed name to an authored 128 ? 128 BC1 SRGB entry. Eye and mouth expression bindings, skin shader personalization and face material evaluation remain open.


Row 79 subtype 1 carries the skin personalization selector recorded from component +0xc1b0. The resident setter at main +0x224b3c8 writes this byte before selecting the matching row in `CharaMakeSkinColorParam.bcsv`. `face.select_skin_parameters` returns the authored channel values and `face.select_skin_const_color0` returns the exact RGBA input to the named `mSkin/const_color0` assignment. The registration at +0x2240b08 to 0x2240b98 names this parameter, and +0x224b478 to 0x224b48c supplies the first vector from +0x80d910, whose RGB channels are stored at BCSV offsets 36, 32 and 28. The combined orbit verified skin selector 1 and `mCheek_Alb.1` on all three captured frames. The skin operand is measured, while application of that operand within the original shader remains unmodeled.


The local Park_UBER FSHA and sampled geometry fingerprints independently identify the outdoor color pairs below. The older orbit draw archive supplies both index and vertex-buffer fingerprints; the face capture supplies the matching typed PlayerBody and PlayerHairCap05 model identities, live transforms and face selectors. The shader join is independent of the typed scene feed.

| Material | FSHA program | BNSH variation |
| --- | ---: | ---: |
| mSkin | 2880 | 4856 |
| mCheek | 2856 | 4816 |
| mEye | 3656 | 4824 |
| mMouth | 3648 | 4832 |
| mHair | 6192 | 4880 |

The Park_UBER material block packs force alpha at 0xc8, alpha cutoff at 0xcc, const_color0/1/2 at 0xd0/0xe0/0xf0, and translucency depth-pass alpha at 0x1d0. In the translated fragments that material block appears as slot c6. The standard shader uses UV0 for the albedo, normal and mix samples.

For mSkin the per-channel input to lighting is `saturate(albedo * const_color0 + saturate(Mix.r * (1 - saturate(NdotV)) * const_color1))`. The mix map has red values from 0 to 255. NdotV uses the shader's normalized, tangent-space normal-map reconstruction and view basis. The cheek adds const_color2 to sampled color before applying const_color0, then adds the view-dependent const_color1 term. The default native preview uses the decoded albedo. The opt-in skin-base profile applies the measured linear tint term.

The hair shader builds coverage from interpolated vertex color. Its vertex stage dots mesh color against the four User0 values at byte 416. The fragment stage clamps that result and compares it with GEQUAL against the material alpha reference. A second test discards when the unclamped coverage times material force alpha times depth-pass alpha is nonpositive. Both color and depth variants apply this rule. The texture named mHair_Mix is not the coverage source. Exact hair preview integration still needs live User0 selector values and material constants, and front-face-only culling.

`player_capture.live_assets --skin-base` bakes the observed `mSkin/const_color0` into the authored sRGB `mSkin_Alb` base mip. It decodes sRGB into linear light, multiplies the three measured channels, and encodes RGB back to sRGB for the current UNORM preview. Alpha bytes are preserved. The profile records its selector and tint in `live-player-assets.json`. Its compiled catalog requires the currently registered resident's selector at component +0xc1b0 to match before publishing the actor. The view-dependent normal and mix-map term, game lighting, and authored shading remain pending.

The optional `face_binding_probe` overlay observes BRTI identity after the Eye/Mouth FMAT texture and view assignment at `1564ad0`. It fingerprints the full authored tiled base mip while the source resource is readable. At typed PlayerBody root publication it records kind 79 subtypes 2 and 3 only if the current FMAT objects match the observed assignment. The stationary copied-save orbit selected `PlayerEye16` / `mEye_Alb.0` and `PlayerMouth03` / `mMouth_Alb.0` independently at frames 1379–1381 before the terrain pass. `expression.load_expression_asset()` joins these rows to the selected resident's 46-bone palette and verifies the local authored source. The eye and mouth are 56-vertex/78-triangle and 37-vertex/50-triangle sections respectively.

`mouth_base.load_mouth_base()` bakes the authored mouth base term by mixing the bound linear albedo toward the captured skin tint using the red channel of the authored same-suffix Mix map. The tint is shared with mSkin through material slot 5 in the resident setter. The view term, normal response and lighting remain pending. The live binding of the companion Mix map still requires measurement.

Build with `--skin-base --mouth-from <capture>` and run with `--mouth-base` to include the mouth. Both meshes use the same 30 authored matrices. The live collector reuses the body palette offset when the current owner, skin selector and mouth albedo fingerprint match the catalog. A separate three-frame witness matched `mMouth_Mix.0` to the active slot as well as the authored companion. The mouth profile currently checks the albedo at presentation time.

Build with `--eye-from <capture> --eye-frame <frame>` to add an eye with the live albedo, Mix and iris observations. Run with `--eye-base` to include the eye and report the source slots that match. The resident shares the body palette with both expression meshes and keeps the full outfit at 59 matrices. A paired orbit matched the independently composed 1280 × 720 image with both expression meshes. The eye matched in 109 of 121 raw-free stationary frames. Other slots omit this eye mesh when the binding guard cannot confirm the selected profile. The preview applies the measured base color and leaves view-dependent response and scene lighting open.

`eye_base.load_eye_inputs()` prepares the exact posed `Body__mEye` section, bound BC7 sRGB albedo and authored same-suffix BC7 UNORM Mix map. Eye and body use identical 30-matrix GPU palettes. The translated eye fragment's view-independent base clamps albedo RGB plus albedo alpha times iris RGB, then adds Mix.r times the captured skin RGB and clamps again. `eye_base.bake_eye_base()` requires measured linear iris RGB. The original view-dependent term and lighting are outside this preview.

Guest `2247030` publishes the iris ordinal at component +0xc1ab, then `80e5a0` returns the selected `CharaMakeEyeColorParam.bcsv` vector for the mEye slot-4 write at `22470c4`. The table vector is RGB from offsets 8, 12 and 4. The optional `iris_probe.generate()` stages a kind 79 subtype 4 witness of that exact assignment, invalidated by four identified overrides of slot 4. `eye_base.select_iris_rgb()` requires the runtime vector and the authored row to match exactly for the owning PlayerBody. The earlier expression capture contains no iris record.

The optional `face_mix_probe.generate()` composes after the face albedo probe on the same private overlay. The authored Eye and Mouth FMAT dictionaries both bind the Mix texture as `_s0` at slot 2. The observer checks the slot name and texture/view pair after the same assignment instruction at `1564ad0`, then checks the pair again against the same model during typed PlayerBody publication. Kind 79 subtypes 5 and 6 carry the Eye and Mouth Mix identities respectively. `face_mix.qualify_mix()` accepts only a same-frame row whose owner, expression suffix and complete tiled base-mip fingerprint agree with the corresponding isolated authored expression archive. Existing raw captures lack these rows.

`hair_base.load_hair_geometry()` resolves the observed `PlayerHairCap05/Hair__mHair` skeleton publication and decodes 537 vertices, 714 triangles, the six smooth remap matrices and the independent UNORM `_c0` coverage stream. The first three stored weights sum to 255; the fourth is padding and is discarded. `hair_base.clip_hair_coverage()` clips posed triangles against a supplied User0 selector and positive GEQUAL reference, with positive force and depth alpha. The original FMAT defaults are force 1, ref 0.5 and depth alpha 1. User0 comes from a separate live uniform block, so these defaults cannot establish the active selector.

`hair_replay_witness.stage()` produces a private `nvn_draw_trace.cpp` replacement for independent stock replay validation. It guards on the shader pair and the authored index bytes and reports the exact recorded User0 coverage vector, three material alpha fields and polygon culling state. Run with `NX_TRACE_HAIR_INPUTS=1`, `NX_DRAW_SLOW=1` and the desired `NX_TRACE_FRAME`. It does not prove the source object that populated User0 before encoding. A typed live source and verified current hair colors remain pending.

## Live expression families

The C++ viewer warms the eye and mouth families after a live binding confirms each original archive. First-view and requested assets take priority, and the viewer uploads at most one queued asset per poll. A warmed expression matches the game’s selected name, skin and iris selectors, and tiled base-mip fingerprints before it is drawn. Each draw still uses the current frame’s evaluated pose. `NX_NATIVE_SCENE_FACE_TRACE=1` records requested and drawn asset IDs for cadence checks.

The signed face material also observes the resident’s active `_n0` texture and view. A joined albedo, Mix and normal binding identifies the original expression for live drawing and preloading. The Vulkan pass uses the skinned tangent basis, current view, skin rim preset and eye iris preset to shade the authored geometry. The baked base remains available for older streams and devices without sampled signed BC5 support.

Pass `--expression-families` to `tools.native_scene.player_capture.live_assets` alongside `--skin-base` and the existing eye or mouth capture options. The catalog includes the authored Albedo and Mix pairs in each witnessed archive. Pairs with identical tiled base mips share a mesh and texture. The manifest lists those aliases and the corresponding mesh and texture indices.

The live collector checks the selected resident, skin and iris, then matches the two currently bound texture/view pairs to entries in the loaded archive. The catalog selects the expression mesh by both base-mip fingerprints. Each expression uses the evaluated body palette on the same 30 Hz scene frame. Profiles built without `--expression-families` keep their base binding checks.

The copied-save desktop route and a reaction exercised four distinct eye pairs and three mouth pairs across 800 presented frames. Both face sections appeared in every archived frame and shared the resident's palette. The catalog contains 16 authored eye pairs and nine mouth pairs, including two eye aliases. [Desktop expression proof](../../../private/native-room-route/proof/native-facial-expressions/desktop-expressions.json)

## NPC expressions

Pass `--npc-expressions` with an outdoor model or facility capture to catalog the authored eye and mouth albedo variants in each observed NPC's BFRES. The evaluator matches the active material's texture and view to the embedded BNTX entry. Each variant uses the section's existing geometry and evaluated skeleton. The preview uses the native albedo pass for these NPC materials.

The viewer can load Wisp’s independently bound albedo and Mix textures from `NpcSpGstB`. Mix alpha sets the authored front-face cutout at 0.5, and the eyes and mouth use the evaluated pose. The translucent Wisp shell and the `NpcSpBoc` soft mesh fade against the rendered opaque depth, using their authored fade distances.

The native Surprise billboard uses the original nine-entry tile sequence, scale and opacity curves, and the current emitter’s evaluated age, scale and tint. Its translucent pass reads opaque depth for the intersection fade and uses the stock particle’s optical-density color formula.

The Curiosity reaction uses the same live billboard path with its 12-cell question-mark atlas, 17-tick sequence, and three authored opacity keys. The source selects the first tile on the birth frame and holds the last tile as the effect fades. The copied-save route uses the reaction wheel in both renderers and covers the full 41-frame emitter lifetime. [Stock and native motion comparison](../../../private/native-model-admission-work/curiosity-motion/evidence/curiosity-stock-native.mp4)

Laughing uses two independently phased sequences in the three-cell ray atlas. The native source applies each particle’s evaluated birth angle, mirrors the second emitter’s texture coordinates, and uses the evaluated opacity from the stock material program. Both ray clusters appeared for the same 35 frames in the copied-save reaction-wheel route. [Stock and native Laughing comparison](../../../private/native-model-admission-work/laughing-motion/evidence/laughing-stock-native.mp4)

Inspiration uses a three-cell bulb atlas and two velocity-aligned spark emitters. The live particle ages drive the unlit, white, and yellow bulb phases, the two spark palettes, and the fades. The copied-save reaction-wheel route covered all 36 bulb ages, including the three-frame white spark and 25-frame amber spark.

Sneezing uses the authored `circle03` opacity mask and four-key size and opacity curves. The puffs follow the drag, gravity and stretch read from the live emitter, with soft depth fade where they meet the resident. The copied-save reaction-wheel route covers all eight traced ages and the fade of both upper puffs.

Smug uses the authored six-cell `twink04` opacity atlas. The live particles select their cells on a ten-tick sequence and use the original pink-to-yellow color curve. The final transparent cell ends each sparkle burst.

Glee uses four musical notes with separate live births. The original scale, opacity, and color curves follow each note's age, while its evaluated launch and authored sway carry it upward and away from the resident. The copied-save reaction-wheel route covers all 40 ages of each note.

Flourish evaluates five stars and three circle emitters from the same live reaction. Each star selects the original atlas cell from its particle age and mirrors it when the evaluated birth orientation turns the sprite around. The circle emitters share their opacity mask and keep their individual fades and particle births. The native viewer uses the original optical density and intersection fade for both textures. [Stock and native Flourish comparison](../../../private/native-model-admission-work/flourish-motion/evidence/flourish-stock-native.mp4)

The daytime desktop archive contains 25 alternate expression meshes across seven NPC models. The same catalog rendered the announcement presenter and the staff in Resident Services. Replacing only the presenter's eye or mouth mesh with its neutral version changed the corresponding face region in the Vulkan image. [Outdoor frame and deadline report](../../../private/native-room-route/proof/native-npc-expressions/native-present-native-npc-expressions-day.json) · [Studio comparison](../../../private/native-room-route/proof/native-npc-expressions/native-npc-interiors-image-pairs.json)

## Evaluated shape visibility

Pass `--model-visibility` with outdoor, facility, or room model captures to use the evaluated model's admitted shape list. The collector matches each catalog section by its authored shape index before emitting a typed instance. It uses the authored visibility flags when the live list cannot be qualified.

The desktop walk captured `FaceBad`, `FaceGood`, and `FaceNothing` on two independently animated NPC models. A controlled run also selected each beak through the game's bone visibility setter. The native viewer used the NPC's existing skinning palette for every selected beak. [Frame verification](../../../private/native-room-route/proof/native-model-admission/native-present-native-model-admission-day.json) · [Same-pose comparison](../../../private/native-room-route/proof/native-model-admission/beak-render-comparison.json)

## Live equipment variants

Pass `--equipment-from <scene.raw>` to the resident catalog builder to add supported caps, tops and bottoms from an additional resident capture. The capture ties each model and item to its resident equipment slot. The builder loads the corresponding authored textures and skeleton. Repeat the option to include multiple outfits in one catalog.

The runtime uses the resident's current item, registered actor and evaluated model to choose the mesh in each slot. Supported caps use a rigid transform. Supported garments use their own bind matrices and packed vertex influences, including three-weight layouts. Eyes and mouth retain the body palette as equipment changes.

Pass `--held-tool <item-id>` to add an authored rigid tool. The builder reads the attachment bone from the BFRES section. The active held slot, item and named model must agree before the runtime publishes that bone's evaluated transform. Repeat the option to enroll multiple tools in the same catalog.
