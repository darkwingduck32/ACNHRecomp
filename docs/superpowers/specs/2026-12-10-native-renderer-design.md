# Native renderer design

The renderer will consume an island scene directly. The destination architecture runs the existing game simulation and hands owned scene data to a host renderer. The host builds and submits its own Vulkan work. Guest NVN command recording, command handles and host replay are absent from that rendering path.

## First milestone

Render a fixed outdoor scene from a copied ACNH 3.0.3 save in a standalone offscreen Vulkan executable on the desktop. Choose a view with recognizable opaque terrain contours, such as ground meeting a cliff or riverbank. Render those sections using their captured placements and camera. Success requires real geometry from the snapshot, a saved reference image from the same scene and a report of which scene items were rendered. Start from the repeating `FldUnit` ground section already identified by local profiling. Include additional static props where the same verified capture path provides their resource identities. A separate prop extraction path can follow the terrain proof. Preserve the source scene and separately record unsupported material or geometry classes so coverage can grow intentionally.

The frame is a proof of native scene submission and placement. Original material parity, animation, shadows, water, foliage alpha, UI, and simulated GPU readbacks each need their own later work. Run current development and verification on the local desktop.

## Capture

The reference player loads the copied save and freezes camera and input for one outdoor frame. Capture camera matrices and model, mesh, material, visibility and transform data at a verified scene or model boundary before guest command encoding. The known ACNH 3.0.3 pass-four terrain path gives us a starting point. The accepted-node prep in `port/acnh-engine` provides candidate object and instance inputs. Confirm the build ID, instruction site and actual data before using them. The private asset catalog can cross-check mesh identity, including `FldUnit / Base_0 / Base_0__mGrass`.

The capture records stable local resource identities, mesh and section indices, instance transforms, view and projection, viewport and frame ID. It copies anything that needs to outlive the capture boundary into host-owned storage. Asset geometry comes from the user's local game archive or verified resource data before command recording. The recorded display image from the reference run is a separate comparison artifact. Neither an NVN command list nor a replay trace is an input to the native renderer.

## Rendering

Use a versioned snapshot format containing the camera, immutable CPU mesh streams and indices, per-section material color, and typed instance records. Compile the small host-authored opaque shaders to SPIR-V before launching the renderer. Start with depth testing. Keep mesh and instance validation independent of Vulkan. The renderer owns its device resources, pass setup, command buffer submission and readback. It emits an image and item counts. Game dumps, snapshots, raw assets and comparison images stay under `private/`.

The offscreen executable can link the Vulkan loader and existing device-independent helpers where useful. It has no dependency on the recompiled game modules, `CmdList`, NVN recording entry points or the replay dispatcher. It must run from a captured snapshot with the reference player closed. Malformed records and unresolved required meshes fail with an explicit error. Known unsupported scene items are counted and identified by category.

## Verification

- Capture the frame and verify its camera, resource identity and world transforms against the reference capture. Use one directly recognized terrain mesh to establish winding, handedness, units and projected bounds before expanding the scene.
- Render on the local Vulkan device. Compare the terrain silhouette, camera framing and landmark placement to the separate reference image. Check that depth ordering is correct when meshes overlap. Report coverage and retain any visible material differences.
- Run the same snapshot twice and compare the output. Check startup from a standalone directory, with the reference executable and game-module DLLs absent. Verify through the target dependencies and source that no guest recording or replay is executed.
- Test rejection of a truncated snapshot and invalid mesh indices. Measure capture time separately from renderer CPU submission and GPU time.

After the offscreen proof works, connect the same scene records to a live producer. Establish the ownership boundary across worker joins, then account for simulation-visible GPU writes, temporal state and presentation before switching a live game frame to native rendering. The existing renderer remains usable in its own mode for reference capture.
