# Native terrain proof implementation plan

> For implementation, use the superpowers test-driven development and verification-before-completion guidance. The standalone proof and the independent capture work can be developed in parallel against the contract below.

**Goal.** Render a real captured ACNH island terrain scene locally with Vulkan, independently of guest execution, recording and replay.

**Architecture.** A read-only 3.0.3 reference capture resolves terrain placement and camera data before guest command encoding. The local asset decoder supplies vertices and triangle indices. A standalone executable validates a typed snapshot, records Vulkan draws, reads an offscreen image back and reports scene coverage.

**Spec.** `docs/superpowers/specs/2026-12-10-native-renderer-design.md`

## Contract

The standalone CLI is `native_scene_renderer <snapshot.nxs> <output.ppm>`. The binary format uses little-endian 32-bit scalars throughout. It begins with four bytes `NXS1`, then `uint32 width, height, mesh_count, instance_count`, then `float view_projection[16]`. Each mesh is `uint32 vertex_count, index_count`, `float positions[vertex_count][3]` and `uint32 indices[index_count]`. Instances follow in original captured order. Each is `uint32 mesh`, `float rgba[4]`, `float model[3][4]`. Matrices are row-major. The view-projection produces Vulkan clip coordinates and the renderer uses a positive-height viewport. Indices are triangle lists. There are no raw guest addresses in `.nxs`. A private JSON report carries asset IDs, frame ID, capture omissions and source data provenance.

Keep all real game assets and generated outputs under `private/`. Only run the first milestone on the desktop. Keep the existing renderer and the dirty runtime worktree separate from the standalone target.

## Tasks

1. **Validate the snapshot.** Implement `tools/native_scene/snapshot.h` and the Windows-independent validation in `snapshot.cpp` with a `load_snapshot(path)` returning owned `Scene`, `Mesh` and `Instance` data. Validate finite matrices, bounded dimensions, counts within the file, triangle indices, mesh references and no trailing data. Add a Python serializer in `tools/native_scene/snapshot.py` with faithful scalar order and acceptance tests covering truncation, bad mesh references, invalid indices and nonfinite camera data. Test against a mesh and transform with known projected bounds.
2. **Build the independent renderer.** Add `tools/native_scene/CMakeLists.txt`, a Vulkan implementation and a host-authored vertex and fragment shader. The renderer consumes the `Scene` contract, submits real triangle draws with depth testing, writes a P6 PPM and reports counts and timings. The target builds without the rest of ACNHRecomp. Test a near/far overlap, spatial placement of two instances, deterministic readback and rejection before device creation for bad input. Inspect executable dependencies for the absence of guest or NVN replay libraries.
3. **Capture and normalize real terrain.** Keep the version-guarded reference diagnostic separate from the offline target. Pin the verified ACNH 3.0.3 main build and observe accepted terrain instance and model data before the NVN record hook. Obtain actual camera matrices from the same frame. Decode `FldUnit` ground and visible bank or cliff mesh positions from the local BFRES source. Cross-check resource identity against existing independent asset evidence. Record unsupported items by category. Keep the raw fixture, reference screenshot and `.nxs` under `private/`. Do not assert a resource or transform layout that the captures have not verified.
4. **Check local parity and ownership.** Render the normalized island snapshot with the guest process closed. Compare camera framing and the position, outline and occlusion of the supported terrain to the same reference frame. Preserve the output and capture metadata. Repeat the render and report renderer CPU submission, GPU timing when available, geometry coverage and remaining differences. A synthetic render is a component check and cannot substitute for the captured view.

## Review focus

- An invalid length, unsupported version or out-of-range index must fail before allocation or Vulkan submission.
- Camera/transform row order and the Vulkan vertical and depth conventions must agree between producer, fixture and shader.
- Source geometry must have a verified mesh identity and opaque classification. Unsupported parts must be accounted for instead of silently substituting geometry.
- Guest pointers, reference renderer state and temporary capture memory must not be dependencies of the standalone executable.
- A valid image needs the actual same-frame camera and visible placements; a rendered diagnostic triangle or a hand-arranged island is insufficient evidence.
