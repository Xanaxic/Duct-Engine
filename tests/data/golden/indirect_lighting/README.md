# Global-only Forward renderer reference

These are historical renderer outputs, not current shaders loaded into an older binding ABI.

- Source: `36121686c920dad6852b1f85a55c1cfe5ef7e9af` (2026-10-21), before R3b.
- Renderer, resource fixtures and the complete shader package root all come from that revision.
- `record_baseline.patch` changes only the recording test harness. It selects the existing
  `ForwardLocalReflections::PrepareLocal(.5F)` scene and captures `IndirectLightingView::Normal`.
  No local probes are added. Two captures must be byte-identical before writing the reference.
- Files are exactly 128 x 128 x 4 = 65,536 bytes, tightly packed RGBA8 in viewport readback row order.
  Vulkan and D3D12 have separate references; alpha is retained, unlike the diagnostic PPM files.
- Recorded 2026-10-26 on Windows, NVIDIA GeForce RTX 5060 Ti, driver `32.0.16.1656`.
  MSVC 14.43.34808, CMake 4.3.2, shared pinned Debug dependencies.
  Vulkan used Required synchronization validation; D3D12 used Required debug-layer/GBV validation.
  Both native recording tests passed, including repeat stability.

## Reproduce from the historical revision

1. Export that exact commit into an isolated, disposable source directory and apply
   `git apply --unidiff-zero record_baseline.patch` (the patch omits unchanged context lines).
   Its absolute output directory is the original evidence location;
   change only that destination when using a different checkout location.
2. Configure its `debug-msvc-vcpkg-ninja-gpu` preset. Point `VCPKG_INSTALLED_DIR` to the workspace's
   existing shared Debug dependencies and `CMAKE_TOOLCHAIN_FILE` to its pinned vcpkg toolchain;
   do not install a second dependency tree. Use the workspace's MSVC wrapper and watchdog.
3. Build `duct_test_forward_transparency` and `duct_test_d3d12_forward_pipeline` in the isolated
   checkout. Run each with `--gtest_filter=ForwardLocalReflections.RecordGlobalOnlyBaseline`.
4. Preserve the resulting Vulkan/D3D12 raw files under their source-revision filenames. Changing
   a reference requires that old-renderer reproduction, not recording the current implementation.

The current `GlobalOnlyMatchesVersionedRendererBaseline` test always reads the checked-in reference
and compares the complete RGBA8 image exactly. There is no old-shader-root environment variable or
Skip branch. Its second current capture separately protects repeat stability. Evidence applies to
this fixture, backend and recorded runner; it does not establish a cross-vendor floating-point ABI.
