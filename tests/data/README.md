# External Test Assets

Default configure and test runs do not download external assets.

To fetch the optional Khronos glTF sample assets:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_fetch_gltf_samples
```

Assets are downloaded to `${CMAKE_BINARY_DIR}/test_data/gltf_samples/` and are not committed to the repository. Tests that use these assets must skip cleanly when the directory is absent.
Manifest entries are pinned to an upstream commit and verified with SHA-256 when a hash is provided.
