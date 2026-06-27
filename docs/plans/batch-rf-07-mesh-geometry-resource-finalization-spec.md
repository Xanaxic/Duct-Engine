# Batch RF-07 — Mesh and Geometry Resource Finalization Spec

> Status: active executable spec
> Depends on: RF-06
> Scope: versioned mesh asset/schema, LOD, stream layout, meshlet-ready geometry contract
> Language: Chinese

## 1. 目标

把当前 `StaticPbr`-style mesh resource 升级为版本化 geometry asset contract，支持 vertex stream layout、index layout、submesh metadata、LOD group、bounds、optional meshlet/cluster metadata 和 explicit geometry backend compatibility。RF-07 定义 CPU/cooked geometry schema；GPU residency container 和 retirement 由 RF-10 接管。

## 2. 非目标

- 不实现 GPU-driven rendering；RF-15 负责 indirect/culling/HZB。
- 不实现 mesh shader backend；RF-16 负责 meshlet/mesh shader/virtual geometry readiness。
- 不把 `scene_renderer::GpuMeshCache` 升级成最终 residency owner。
- 不在 runtime 双读旧 mesh schema；旧 schema 通过 migration/cook 工具升级。

## 3. 当前 repo 事实

- `engine/resource/resource_types/mesh_resource.*` currently defines current mesh resource shape.
- `engine/rendering/gpu_upload/mesh_upload.*` uploads current mesh data.
- `engine/rendering/scene_renderer/gpu_mesh_cache.*` owns current GPU mesh cache behavior.
- `tools/asset_importer/**` imports mesh data.
- Current tests include `duct_test_mesh_resource`, `duct_test_ductmesh_load`, `duct_test_gpu_mesh_upload`, `duct_test_gpu_mesh_cache`, and rendering integration tests.

## 4. Real entry path

```text
source mesh / imported glTF mesh
  -> mesh migration/cook tool
  -> versioned MeshAsset / MeshResource
  -> geometry backend compatibility validation
  -> GPU upload/residency owner consumes validated streams
  -> RenderItemBatch references geometry ranges
```

Hard invariants:

- Mesh resource schema is versioned before it becomes long-term project/cook artifact.
- Vertex streams and index data are explicitly described; no hidden fixed stride contract.
- LOD/cluster/meshlet metadata can be absent, but absence is explicit.
- GPU residency key/resident bytes/retirement policy is not defined by scene renderer after this batch.

## 5. File targets

- `engine/resource/resource_types/mesh_resource.h`
- `engine/resource/resource_types/mesh_resource.cpp`
- `engine/rendering/render_assets/geometry/**`
- `engine/rendering/gpu_upload/mesh_upload.*`
- `engine/rendering/scene_renderer/gpu_mesh_cache.*`
- `engine/rendering/scene_renderer/**`
- `engine/rendering/pipelines/forward/**`
- `tools/asset_importer/**`
- mesh migration/cook tool files under existing tool ownership
- `tests/unit/resource/**`
- `tests/unit/rendering/geometry/**` or current `tests/unit/rendering/**`
- `tests/integration/tools/**`
- `tests/integration/rendering/**`
- relevant architecture docs

## 6. Data contract

Define:

- `MeshSchemaVersion`
- `MeshAsset`
- `MeshVertexStreamDesc`
- `MeshVertexAttributeDesc`
- `MeshIndexDesc`
- `MeshSubmeshDesc`
- `MeshLodGroup`
- `MeshBounds`
- `MeshClusterData`
- `MeshletData` optional block
- `GeometryCookProfile`
- `GeometryBackendCompatibility`

At minimum, schema must preserve current static mesh rendering and make unsupported features explicit:

- skinned mesh fields: either defined as planned/unsupported in schema or rejected with clear diagnostics.
- morph targets: explicit absent/unsupported state.
- compression/quantization: explicit cook profile, not ad hoc runtime interpretation.

## 7. Implementation order

1. Inventory current `.ductmesh` format and import path.
2. Define versioned geometry schema.
3. Add loader validation and migration/cook conversion from current mesh.
4. Update importer to emit current schema.
5. Update GPU upload to consume explicit streams/index layout.
6. Update forward pipeline bridge to validate geometry backend support.
7. Remove public fixed `StaticPbr` stride assumptions from final contracts.
8. Update tests and docs.

## 8. Error handling

Fail visibly for:

- unsupported schema version
- invalid vertex stream layout
- missing required attribute for selected geometry backend
- index buffer out of range
- invalid LOD/submesh bounds
- unsupported skinning/morph/meshlet block for selected backend

No fallback to a guessed vertex format.

## 9. Tests

Cover:

- current mesh schema round-trip.
- old mesh migration output.
- invalid stream/attribute/index rejects.
- forward traditional geometry backend accepts required stream set.
- unsupported meshlet/skinned data is explicit.
- GPU mesh cache no longer defines schema/residency policy.

Suggested targets:

```text
duct_test_mesh_resource
duct_test_ductmesh_load
duct_test_geometry
duct_test_gpu_mesh_upload
duct_test_gpu_mesh_cache
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_mesh_resource
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_ductmesh_load
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_mesh_upload
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_mesh_cache
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "duct_test_(mesh_resource|ductmesh_load|geometry|gpu_mesh_upload|gpu_mesh_cache)"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "duct_test_(gpu_mesh_upload|scene_renderer|gpu_real_model_e2e)"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Mesh schema is versioned and validates stream/index/submesh/LOD data.
- Current real-content rendering still works through migrated/cooked schema.
- Fixed PBR vertex stride is no longer a public long-term contract.
- Geometry backend compatibility is explicit.
- Scene renderer no longer owns geometry schema/residency policy.

## 12. Stop conditions

- If mesh GPU residency key/resident bytes/retirement semantics remain defined in `GpuMeshCache`, stop and split with RF-10.
- If importer output uses path hash or filename as persistent identity, stop and repair asset identity/cook contract.
- If RF-07 needs backend-specific draw commands from scene extraction, return to RF-04.

