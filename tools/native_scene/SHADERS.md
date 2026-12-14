# Native renderer shader sources

## Standalone renderer and viewer

`native_scene_vulkan` compiles its GLSL to Vulkan 1.0 SPIR-V at build time. The renderer, viewer and live DLL use that library. The build emits one `<module>_spv.h` per entry in the shader manifest, and the Vulkan pipeline selects the corresponding bytecode array. [Build manifest](CMakeLists.txt) · [Pipeline creation](render.cpp)

| Pass | GLSL sources | Generated modules |
| --- | --- | --- |
| Flat terrain | `terrain.vert`, `terrain.frag` | `terrain_vert`, `terrain_frag` |
| Textured terrain and meshes, including skinned, cutout and straight-alpha materials | `terrain_textured.vert`, `terrain_textured.frag` | `terrain_textured_vert`, `terrain_skinned_vert`, `terrain_textured_frag`, `terrain_masked_frag` |
| Emissive meshes | `terrain_textured.vert`, `emissive.frag` | `terrain_textured_vert`, `emissive_frag` |
| Grass, detail normal and edges | `terrain_grass.vert`, `terrain_grass.frag` | `terrain_grass_vert`, `terrain_grass_frag`, `terrain_grass_detail_frag`, `terrain_grass_edge_vert`, `terrain_grass_edge_frag` |
| Foliage | `terrain_foliage.vert`, `terrain_foliage.frag` | `terrain_foliage_vert`, `terrain_foliage_frag` |
| River, ocean and waterfall surfaces | `water_surface.vert`, `water_surface.frag` | `water_surface_vert`, `water_surface_frag` |
| Directional shadow casters | `shadow_caster.vert`, `shadow_mask.frag` | `shadow_rigid_vert`, `shadow_rigid_mask_vert`, `shadow_skin_vert`, `shadow_skin_mask_vert`, `shadow_mask_frag` |
| Shadow application | `shadow_apply.vert`, `shadow_apply.frag` | `shadow_apply_vert`, `shadow_apply_frag` |
| Sprites and screen overlays | `sprite.vert`, `sprite.frag` | `sprite_vert`, `sprite_frag` |

Game-side NVN draws resolve translated shaders by hash through the NVN runtime's shader cache. The standalone shader manifest supplies every module used by the viewer's Vulkan pipelines. [NVN shader cache](../../runtime/src/nvn/nvn_shaders.cpp)

## Auxiliary proofs

The diagnostic projects below compile their own GLSL entry points. The three CMake proofs configure independently with `cmake -S <source directory> -B <build directory>`. The overlay generators compile their shader modules into the overlay's build outputs.

| Proof | GLSL inputs | Build entry point |
| --- | --- | --- |
| Water field compute | `water_capture/wave_field.comp` and `wave_math.glsl` | [water_capture CMake](water_capture/CMakeLists.txt) |
| Water field graphics splice | `water_capture/wave_image.vert`, `wave_image.frag` and `wave_math.glsl` | [Water material overlay](water_capture/material_overlay.py) |
| World AO height | `world_ao/world_ao.vert`, `world_ao.frag` and `ao_inputs.glsl` | [World AO CMake](world_ao/CMakeLists.txt) |
| World AO height and Gaussian splice | Same height sources with `NX_WORLD_AO_SPLICE=1`, plus `world_ao/gaussian.vert` and `gaussian.frag` | [World AO overlay](world_ao/overlay.py) |
| Directional shadow depth | `shadow_capture/opaque_shadow.vert` | [Shadow proof CMake](shadow_capture/CMakeLists.txt) |
| Terrain substitution | `terrain.vert` with and without deformation, and the flat tint `terrain_bypass/terrain_color.frag` | [Terrain bypass asset builder](terrain_bypass/build_assets.py) |
| Terminal bloom mask | `terminal_cut/bloom_mask.vert` and `bloom_mask.frag` | [Bloom mask overlay](terminal_cut/bloom_mask_overlay.py) |
| Grass lookup vectors | `terrain_material/lookup_vectors.comp`, `grass_frame.glsl` and `grass_lookup.glsl` | [Grass fixture build](terrain_material/README.md) |

The bloom mask and grass lookup fixtures target Vulkan 1.2. The other listed proofs target Vulkan 1.0.

## Image and pipeline coverage

- The viewer shades river, ocean and waterfall surfaces with procedural waves and outdoor lighting. The separate water field proofs cover height and normal image updates. Feeding those images into viewer materials would require a viewer-side pipeline and resource bindings. [Water surface shader](water_surface.frag) · [Water field proof](water_capture/README.md)
- The viewer uses outdoor irradiance and a directional shadow map. The World AO height and Gaussian shaders have a proof and guarded game-side integration. Viewer integration would add a height attachment, a filter and material sampling. [Outdoor lighting shader](outdoor_lighting.glsl) · [World AO proof](world_ao/README.md)
- The viewer's emissive material blends directly into the scene. The experimental bloom proof covers mask generation. A viewer bloom pipeline would also filter and compose multiple image levels before tonemapping. [Emissive shader](emissive.frag) · [Bloom investigation](terminal_cut/BLOOM.md)
- World and effect coverage also depends on which assets and material inputs the source publishes. The viewer notes track gaps such as fence snow caps and the remaining particle blending and refraction effects. [Viewer coverage](VIEWER.md)
