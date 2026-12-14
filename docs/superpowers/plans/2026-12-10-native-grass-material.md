# Native ground color lookup

The direct terrain feed resolves `FldUnit` / `Base_0` geometry before command recording. Its typed outdoor scene also provides the two world projection rows and the seasonal atlas coordinate. The local material supplies the two texture transforms, the repeat-addressed Mix atlas and the clamp-addressed sRGB Gradation atlas.

1. Preserve both atlases in the resident asset table and add a native Base_0 material that computes projected UVs after FieldWave and before Drum. Sample the two Mix channels and season-dependent gradient on the host Vulkan pipeline.
2. Keep the camera, season and projection in the same owned frame. Validate both texture roles and the finite parameter payload before rendering. Independent stock values serve as a source check, while the live renderer takes its inputs directly from the outdoor scene and local asset files.
3. Verify a prepared frame with GPU validation against the standalone snapshot and the existing seven base-level lookup samples. Keep the flat terrain path available. The neutral preview uses the authored base-level lookup. Stock normals, edge shading, anisotropic mip selection and lighting are outside this pass.
