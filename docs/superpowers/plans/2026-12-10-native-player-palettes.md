# Resident player meshes and native bone palettes

The captured body, shirt and jeans each provide complete live bones and immutable authored geometry. The first proof transformed every vertex before writing each snapshot. A resident asset can instead keep its authored positions, indices, UVs and four byte influences. A frame supplies a palette of composed bone and inverse-bind matrices.

- Add `NXS5` for meshes with joints. Retain the earlier snapshot versions for existing opaque, textured, Drum and masked recordings. Validate mesh influence counts, nonzero joint indices, weights, optional instance palette offsets and every matrix before upload.
- Use a Vulkan vertex shader to apply the palette before the model matrix, world bend and camera. Bind a shared storage buffer at frame time and keep the meshes and their texture descriptors resident across poses. Keep alpha-mask behavior and draw order. Retain skinned instances during optional frustum culling until animated bounds are available.
- Write both CPU-skinned and native GPU-skinned snapshots from the same measured player data. Compare the same pose and two distinct poses, including a repeat of the first pose after the update. Run the existing renderer and handoff tests with Vulkan synchronization validation.
