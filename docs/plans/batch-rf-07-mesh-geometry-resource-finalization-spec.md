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
- Pre-RF-07 current tests include `duct_test_mesh_resource`, `duct_test_ductmesh_load`, `duct_test_gpu_mesh_upload`, `duct_test_gpu_mesh_cache`, and rendering integration tests; these are repo anchors for migration, not RF-07 required target names. Required target names are the §9/§10 names aligned with macro plan §7.0.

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
- `SkeletonAssetId`
- `MeshJointStreamDesc`
- `MeshWeightStreamDesc`
- `BindPoseReference`
- `MorphTargetStreamDesc`
- `DeformerStreamMetadata`
- `PoseStreamOwnership`
- `PreviousCurrentPoseBinding`
- `GeometryCookProfile`
- `GeometryBackendCompatibility`

At minimum, schema must preserve current static mesh rendering and make non-static geometry contract explicit:

- skinned mesh fields: skeleton asset id, joint index/weight streams, bind pose reference and validation.
- morph targets: morph/deformer stream descriptors, `DeformerStreamMetadata`, and validation.
- previous/current pose ownership for motion vectors: schema records whether pose streams are provided by cooked mesh data, animation/skinning provider, or explicit runtime deformer source; RF-13 motion vector/TAA path must not infer this from private provider state.
- compression/quantization: explicit cook profile, not ad hoc runtime interpretation.

Selected runtime backends may still reject skinning/morph execution with setup-time diagnostics, but the mesh/resource/cook schema itself must no longer treat skinned mesh as an undefined placeholder.

## 7. Implementation order

1. Inventory current `.ductmesh` format and import path.
2. Define versioned geometry schema.
3. Add loader validation and migration/cook conversion from current mesh.
4. Update importer to emit current schema.
5. Update GPU upload to consume explicit streams/index layout.
6. Update forward pipeline bridge to validate geometry backend support.
7. Add cook validation for skeleton id, joint stream ranges, weight normalization, bind-pose consistency, deformer metadata, previous/current pose binding and morph stream compatibility.
8. Remove public fixed `StaticPbr` stride assumptions from final contracts.
9. Update tests and docs.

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
- skinned mesh schema validates skeleton/joint/weight/bind-pose/morph data.
- deformer stream metadata and previous/current pose ownership are validated for motion-vector readiness.
- selected backend unsupported skinning/morph execution fails with explicit diagnostics.
- GPU mesh cache no longer defines schema/residency policy.

Required targets:

```text
duct_test_mesh
duct_test_geometry
duct_test_gpu_upload
duct_test_geometry_golden
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_mesh
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_geometry
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_gpu_upload
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_mesh$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_mesh$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_geometry$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_gpu_upload$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_geometry_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_geometry_golden$"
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
- Skinned mesh is not a placeholder: skeleton, joint, weight, bind-pose and morph data have schema and cook validation.
- Previous/current pose ownership and deformer stream metadata are explicit so RF-13 motion-vector/TAA work does not need to reopen the mesh schema.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If mesh GPU residency key/resident bytes/retirement semantics remain defined in `GpuMeshCache`, stop and split with RF-10.
- If importer output uses path hash or filename as persistent identity, stop and repair asset identity/cook contract.
- If RF-07 needs backend-specific draw commands from scene extraction, return to RF-04.
