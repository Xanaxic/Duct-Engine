# Phase 2 Batch 8 -- Mesh Asset Importer Backend + .ductmesh Load v0 Plan

> Created: 2026-05-04
> Revised: 2026-05-04
> Pre-implementation baseline: Phase 2 Batch 6 complete. CTest registers 93 total, 89 enabled by default, 4 GPU/window integration tests disabled by default.
> Current verification after Batch 8: CTest registers 101 total, 96 enabled by default, 5 GPU/window integration tests disabled by default.
> Goal: establish a real offline mesh importer using Assimp as the first backend, keep runtime loading on an engine-owned `.ductmesh` payload, and prove `source asset -> internal mesh blob -> ResourceRegistry::Load<MeshResource>()`.

---

## 0. Decision

Use **Assimp now**, but keep it behind an importer backend boundary.

This avoids two bad outcomes:

- no hand-written OBJ parser that will be thrown away
- no `cgltf`-specific importer architecture that later needs to be replaced by Assimp

Corrected pipeline:

```
.gltf / .glb source asset
  -> duct_asset_importer (offline CLI)
      -> Assimp backend
      -> engine normalized MeshResource
  -> .ductmesh v0 engine-owned mesh payload
  -> VFS::ReadBinary(path)
  -> MeshResource::LoadFromBytes(bytes)
  -> ResourceRegistry::Load<MeshResource>(path)
  -> ResolveRef / GPU upload / Scene Renderer can consume it
```

Key decisions:

| Decision | Choice | Reason |
|---|---|---|
| First importer backend | Assimp | Broad mesh import surface now; no later cgltf-to-Assimp rewrite |
| First whitelisted source formats | `.gltf`, `.glb` | Modern, common, easier to test deterministically |
| Later source formats | `.fbx`, `.obj`, others | Enabled only after explicit tests and policy decisions |
| Runtime format | `.ductmesh` v0 | Engine-owned mesh payload; runtime never parses source formats |
| Long-term runtime container | `.ductbundle` | `.ductmesh` is a transitional payload/debug file and later bundle input |

Assimp is allowed **only in offline tooling**. It must not leak into `engine/resource`, runtime, Scene Renderer, GPU upload, or application code.

---

## 0.1 Review Hardening Rounds

| Round | Focus | Findings | Revisions Applied |
|---|---|---|---|
| R1 | Architecture boundary | A direct `cgltf` plan would create replacement risk if Assimp is likely anyway; the importer API also had an `allowExperimentalFormats` flag that contradicted the strict v0 whitelist. | Chose Assimp as the first backend, kept it behind backend-neutral `ImportMesh()`, and removed experimental-format support from v0. |
| R2 | Execution and tests | The repo root currently has no tools entry; importer targets must be registered before tests. `.glb` was listed in scope but had a possible defer note. | Required root `add_subdirectory(tools/asset_importer)` outside the test gate, required `.glb` coverage if it stays in scope, and added parent CMake registration checks. |
| R3 | Long-term debt | Ignoring glTF/Assimp node transforms would silently import many real assets incorrectly. Relying on Assimp pre-transform postprocess can also hide unsupported bones/animations before validation. | Required explicit Assimp node traversal and static transform baking after validation, clarified no hierarchy preservation, and locked material-slot mapping/extension whitelist behavior. |
| R4 | Error policy and dirty assets | Material-slot handling was too strict for scenes with no material table, and transformed normals/tangents should not reject otherwise usable static meshes. | Added default material-slot fallback, changed invalid transformed normal/tangent data to documented defaults with warnings, and froze importer error-code mapping. |
| R5 | CI and dependency blast radius | Tool integration tests use `integration;tools`, while current CI runs only `unit`; adding Assimp also increases vcpkg install/build cost for all presets. | Added a unit-level importer core full-chain test, kept CLI/file tests as integration, and made Assimp dependency cost an explicit Batch 8 decision point. |

---

## 1. Why This Is Better Than cgltf-only

The user concern is valid: if Batch 8 directly hardcodes `cgltf` as the importer architecture, later adding Assimp can become a replacement project.

The better architecture is:

```
Importer CLI
  -> source-format backend (Assimp v0)
  -> common mesh normalization rules
  -> MeshResource
  -> WriteMeshToBytes()
```

In this design:

- switching or adding import libraries does not affect runtime
- `.ductmesh` stays stable
- tests target the normalized output contract
- future FBX/OBJ support is an importer-backend expansion, not an engine-format rewrite

`cgltf` can still be useful later as a dedicated fast glTF backend, but it is not required for Batch 8.

---

## 2. Scope

### In Scope

- Add `assimp` to `vcpkg.json`.
- Implement `.ductmesh` v0 read/write in `MeshResource`.
- Add `WriteMeshToBytes(const MeshResource&)`.
- Implement `MeshResource::LoadFromBytes()` for `.ductmesh`.
- Implement `duct_asset_importer` with an Assimp mesh backend.
- Accept `.gltf` and `.glb` as the only supported source extensions in Batch 8.
- Convert imported meshes to one `MeshResource`.
- Add focused tests for `.ductmesh` roundtrip and Assimp-backed import flow.
- Update include-boundary rules and architecture docs.

### Out of Scope

- No hand-written OBJ parser.
- No broad Assimp format whitelist in Batch 8.
- No FBX enablement yet, even though Assimp can parse it.
- No material/texture resource generation.
- No `.ductbundle`.
- No dependency table or asset database.
- No mesh optimization, vertex deduplication, cache optimization, meshlets, quantization, or LOD.
- No normal/tangent generation beyond using imported data when present.
- No skinning, joints, weights, morph targets, animations, or node hierarchy import.
- No axis conversion, unit scaling, winding flip, UV flip, or handedness conversion.
- No editor Asset Browser UI.
- No hot reload/file watcher.

---

## 3. Architecture Boundary

### 3.1 Runtime Must Stay Importer-Free

Runtime modules may load `.ductmesh`, but must not include or link:

- Assimp
- `tools/asset_importer/**`
- importer backend headers

Allowed runtime path:

```
engine/resource/resource_types/mesh_resource.cpp
  owns .ductmesh read/write
```

Forbidden runtime path:

```
engine/resource/**
  -> Assimp / tools/asset_importer
```

### 3.2 Importer Is Offline Tooling

The importer lives under:

```
tools/asset_importer/
  CMakeLists.txt
  main.cpp
  mesh_import.h
  mesh_import.cpp
  assimp_mesh_import.h
  assimp_mesh_import.cpp
```

Target split:

```
duct_asset_importer_core   STATIC
duct_asset_importer        executable
```

`duct_asset_importer_core` exists so tests can link importer logic without spawning the CLI.

Public importer headers (`mesh_import.h`, `assimp_mesh_import.h`) must not include Assimp headers or expose Assimp types. Assimp headers belong only in `assimp_mesh_import.cpp` and importer tests that explicitly validate backend behavior.

Allowed links:

- `duct_core`
- `duct_resource`
- `assimp::assimp`

Forbidden links:

- `duct_rhi`
- `duct_gpu_bridge`
- `duct_gpu_upload`
- `duct_ecs`
- `duct_scene`
- `duct_application`
- SDL/Vulkan/platform targets

---

## 4. Dependency Integration

Update:

```
vcpkg.json
```

Add:

```json
"assimp"
```

CMake:

```cmake
find_package(assimp CONFIG REQUIRED)

target_link_libraries(duct_asset_importer_core PUBLIC
    duct_core
    duct_resource
    assimp::assimp
)
```

Implementation must verify the exact exported CMake target name during configure. The vcpkg port is expected to provide `assimp::assimp`, but the plan should not hide a configure failure behind custom include hacks.

Do not enable Assimp optional `draco` feature in Batch 8.

Dependency cost decision:

- Assimp is a mandatory Batch 8 dependency, so all vcpkg manifest presets will install/build it after this batch.
- This is intentional because the importer becomes part of the Phase 2 asset pipeline, not an optional local experiment.
- If this cost is unacceptable for CI or local iteration, stop before implementation and split a separate build-feature design. Do not half-add Assimp behind a CMake option while leaving manifest behavior ambiguous.

---

## 5. `.ductmesh` v0 Format

Keep `.ductmesh` as the engine-owned mesh payload.

### 5.1 Layout

```
Header (32 bytes)
  magic        "DMSH" bytes: 44 4D 53 48
  version      uint32 LE, v0 = 1
  flags        uint32 LE, must be 0
  vertexCount  uint32 LE, > 0
  indexCount   uint32 LE, > 0, multiple of 3
  subMeshCount uint32 LE
  reserved     8 bytes, must be zero

Vertex Data
  vertexCount * 48 bytes
  StaticMeshVertex:
    float3 position
    float3 normal
    float2 texCoord0
    float4 tangent

Index Data
  indexCount * uint32 LE

SubMesh Data
  subMeshCount * 12 bytes:
    uint32 indexOffset
    uint32 indexCount
    uint32 materialSlot

AABB
  float3 min
  float3 max
```

Total size:

```
56 + vertexCount * 48 + indexCount * 4 + subMeshCount * 12
```

### 5.2 Validation

`LoadFromBytes()` and `WriteMeshToBytes()` must reject:

- bad magic
- unsupported version
- non-zero flags
- non-zero reserved bytes
- zero vertices
- zero indices
- non-triangle index count
- size mismatch
- index out of bounds
- non-finite vertex fields
- invalid AABB
- AABB that does not contain all positions
- submesh overlap, gap, out-of-range, zero count, non-triangle-aligned range

Implementation rules:

- Do not parse headers with packed structs or unaligned `reinterpret_cast`.
- Use explicit LE helpers for integer/float fields.
- Keep `StaticMeshVertex` layout locked with `sizeof`, `std::is_standard_layout`, `std::is_trivially_copyable`, and `offsetof` static asserts.
- v0 may `static_assert(std::endian::native == std::endian::little)` because the project targets PC Windows/Linux.

---

## 6. Importer API

Files:

```
tools/asset_importer/mesh_import.h
tools/asset_importer/mesh_import.cpp
tools/asset_importer/assimp_mesh_import.h
tools/asset_importer/assimp_mesh_import.cpp
```

Public API:

```cpp
namespace duct::asset_importer {

enum class MeshImportBackend {
    Assimp,
};

struct MeshImportOptions {
    MeshImportBackend backend = MeshImportBackend::Assimp;
};

struct MeshImportResult {
    duct::resource::MeshResource mesh;
    std::uint32_t sourceMeshCount = 0;
    std::uint32_t subMeshCount = 0;
    std::uint32_t materialSlotCount = 0;
    std::uint32_t warningCount = 0;
};

[[nodiscard]] auto ImportMesh(const std::filesystem::path& path,
                              const MeshImportOptions& options = {})
    -> duct::Result<MeshImportResult>;

} // namespace duct::asset_importer
```

`ImportMesh()` is the stable tool-level API. Assimp-specific details stay behind `assimp_mesh_import.cpp`.

---

## 7. Assimp Backend v0

### 7.1 Source Format Policy

Batch 8 uses Assimp but whitelists only:

- `.gltf`
- `.glb`

Rationale:

- Assimp becomes the long-lived backend early.
- Test surface stays small.
- Future `.fbx` / `.obj` support becomes a whitelist and test expansion, not a rewrite.

Extension checks must normalize case before comparison, so `.GLTF` and `.GlTf` follow the same policy as `.gltf`.

If someone passes `.fbx`, `.obj`, `.dae`, or another Assimp-supported extension in Batch 8, the importer must reject it before Assimp dispatch with `InvalidPath`. Do not add experimental-format bypass flags in v0; broad format enablement belongs to later whitelist-and-test batches.

### 7.2 Assimp Load Flags

Use a conservative import configuration:

```cpp
aiProcess_Triangulate |
aiProcess_ValidateDataStructure |
aiProcess_SortByPType
```

Do not use these in Batch 8:

- `aiProcess_ConvertToLeftHanded`
- `aiProcess_FlipWindingOrder`
- `aiProcess_FlipUVs`
- `aiProcess_GenNormals`
- `aiProcess_CalcTangentSpace`
- `aiProcess_JoinIdenticalVertices`
- `aiProcess_PreTransformVertices`
- mesh optimization/cache flags

Reason:

- v0 should not silently change handedness, winding, UV convention, or generate authoring data.
- Static node transforms are baked by Duct importer code after unsupported-feature validation, not by an Assimp postprocess that may hide source data.
- Missing normals/tangents are allowed and filled with defaults.
- Optimization/cooking belongs to later Cook batches.

### 7.3 Mesh Conversion

Import the source file as one static mesh asset.

Algorithm:

1. Load `aiScene` with Assimp.
2. Require scene is non-null, `scene->mRootNode` is non-null, and scene has at least one `aiMesh`.
3. Reject animations, skeletal bones, and morph targets:
   - `scene->mNumAnimations > 0`
   - `mesh->HasBones()`
   - `mesh->mNumAnimMeshes > 0`
4. Traverse `scene->mRootNode` depth-first with accumulated parent transform.
5. For each node mesh reference, emit one submesh instance.
6. Apply the accumulated static node transform to positions.
7. Apply the inverse-transpose 3x3 normal matrix to normals and tangents when the normal matrix is invertible.
8. Normalize transformed normals and tangents when valid; if transform or source data makes them invalid, use documented defaults and increment `warningCount`.
9. Append all vertices to one `std::vector<StaticMeshVertex>`.
10. Append all face indices to one `std::vector<uint32_t>`, offset by current vertex base.
11. Require every face has exactly 3 indices after `aiProcess_Triangulate`.
12. Reject meshes whose `mPrimitiveTypes` include point/line primitives after postprocess.
13. Validate vertex/index totals fit `uint32_t`.
14. Compute one AABB over all transformed positions.
15. Construct `MeshResource(vertices, indices, subMeshes, aabb)`.

This intentionally does **not** preserve node hierarchy in Batch 8. Duct importer code flattens static mesh node instances into one `MeshResource` by baking node transforms into vertex data. If preserving hierarchy, per-node asset identity, instancing, or prefab/scene import becomes necessary, stop and split that into a later Scene/Prefab import batch.

### 7.4 Attribute Mapping

| Assimp source | Duct field | v0 behavior |
|---|---|---|
| `aiMesh::mVertices` | `position` | required |
| `aiMesh::mNormals` | `normal` | optional, default `{0, 1, 0}` |
| `aiMesh::mTextureCoords[0]` | `texCoord0` | optional, default `{0, 0}` |
| `aiMesh::mTangents` / `mBitangents` | `tangent` | optional, compute `w` from handedness if possible, otherwise default |
| `aiMesh::mMaterialIndex` | `SubMesh::materialSlot` | copied if material table exists and index is valid; otherwise default slot 0 with warning |

All output floats must be finite.

Material slot policy:

- If `scene->mNumMaterials > 0`, require each referenced `mMaterialIndex < scene->mNumMaterials`.
- If `scene->mNumMaterials == 0`, accept meshes by assigning `materialSlot = 0` and incrementing `warningCount`.
- `materialSlotCount` is `max(1, highestEmittedMaterialSlot + 1)`, not necessarily `scene->mNumMaterials`.
- Batch 8 records only numeric material slots; it does not emit `MaterialResource`, texture dependencies, material names, or GUID mappings.

If tangent and bitangent are present, compute handedness:

```cpp
w = dot(cross(normal, tangent.xyz), bitangent) < 0 ? -1.0F : 1.0F;
```

If normal or bitangent is missing, do not invent tangent space. Use the default tangent.

Normal/tangent fallback policy:

- Position data remains strict: non-finite transformed positions are `InvalidData`.
- Normal/tangent data is tolerant: missing, zero-length, non-finite, or non-transformable data falls back to defaults with `warningCount`.
- This keeps v0 usable for static meshes whose geometry is valid but shading attributes are incomplete.

### 7.5 Error Codes

Importer errors must use existing `duct::ErrorCode` values:

| Case | ErrorCode |
|---|---|
| input path is invalid or unsupported extension | `InvalidPath` |
| input file does not exist | `FileNotFound` |
| Assimp cannot parse the file | `AssetCorrupted` |
| unsupported source feature: bones, morphs, animations, non-triangle primitives, compressed mesh policy | `InvalidData` |
| converted mesh violates `.ductmesh` rules | `InvalidData` |
| output path already exists | `AlreadyExists` |
| output write/finalize fails | `PermissionDenied`, `DiskFull`, or `Unknown` based on the observed filesystem error |

Coordinate policy:

- Do not call Assimp left-handed, UV-flip, or winding-flip conversion flags.
- Use imported coordinates after static node transform baking.
- Do not apply Duct-specific axis conversion or unit scaling in Batch 8.
- If a source file needs conversion controls, stop and split import options into a later batch.

---

## 8. CLI

Target:

```
duct_asset_importer
```

Usage:

```powershell
duct_asset_importer --input model.gltf --output model.ductmesh
duct_asset_importer --input model.glb  --output model.ductmesh
duct_asset_importer -i model.gltf -o model.ductmesh
```

Rules:

- Input extension must be `.gltf` or `.glb`.
- Output extension must be `.ductmesh`.
- Output must not overwrite existing files by default.
- Write to a same-directory temporary file first, then rename.
- On failure, remove the temp file.
- Print imported vertex count, index count, source mesh count, submesh count, material slot count, and warning count.
- Do not initialize runtime systems such as platform, RHI, ECS, Scene, profiler, or application config.

---

## 9. CMake Integration

### 9.1 Modified Files

| File | Change |
|---|---|
| `vcpkg.json` | add `assimp` dependency |
| `CMakeLists.txt` | add `add_subdirectory(tools/asset_importer)` before the `DUCT_ENABLE_TESTS` block |
| `tools/asset_importer/CMakeLists.txt` | define `duct_asset_importer_core` and CLI target |
| `engine/resource/resource_types/mesh_resource.h` | declare `WriteMeshToBytes()` |
| `engine/resource/resource_types/mesh_resource.cpp` | implement `.ductmesh` read/write |
| `tests/unit/resource/test_mesh_resource.cpp` | extend `.ductmesh` validation tests |
| `tests/integration/tools/CMakeLists.txt` | add importer integration tests |
| `tests/integration/CMakeLists.txt` | add `add_subdirectory(tools)` |
| `tools/check_include_boundaries.py` | add tool boundary rules |

### 9.2 New Files

| File | Purpose |
|---|---|
| `tools/asset_importer/mesh_import.h` | backend-neutral importer API |
| `tools/asset_importer/mesh_import.cpp` | dispatch and source-format policy |
| `tools/asset_importer/assimp_mesh_import.h` | Assimp backend declaration |
| `tools/asset_importer/assimp_mesh_import.cpp` | Assimp-backed conversion |
| `tools/asset_importer/main.cpp` | CLI |
| `tests/unit/tools/CMakeLists.txt` | unit test target registration for importer core smoke coverage |
| `tests/unit/tools/test_mesh_import_core.cpp` | CI-covered importer core full-chain test |
| `tests/integration/tools/test_mesh_import_assimp.cpp` | Assimp import tests |
| `tests/integration/tools/test_asset_importer_cli.cpp` | CLI smoke test |

Remove or do not create:

- `obj_import.h`
- `obj_import.cpp`
- `test_obj_import.cpp`
- cgltf-specific importer files

---

## 10. Tests

### 10.1 Resource Unit Tests

File:

```
tests/unit/resource/test_mesh_resource.cpp
```

Coverage:

- `WriteMeshToBytes()` valid mesh writes expected header fields.
- `LoadFromBytes()` rejects bad magic/version/flags/reserved.
- rejects zero vertices/indices.
- rejects non-triangle index count.
- rejects size mismatch.
- rejects index out of bounds.
- rejects bad submesh ranges.
- rejects non-finite vertex data.
- rejects invalid or too-small AABB.
- roundtrip without submeshes.
- roundtrip with submeshes.
- roundtrip with explicit AABB.
- `ResourceRegistry::Load<MeshResource>()` can load `.ductmesh` through VFS.

Use standalone `assert()` executable style.

### 10.2 Assimp Import Integration Tests

Directory:

```
tests/integration/tools/
```

Use real temp files. Assimp is file-oriented and this is a cross-tool integration boundary, not a pure unit test.

Use standalone `assert()` executable style, matching the current repo tests.

Coverage:

- minimal `.gltf + .bin` triangle imports successfully.
- minimal `.glb` triangle imports successfully. If `.glb` cannot be tested clearly, remove `.glb` from Batch 8 scope before implementation starts instead of marking the batch complete with untested support.
- multiple source meshes become multiple contiguous submeshes.
- node transform bake: translated/scaled/rotated node positions import into expected final vertex positions, and normals remain normalized.
- one source mesh referenced by two nodes emits duplicated transformed geometry and two submeshes.
- material slot mapping copies valid `mMaterialIndex` values and reports `materialSlotCount`.
- material-free scene emits slot 0, increments warning count, and still imports.
- missing optional normal/uv/tangent fills defaults and increments warning count.
- invalid transformed normal/tangent data falls back to defaults and increments warning count.
- unsupported extension fails by default.
- uppercase/lowercase extension variants follow the same whitelist behavior.
- file with skeletal bones fails.
- file with animation fails.
- null/invalid scene data paths return `Err`, not crashes or assertions.
- full chain: `ImportMesh()` -> `WriteMeshToBytes()` -> `LoadFromBytes()`.

Labels:

```
integration;tools
```

Default enabled. No GPU/window labels.

### 10.3 Unit Importer Core Smoke Test

Directory:

```
tests/unit/tools/
```

Reason:

- Current CI runs `ctest --preset ci -L unit --output-on-failure`.
- `integration;tools` tests are useful locally, but they do not protect the importer path in CI.

Coverage:

- Use a minimal checked-in or generated glTF fixture small enough for a unit test.
- Call `ImportMesh()` directly, without spawning the CLI.
- Run `ImportMesh()` -> `WriteMeshToBytes()` -> `LoadFromBytes()`.
- Assert vertex/index/submesh counts and material-slot defaults.

Labels:

```
unit
```

This test may use temp files because Assimp is file-oriented, but it must avoid subprocesses, GPU/window dependencies, and fixed repo-root outputs.

### 10.4 CLI Smoke Test

Coverage:

- invoke `$<TARGET_FILE:duct_asset_importer>` with real `--input` and `--output`.
- output `.ductmesh` exists and loads with `LoadFromBytes()`.
- second run with same output path fails without corrupting existing file.
- missing input path fails.
- unsupported extension fails.

Use temp directories and cleanup. Never write fixed test artifacts into the repository root.

---

## 11. Include Boundaries

Update:

```
tools/check_include_boundaries.py
```

Rules:

```
tools/asset_importer/**
  forbid:
    <vulkan/
    "vulkan/
    "engine/rendering/
    "engine/platform/
    "engine/ecs/
    "engine/scene/
    "engine/serialization/
    "engine/application/
    <SDL3/
    "SDL3/

tests/integration/tools/**
  forbid:
    <vulkan/
    "vulkan/
    "engine/rendering/
    "engine/platform/
    "engine/ecs/
    "engine/scene/
    "engine/serialization/
    "engine/application/
    <SDL3/
    "SDL3/
```

Also add `tests/unit/tools/**` with the same forbidden engine dependency list as `tests/integration/tools/**`.

Allowed:

- `engine/core/`
- `engine/resource/`
- `tools/asset_importer/`
- Assimp headers only inside importer implementation/tests

---

## 12. Documentation Sync

Update:

- `docs/architecture/02-systems/06-resource.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/05-infrastructure/28-testing.md`
- `CLAUDE.md` or root agent docs only if command/count summaries change there

Required content:

- Resource doc must state Batch 8 uses Assimp only in offline tooling.
- Resource doc must state Batch 8 whitelists `.gltf`/`.glb` first.
- Resource doc must state runtime consumes `.ductmesh` v0 only for this bridge.
- Resource doc must keep the long-term `.ductbundle` direction.
- Module registry must list `duct_asset_importer_core` and `duct_asset_importer`.
- Testing doc must use actual `ctest -N` counts after implementation, not guessed counts.

---

## 13. Task Breakdown

### Task 1 -- `.ductmesh` Write/Load

Files:

- `engine/resource/resource_types/mesh_resource.h`
- `engine/resource/resource_types/mesh_resource.cpp`
- `tests/unit/resource/test_mesh_resource.cpp`

Acceptance:

- `WriteMeshToBytes()` and `LoadFromBytes()` are implemented.
- Full format validation is tested.
- `ResourceRegistry::Load<MeshResource>()` succeeds for a valid `.ductmesh`.

### Task 2 -- Add Assimp Dependency

Files:

- `vcpkg.json`
- `tools/asset_importer/CMakeLists.txt`

Acceptance:

- CMake config finds Assimp through vcpkg.
- Importer core links Assimp.
- Runtime targets do not link Assimp.
- Tool targets are registered before tests so integration tests can link/run them.
- Public importer headers do not expose Assimp headers or types.

### Task 3 -- Backend-Neutral Import API

Files:

- `tools/asset_importer/mesh_import.h`
- `tools/asset_importer/mesh_import.cpp`

Acceptance:

- `ImportMesh()` is the public tool API.
- source extension whitelist is enforced.
- Assimp is selected through backend dispatch, not leaked into callers.
- `mesh_import.h` and `assimp_mesh_import.h` remain self-contained and Assimp-free.

### Task 4 -- Assimp Backend

Files:

- `tools/asset_importer/assimp_mesh_import.h`
- `tools/asset_importer/assimp_mesh_import.cpp`

Acceptance:

- imports `.gltf` / `.glb` to `MeshResource`.
- combines source mesh node instances into one mesh asset.
- creates one submesh per emitted node mesh instance.
- rejects bones/morph targets/animations.
- bakes static node transforms in Duct importer code after unsupported-feature validation.
- normal/tangent transform handling falls back to defaults with warnings for invalid shading data.
- uses imported attributes when present and documented defaults otherwise.

### Task 5 -- CLI

Files:

- `tools/asset_importer/main.cpp`

Acceptance:

- CLI supports `--input` and `--output`.
- rejects unsupported extensions.
- writes `.ductmesh`.
- refuses overwrite.
- avoids partial output on failure.

### Task 6 -- Tests

Files:

- `tests/unit/tools/CMakeLists.txt`
- `tests/unit/tools/test_mesh_import_core.cpp`
- `tests/integration/tools/CMakeLists.txt`
- `tests/integration/tools/test_mesh_import_assimp.cpp`
- `tests/integration/tools/test_asset_importer_cli.cpp`
- parent `tests/unit/CMakeLists.txt`
- parent `tests/integration/CMakeLists.txt`

Acceptance:

- Assimp import tests pass.
- unit importer core full-chain test passes under label `unit`.
- CLI smoke test passes.
- unit importer core test is default enabled and labeled `unit`.
- Assimp import and CLI smoke tests are default enabled and labeled `integration;tools`.

### Task 7 -- Boundaries and Docs

Files:

- `tools/check_include_boundaries.py`
- `docs/architecture/02-systems/06-resource.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/05-infrastructure/28-testing.md`

Acceptance:

- include boundary checker passes.
- docs reflect Assimp-offline and `.ductmesh` transitional semantics.
- CTest counts are updated from actual output.

---

## 14. Execution Order

Recommended:

1. Implement and test `.ductmesh` read/write.
2. Add Assimp to vcpkg/CMake.
3. Implement backend-neutral `ImportMesh()`.
4. Implement Assimp backend.
5. Add importer integration tests.
6. Add unit importer core full-chain test.
7. Implement CLI.
8. Add CLI smoke test.
9. Update include-boundary rules.
10. Update docs and CTest counts.

Do not enable broad FBX/OBJ support in this batch just because Assimp can parse it.

---

## 15. Stop Conditions

- If runtime needs to include Assimp headers, stop.
- If runtime needs to link Assimp/importer targets, stop.
- If importer needs rendering/Vulkan/SDL/ECS/Scene/Application, stop.
- If `.ductmesh` cannot be loaded without source files present, stop.
- If import requires material/texture resource creation to succeed, stop.
- If preserving node hierarchy, instancing, skinning, morphs, animation, or compressed mesh policy becomes necessary, stop and split the work.
- If tests require GPU/window resources, stop.
- If generated test assets are written into the repo root, stop.
- If `.ductmesh` format changes without corresponding roundtrip and validation tests, stop.

---

## 16. Verification Commands

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
.\tools\with_msvc_env.ps1 ctest --preset debug -N
python tools\check_include_boundaries.py --root .
```

Targeted:

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_mesh_resource
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_mesh_import_core
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_mesh_import_assimp
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_asset_importer_cli
.\tools\with_msvc_env.ps1 ctest --preset debug -R "duct_test_mesh_resource|duct_test_mesh_import_core|duct_test_mesh_import_assimp|duct_test_asset_importer_cli" --output-on-failure
```

Manual smoke:

```powershell
.\build\debug\tools\asset_importer\duct_asset_importer.exe --input model.gltf --output model.ductmesh
```

---

## 17. Milestone Checklist

- [ ] `vcpkg.json` contains `assimp`
- [ ] `WriteMeshToBytes()` implemented
- [ ] `LoadFromBytes()` implemented
- [ ] `.ductmesh` validation tests pass
- [ ] `ResourceRegistry::Load<MeshResource>()` can load `.ductmesh`
- [ ] backend-neutral `ImportMesh()` implemented
- [ ] Assimp backend implemented
- [ ] `.gltf` import works
- [ ] `.glb` import works, or `.glb` is removed from Batch 8 scope before implementation starts
- [ ] missing optional attributes get documented defaults
- [ ] source mesh node instances become contiguous submeshes
- [ ] static node transforms are baked by Duct importer code and covered by tests
- [ ] public importer headers do not expose Assimp types
- [ ] material-free scenes map to slot 0 with warning
- [ ] invalid normal/tangent data falls back to defaults with warning
- [ ] unsupported source extensions fail by default
- [ ] bones/morphs/animations fail explicitly
- [ ] `duct_asset_importer` CLI writes `.ductmesh`
- [ ] CLI refuses overwrite and cleans temp output on failure
- [ ] importer tests pass
- [ ] unit importer core full-chain test passes in CI label set
- [ ] CLI smoke test passes
- [ ] include-boundary checker passes
- [ ] docs updated
- [ ] `ctest -N` count reconciled

---

## 18. Future Work

After this batch, the next asset-pipeline steps should be:

1. Enable FBX through the existing Assimp backend with dedicated tests.
2. Enable OBJ only if it has a clear use case; do not hand-write the parser.
3. Import glTF material metadata into `.ductmaterial`.
4. Import texture files into `.ducttexture`.
5. Add `.ductasset` metadata wrapper for source-derived intermediate assets.
6. Add `.ductbundle` cook format with dependency table and compression.
7. Add optional dedicated `cgltf` backend only if Assimp glTF behavior proves too broad or too slow.

The point is that future work extends the backend/policy layer. It does not replace `.ductmesh`, `MeshResource`, or runtime loading.

---

## 19. Change Log

| Date | Change |
|---|---|
| 2026-05-04 | Replaced hand-written OBJ importer plan with source importer + `.ductmesh` direction |
| 2026-05-04 | Switched first importer backend from cgltf-only to Assimp behind a backend-neutral importer API |
| 2026-05-04 | Three-round hardening: removed experimental-format bypass, required explicit static transform bake, tightened CMake/test/scope rules |
| 2026-05-04 | Verified later review findings and tightened material-slot fallback, shading fallback, error-code mapping, and CI-covered unit importer smoke test |
