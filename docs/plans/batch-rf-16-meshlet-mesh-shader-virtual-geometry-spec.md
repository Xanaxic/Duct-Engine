# Batch RF-16 — Meshlet, Mesh Shader, Virtual Geometry Readiness Spec

> Status: active executable spec
> Depends on: RF-15
> Scope: meshlet builder, mesh shader backend, cluster streaming metadata, virtual geometry readiness
> Language: Chinese

## 1. 目标

把 meshlet、mesh shader、cluster streaming metadata 和 virtual geometry readiness 接入 geometry evolution path，作为正式 geometry backend/cook schema，而不是未来重写 renderer。

## 2. 非目标

- 不实现完整 Nanite-like virtualized geometry renderer。
- 不强制所有 backend 支持 mesh shader。
- 不让 meshlet path 污染 traditional vertex/index backend。
- 不把 non-mesh-shader fallback 做成 silent fallback。

## 3. 当前 repo 事实

- RF-07 should define optional meshlet/cluster metadata in mesh schema.
- RF-15 should define GPU-driven backend and indirect resource path.
- `docs/architecture/02-systems/gpu-feature-profile.md` mentions mesh shader/feature tiers; current real implementation may differ and must be rechecked before coding.

## 4. Real entry path

```text
mesh source
  -> mesh cook with meshlet/cluster output
  -> MeshAsset optional meshlet block
  -> mesh shader backend capability negotiation
  -> meshlet/mesh shader geometry backend
  -> FrameGraph/RHI execution
```

Hard invariants:

- Meshlet data belongs to mesh schema/cook output.
- Mesh shader backend is selected by capability negotiation.
- Traditional backend remains clean.
- Unsupported mesh shader backend fails or selects explicit non-mesh-shader backend.

## 5. File targets

- `engine/rendering/render_assets/geometry/**`
- `engine/rendering/geometry_backends/meshlet/**`
- `engine/rendering/geometry_backends/mesh_shader/**`
- `engine/rendering/streaming/**`
- `shaders/meshlet/**`
- mesh cook tool files
- `tests/unit/rendering/meshlet/**`
- `tests/integration/rendering/**`
- relevant architecture docs

## 6. Contracts to define

- `Meshlet`
- `MeshletBounds`
- `ClusterCone`
- `ClusterLod`
- `MeshShaderBackend`
- `MeshletCookSettings`
- `ClusterStreamingMetadata`
- `VirtualGeometryPageId`
- `VirtualGeometryClusterId`
- `VirtualGeometryResidencyState`
- `VirtualGeometryDebugView`

## 7. Implementation order

1. Implement meshlet builder in cook/tool path.
2. Add validation for meshlet bounds, vertex/index ranges, cluster cone data.
3. Extend mesh schema optional blocks and migration/cook output.
4. Add mesh shader backend capability negotiation.
5. Add meshlet/mesh shader geometry backend.
6. Add explicit non-mesh-shader backend policy.
7. Add cluster streaming metadata and virtual geometry placeholders.
8. Add debug views: meshlet bounds, cluster LOD, streaming residency.

## 8. Error handling

Fail visibly for:

- invalid meshlet range/bounds.
- selected mesh shader backend unsupported by GPU/backend.
- missing meshlet block for selected meshlet backend.
- streaming metadata references invalid cluster/page.
- fallback to traditional backend without explicit selection.

## 9. Tests

Cover:

- meshlet builder deterministic output.
- invalid meshlet data rejected.
- mesh shader capability gate.
- non-mesh-shader backend explicit selection.
- virtual geometry metadata validation.
- debug view resource declarations.

Required targets:

```text
duct_test_meshlet
duct_test_mesh_shader
duct_test_geometry
duct_test_cook
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_meshlet
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_geometry
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_cook
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_meshlet$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_cook$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_meshlet$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_cook$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_meshlet$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_mesh_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_meshlet$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_mesh_shader$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Meshlet data is a versioned cook/schema artifact.
- Mesh shader backend is capability-gated and isolated.
- Traditional backend remains valid and separate.
- Virtual geometry placeholders do not force a future rewrite.
- Unsupported fallback is explicit.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If meshlet path requires scene renderer backend-specific draw commands, return to RF-04.
- If mesh shader support is assumed from Vulkan-only feature docs without current repo/backend evidence, stop and revalidate GPU feature profile.
- If virtual geometry metadata uses runtime handles as persistent cluster/page identity, stop and define stable schema ids.
