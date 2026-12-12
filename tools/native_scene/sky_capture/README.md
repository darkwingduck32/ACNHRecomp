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

The SkyScatter phase-zero update writes the atmosphere, tilt, tint and height at `main+0x155bb08` through `main+0x155bbe8`. SceneEnvMgr writes the sky direction at `main+0x153e134` through `main+0x153e144`. The direct reader publishes the atmosphere and sky direction. A live memory check matched these fields and the display inputs against the reflected common buffer byte for byte. The dedicated SkyScatter buffer also carries `mFbSize`, whose shipped value is `256 × 128`.

## ParkVR display

Load `Model/ParkVR.Nin_NX_NVN.zs`, model `park_vr`, shape `SkyDaytime__ParkVR_m`, and the selected `Park_UBER_All` shader variant. The stock main view uses vertex `fce7966c1f0b7193` and fragment `d579b8327391ea0a`. Preserve the evaluated shape transform, camera and material SRT. Resolve the material fields used by fragment `c6` rows 1–2, 9–11 and 13, and capture the live `Env` values at fragment `c5[5].xyz` and `c5[23].xyz`. Capture the live blend and lighting values used by shared rows 7, 20–24 alongside the confirmed scatter tint and horizon inputs.

| Stock sampler slot | Source |
| --- | --- |
| 0 | `cTexAlbedo`, a 128 × 128 BC4 binding consistent with `m_ParkVR_ex2` |
| 5 | `cTexExpand0`, `m_ParkVR_ex0` at 1024 × 1024 |
| 6 | `cTexExpand1`, a 128 × 128 BC1 sRGB binding consistent with `m_ParkVR_ex3` |
| 7 | `cTexExpand2`, `m_ParkVR_ex1` at 512 × 512 |
| 8 | `cTexExpand3`, the generated 256 × 128 RGBA16F SkyScatter lookup from `60b7cd93143ff7f7` |
| 10 | `cGSysCubeEnvMap`, a 512 × 256 RGBA16F projection of the outdoor environment probe sampled at mip 3 |

Compare runtime texture identities and sampler states against a stock day and evening frame. The stock probe projection uses pixel shader `b4c0a7b8f91a99dc`, then `932dcd22d8d82ad3` adds the directional lighting lobe before mip generation. Capture the typed state that drives this probe and reproduce its composition before comparing ParkVR display colors in motion.

## Clouds and stars

CloudVR uses `Model/CloudVR.Nin_NX_NVN.zs`, model `cloud_vr` or `cloudSummer_vr`, and shape `cloud_vr__ParkVR_m`. Preserve its evaluated shape transform and both UV streams. Stock main view uses vertex `0f62b0e3657eeab0` and fragment `7d6cc12c1cda411a` with alpha blending. Capture the active weather variant, UV animation, material parameters and stock texture substitutions for `m_cloud_indirect`, `m_cloud_seed`, `m_Cumulonimbus_seed` and `VRCloudCommon`. The fragment shader also reads common rows 10, 20–23, 72, 75 and 77 for lighting and opacity. The environment probe uses its own CloudVR vertex variant `defb2a20eda77287`.

StarDrawer uses `Park_Proc.sharcb/DrawStar/v000`, vertex `cabdc233d975169b` and fragment `762da1d03b674597`. The stock path draws 240 alpha-blended points with a 15 × 15 mask. Capture the authored point positions and per-point size and phase, the evaluated model and camera transforms, the common visibility values at `c3[20].x` and `c3[78].x`, and the star color and time values at `c4[1]`. The phase and time drive the point-size variation. Compare the moving horizon, cloud silhouettes and star motion against the stock night route after those states feed the native passes.
