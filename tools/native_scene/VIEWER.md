# Standalone native Vulkan viewer

The Windows viewer presents typed scene frames from a matching asset catalog. The game source supplies camera matrices, transforms, and material inputs. The viewer owns Vulkan submission and presentation.

## Build on Windows

Use Visual Studio, CMake, Vulkan headers, and `glslang` or `glslangValidator`. Set `VULKAN_SDK` or supply the locations with `NATIVE_SCENE_VULKAN_INCLUDE` and `NATIVE_SCENE_GLSLANG`.

```powershell
$build = 'private/native-viewer-build'
cmake -S tools/native_scene -B $build -G 'Visual Studio 17 2022' -A x64 -DNATIVE_SCENE_BUILD_VIEWER=ON -DNATIVE_SCENE_BUILD_TESTS=ON
cmake --build $build --config Release --parallel 4
ctest --test-dir $build -C Release --output-on-failure
python tools/native_scene/test_renderer.py "$build/Release/native_scene_renderer.exe"
```

Run `native_scene_viewer.exe <catalog.nxs> --follow <channel>` with a compatible typed scene publisher, or use `--stream <frames.nxf>` to review recorded scene data. Live play uses one view per received 30 Hz game frame. `--camera-trace <file>` records the camera matrix of each submitted live frame.

**Shelved experiment.** Frame interpolation is on hold. The desktop trial reached 72 camera updates per second with about 37 ms of camera buffering. The live trial recorded 35 late game frames. Keep the original 30 Hz game camera path for play and retain those results for any future revisit.
