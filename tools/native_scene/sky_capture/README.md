# Outdoor sky reference inputs

## Evaluated scene state

The 3.0.3 scene root is the first outdoor scene returned by `native_grass::outdoor_scene`. Read it at the outdoor frame seal. The environment and sky updates fill the fields before the shared uniform packer at `main+0x152d700` copies them. SkyScatter reads this block as fragment `c3`. ParkVR reads it as vertex `c6` and fragment `c7`.

| Scene offset | Block offset | Value |
| --- | --- | --- |
| `0x2e8` | `0x60` | Virtual camera altitude, Rayleigh strength, Mie strength, and earth color intensity |
| `0x2f8` | `0x70` | Sky lookup tilt in radians |
| `0x300` | `0x80` | RGB scatter tint, `mSunColor` multiplied by `mSunIntensity` |
| `0x318` | `0xa0` | Evaluated sky sun direction, copied with its original sign and length |
| `0x3d0` | `0x184` | `mSunHorizonOffset` |

The SkyScatter phase-zero update writes the atmosphere, tilt, tint and height at `main+0x155bb08` through `main+0x155bbe8`. SceneEnvMgr writes the sky direction at `main+0x153e134` through `main+0x153e144`. A live memory check matched these fields against the reflected common buffer byte for byte. The dedicated SkyScatter buffer carries `mFbSize`, whose shipped value is `256 × 128`.

`outdoor_sky_environment.h` follows the first environment bank at `**(module+0x4ab2200) → +0x58 → +0xe88`. It reads the values used by the shared packer at `main+0x152e878..0x152eeb8`. Day and night samples were matched against ParkVR draws in `private/door-window-motion/uniform-direct-day` and `uniform-direct-night`.

| Direct source | ParkVR shader input |
| --- | --- |
| Scene `0x2fc` | Common row 7 y, environment-probe weight |
| Scene `0x38c..0x398` | Env row 5, directional light color in `xyzw` order `0x390, 0x394, 0x398, 0x38c` |
| Scene `0x39c..0x3a4` | Common row 20 xyz, night transition and probe lobe controls |
| Scene `0x3a8..0x3b4` | Common row 21, directional lobe tint and Rayleigh coefficient |
| Scene `0x3b8` | Common row 22 x, directional Mie coefficient |
| Scene `0x3bc..0x3c8` | Common row 23, visibility and exposure controls |
| Scene `0x3cc..0x3d8` | Common row 24, horizon and atmosphere controls |
| Environment bank `0x2674..0x267c` | Env row 23 xyz, directional light |

The typed `ParkSkyAtmosphere` frame section contains authored values only. The native renderer generates its own SkyScatter atlas, storing RGB at half precision before linear filtering. The stock SkyScatter sampler uses U/V repeat and one mip. The Vulkan background pass reconstructs the perspective ray, re-centers a 600-unit sphere on the camera for wide orbit, and applies the stock lookup tilt, horizon offset, spherical UV and optical terms. Re-centering preserves camera rotation while keeping the sky behind scene geometry. The pass precedes opaque depth writes. Missing state preserves the existing clear, including indoor frames, and orthographic views omit the perspective background.

## ParkVR display

`Model/ParkVR.Nin_NX_NVN.zs` contains model `park_vr`, shape `SkyDaytime__ParkVR_m`, and material `ParkVR_m`. The 460-vertex dome has a nominal radius of 2000 and stock evaluated scale 0.3. The stock main view uses `Park_UBER_All/park_uber_vr/v00016`, vertex `fce7966c1f0b7193` and fragment `d579b8327391ea0a`. The native background implements its additive directional lobe and daylight scattering, including the authored night transition on the scattering contribution.

| Stock sampler slot | Source |
| --- | --- |
| 0 | `cTexAlbedo`, `m_ParkVR_ex2` at 128 × 128, BC4 with red replication |
| 5 | `cTexExpand0`, `m_ParkVR_ex0` at 1024 × 1024 |
| 6 | `cTexExpand1`, `m_ParkVR_ex3` at 128 × 128, BC1 sRGB |
| 7 | `cTexExpand2`, `m_ParkVR_ex1` at 512 × 512, BC7 sRGB |
| 8 | `cTexExpand3`, the generated 256 × 128 RGBA16F SkyScatter lookup from `60b7cd93143ff7f7` |
| 10 | `cGSysCubeEnvMap`, a 512 × 256 RGBA16F projection of the outdoor environment probe sampled at mip 3 |

The night material requires evaluated `c6` rows 1–2, 9–11 and 13 as well as the first four textures above. Stock material controls vary between day and night. The archive includes the authored `park_vr` and looping `park_vr_auto` material animations. The native background still needs these evaluated controls and textures, so the sky can be dark at full night. The environment probe remains separate. Stock pixel shader `b4c0a7b8f91a99dc` projects the probe, then `932dcd22d8d82ad3` adds the directional lobe before mip generation. The inspected day and night draws both give probe composition a zero weight. The visible background can diverge from stock when that weight is nonzero. Clouds, stars, the moon, and final stock postprocessing remain separate passes.

## Clouds and stars

CloudVR uses `Model/CloudVR.Nin_NX_NVN.zs`, model `cloud_vr` or `cloudSummer_vr`, and shape `cloud_vr__ParkVR_m`. Preserve its evaluated shape transform and both UV streams. Stock main view uses vertex `0f62b0e3657eeab0` and fragment `7d6cc12c1cda411a` with alpha blending. Capture the active weather variant, UV animation, material parameters and stock texture substitutions for `m_cloud_indirect`, `m_cloud_seed`, `m_Cumulonimbus_seed` and `VRCloudCommon`. The fragment shader also reads common rows 10, 20–23, 72, 75 and 77 for lighting and opacity. The environment probe uses its own CloudVR vertex variant `defb2a20eda77287`.

StarDrawer uses `Park_Proc.sharcb/DrawStar/v000`, vertex `cabdc233d975169b` and fragment `762da1d03b674597`. The stock path draws 240 alpha-blended points with a 15 × 15 mask. Capture the authored point positions and per-point size and phase, the evaluated model and camera transforms, the common visibility values at `c3[20].x` and `c3[78].x`, and the star color and time values at `c4[1]`. The phase and time drive the point-size variation. Compare the moving horizon, cloud silhouettes and star motion against the stock night route after those states feed the native passes.
