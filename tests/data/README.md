# External Test Assets

Default configure and test runs do not download external assets.

To fetch the optional Khronos glTF sample assets:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
```

Assets are downloaded to `${CMAKE_BINARY_DIR}/test_data/gltf_samples/` and are not committed to the repository. Tests that use these assets must skip cleanly when the directory is absent.
Manifest entries are pinned to an upstream commit and verified with SHA-256 when a hash is provided.

## Consumers

`duct_test_gpu_real_model_e2e` (`tests/integration/rendering/`) is the first real-content
rendering test: it imports `DamagedHelmet.glb` in-process through `duct_asset_importer_core`,
round-trips it as `.ductmesh` via `ResourceRegistry`, uploads to a real Vulkan GPU, verifies
`SceneRenderer` draw commands and frame metrics, then presents the model to the swapchain. It
requires both a GPU (`-DDUCT_ENABLE_GPU_TESTS=ON`) and the fetched assets, and skips cleanly when
either is missing.

```powershell
# One-time: configure with GPU tests + asset fetch, then download the samples
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_test_gpu_real_model_e2e
.\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure -R duct_test_gpu_real_model_e2e
```

For manual visual inspection, run the executable directly and keep the window open:

```powershell
$env:DUCT_REAL_MODEL_HOLD_MS='15000'
.\build\debug-msvc-ninja-gpu\tests\integration\rendering\duct_test_gpu_real_model_e2e.exe
Remove-Item Env:DUCT_REAL_MODEL_HOLD_MS
```

The test currently validates geometry and presentation only. The Helmet renders with fallback
material data; full glTF material/texture import e2e assertions are a later phase.

The default runtime config (`config/engine.toml`) uses `rendering.mode = "scene"` and therefore
requires a valid `/engine` resource root. Clear/triangle/textured-quad bring-up paths now live in
labs/tests/backend smoke coverage, not the production Application mode table.
