# Phase 2 Batch 9A — Mesh Asset Importer Hardening v0 Plan

> Created: 2026-05-05
> Reviewed/Rewritten: 2026-05-05
> Audience: secondary implementation model. Assume the implementer will miss implicit constraints unless they are written here.
> Baseline: Batch 7 Scene Renderer v0 + Batch 8 Mesh Importer v0 are merged to `main`.
> Current CTest baseline: 101 entries total, 96 enabled by default, 5 GPU/window tests disabled by default.
> Before implementation starts, verify the branch baseline and CTest count again with `git status --short` and `ctest --preset debug -N`; update this header if they drift.

## 0. Goal

Batch 8 made this path work:

```text
.gltf / .glb -> duct_asset_importer_core -> MeshResource -> WriteMeshToBytes() -> .ductmesh
```

Batch 9A does not expand the asset pipeline. It hardens the current `.gltf` / `.glb`
importer so it is reliable on real-world static glTF assets and diagnosable when it refuses
unsupported data.

The output `.ductmesh` binary format must stay unchanged. 9A adds import-time metadata and CLI
reporting only; runtime mesh loading remains exactly the same.

## 1. Repo Reality Snapshot

The implementation must be based on these current repo facts, not assumptions.

| Area | Current reality |
|------|-----------------|
| Import core | `tools/asset_importer/mesh_import.h/.cpp` exposes `ImportMesh(path, options)` and `MeshImportResult` |
| Assimp backend | `tools/asset_importer/assimp_mesh_import.h` is Assimp-free; Assimp headers are private to `.cpp` |
| CLI | `tools/asset_importer/main.cpp` parses `--input/-i`, `--output/-o`, `--help/-h`; no `--force` yet |
| Runtime mesh format | `engine/resource/resource_types/mesh_resource.h/.cpp`; do not change `.ductmesh` layout |
| Tests | standalone `assert()` executables, not doctest `TEST_CASE` |
| Test registration | `tests/unit/tools/CMakeLists.txt`, `tests/integration/tools/CMakeLists.txt` |
| External deps | `vcpkg.json` currently has `assimp`, but no JSON parser such as `nlohmann-json` |
| Error codes | `engine/core/error/error_code.h` already has `AlreadyExists`, `PermissionDenied`, `DiskFull`, `InvalidPath`, `InvalidData`, `AssetCorrupted` |
| Assimp material headers | use `<assimp/material.h>`, `<assimp/pbrmaterial.h>`, `<assimp/GltfMaterial.h>` in `.cpp` only |

Important consequence: this plan must not say "use the existing JSON parser" because no generic
JSON parser exists in the repo today.

## 2. Three Review Rounds

### Round 1 — Scope and Architecture

Findings:

- Keep 9A limited to `.gltf` / `.glb` importer hardening.
- Do not add `.fbx`, `.obj`, `MaterialResource` creation, texture import, bundle cook, editor UI, or runtime loading changes.
- Do not add a new runtime dependency. Assimp remains private to the offline importer core.
- Do not change `.ductmesh`; `MaterialSlotInfo`, warnings, source names, and report data live only in `MeshImportResult`.
- `vcpkg.json` should not change in 9A. If a JSON dependency feels necessary, stop and ask for a separate dependency batch.

Decisions:

- Use a small glTF preflight helper for Draco detection, scoped only to extension metadata.
- Keep external Khronos samples optional. Default configure/test must be offline and reproducible.
- Update docs only where public workflow/test counts change.

### Round 2 — Implementation and API

Findings:

- Current `ImportMeshAssimp(path)` cannot see `MeshImportOptions`; it must accept options to enforce caps.
- Current `warningCount` is a bare count. 9A needs structured warnings while preserving `warningCount`.
- Current `materialSlotCount` means "max material slot referenced by submeshes + 1", not "number of `aiMaterial`s".
- Current CLI file write returns `bool`; that cannot carry `PermissionDenied` / `DiskFull`.
- Assimp `LogStream::write(const char*)` does not include severity. Severity must be supplied by separate attached streams.
- `AI_MATKEY_GLTF_TEXTURE_NORMAL`, `AI_MATKEY_GLTF_TEXTURE_OCCLUSION`, and `AI_MATKEY_GLTF_TEXTURE_EMISSIVE` are not present in the installed Assimp headers.

Decisions:

- Preserve `materialSlotCount` semantics for compatibility.
- Add `std::vector<MaterialSlotInfo> materialSlots`; it represents source `aiMaterial` entries only.
- Material-free assets may still use submesh material slot `0`; `materialSlots` stays empty and `materialSlotCount` stays `1` if a submesh references placeholder slot `0`.
- CLI write helpers must return `duct::Result<void>` or `duct::Result<std::uintmax_t>`.

### Round 3 — Handoff Hardening

Findings:

- The plan needs exact helper names, file ownership, stop conditions, and test names; otherwise a weaker model will invent structure.
- External sample downloads are useful but should not block default CTest.
- CLI stdout capture is awkward with the current `_spawnv` test helper. Do not require strict stdout assertions unless a testable report-building helper is added.

Decisions:

- Implement required logic with generated local fixtures first.
- Add optional external sample infra last.
- Split CLI report formatting into a testable helper if output content needs direct assertions.

## 3. Hard Scope

### In Scope

1. Capture Assimp warning/error logs into `MeshImportResult::warnings`.
2. Add material metadata placeholders from `aiMaterial`.
3. Add Draco preflight detection for `.gltf` and `.glb`.
4. Add vertex/index caps to `MeshImportOptions`.
5. Check `AI_SCENE_FLAGS_INCOMPLETE`.
6. Add source identifiers to `MeshImportResult` and CLI report.
7. Add `--force` and more specific CLI output-write error codes.
8. Add focused tests for the above, with default tests requiring no network.
9. Add optional Khronos sample fetching behind an explicit CMake option.
10. Update relevant docs after test count or workflow changes.

### Out of Scope

- No `.fbx` / `.obj`.
- No `MaterialResource`, `TextureResource`, material cook, texture import, or asset registry writes.
- No `.ductbundle`.
- No `.ductmesh` binary format change.
- No runtime/editor UI changes.
- No `vcpkg.json` change.
- No Draco decoder.
- No JSON report output. Human-readable CLI report only.
- No preservation of vertex color or UV1+ in `MeshResource`.
- No axis/unit/handedness conversion policy change.
- No performance benchmark or timeout system.

## 4. API Design

Modify `tools/asset_importer/mesh_import.h`.

### 4.1 New Warning Type

```cpp
enum class MeshImportWarningSeverity {
    Info,
    Warn,
    Error,
};

struct MeshImportWarning {
    MeshImportWarningSeverity severity = MeshImportWarningSeverity::Warn;
    std::string message;
};
```

Rules:

- Keep this in `mesh_import.h`; it is part of the offline importer API.
- Do not place Assimp types in this header.
- `Error` severity in `warnings` does not necessarily mean import failed. Fatal conditions still return `Result::Err`.

### 4.2 New Material Slot Metadata

```cpp
struct MaterialSlotInfo {
    std::uint32_t materialSlot = 0;
    std::string materialName;
    std::string albedoTextureUri;
    std::string metallicRoughnessTextureUri;
    std::string normalTextureUri;
    std::string occlusionTextureUri;
    std::string emissiveTextureUri;
    std::array<float, 4> baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f};
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    std::string alphaMode = "OPAQUE";
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
};
```

Add includes:

```cpp
#include <array>
#include <string>
#include <vector>
```

Semantics:

- `materialSlot` must equal the `aiMaterial` index.
- `materialSlots.size()` equals `scene->mNumMaterials` when Assimp reports materials.
- If `scene->mNumMaterials == 0`, `materialSlots` is empty.
- Do not create `MaterialResource`.
- Do not resolve texture paths to engine assets.
- Preserve raw texture URI strings returned by Assimp, including embedded texture references such as `*0`.

### 4.3 MeshImportOptions

```cpp
struct MeshImportOptions {
    MeshImportBackend backend = MeshImportBackend::Assimp;
    std::uint32_t maxVertices = 10'000'000;
    std::uint32_t maxIndices = 30'000'000;
    std::uint32_t maxWarnings = 256;
};
```

Rules:

- `maxVertices == 0` or `maxIndices == 0` is invalid. Return `ErrorCode::InvalidData`.
- `maxWarnings == 0` is invalid. Return `ErrorCode::InvalidData`; use a positive cap even for tests.
- Enforce caps before appending vertices/indices to vectors.
- Use `std::uint64_t` for accumulation to avoid overflow.
- `maxIndices` counts final triangle indices. For Assimp triangles, estimate with `mNumFaces * 3`.
- `maxWarnings` caps detailed warning entries so pathological assets cannot produce unbounded memory or log output.

### 4.4 MeshImportResult

```cpp
struct MeshImportResult {
    duct::resource::MeshResource mesh;
    std::uint32_t sourceMeshCount = 0;
    std::uint32_t subMeshCount = 0;
    std::uint32_t materialSlotCount = 0;
    std::uint32_t warningCount = 0;

    std::vector<MaterialSlotInfo> materialSlots;
    std::vector<MeshImportWarning> warnings;

    std::string sceneName;
    std::string sourceGenerator;
    std::string sourceVersion;
    bool incompleteScene = false;
};
```

Compatibility rules:

- Keep the old fields.
- `warningCount` must equal `warnings.size()` plus any legacy generated warning count only if legacy warnings are also represented as `MeshImportWarning`.
- Preferred: every warning increments by pushing a `MeshImportWarning`; then set `warningCount = warnings.size()` at the end.
- `materialSlotCount` remains the number of slots referenced by output submeshes. This may be `1` for material-free assets that use placeholder slot `0`.

## 5. Implementation Tasks

### Task 1 — Pass Options Into Assimp Backend

Files:

- `tools/asset_importer/mesh_import.cpp`
- `tools/asset_importer/assimp_mesh_import.h`
- `tools/asset_importer/assimp_mesh_import.cpp`

Changes:

1. Change backend signature:

```cpp
[[nodiscard]] auto ImportMeshAssimp(const std::filesystem::path& path,
                                    const MeshImportOptions& options)
    -> duct::Result<MeshImportResult>;
```

2. In `ImportMesh()`, call `ImportMeshAssimp(path, options)`.
3. Validate caps in `ImportMesh()` before dispatch:

```cpp
if (options.maxVertices == 0 || options.maxIndices == 0 || options.maxWarnings == 0) {
    return duct::Result<MeshImportResult>::Err(
        duct::ErrorCode::InvalidData,
        "Mesh import caps must be greater than zero");
}
```

Acceptance:

- Existing tests compile after signature change.
- No Assimp include leaks into `assimp_mesh_import.h` or `mesh_import.h`.

### Task 2 — Structured Warning Capture

Files:

- `tools/asset_importer/assimp_mesh_import.cpp`

Private includes only in `.cpp`:

```cpp
#include <assimp/DefaultLogger.hpp>
#include <assimp/Logger.hpp>
#include <assimp/LogStream.hpp>
```

Implementation shape:

1. Add a private `CapturingLogStream final : public Assimp::LogStream`.
2. Constructor takes:

```cpp
std::vector<MeshImportWarning>& warnings;
MeshImportWarningSeverity severity;
std::uint32_t maxWarnings;
```

3. `write(const char* message)` trims trailing `\r` / `\n`; ignores empty messages.
   - `write()` must enforce `maxWarnings` using the same suppression policy as `AddWarning` so captured Assimp log spam cannot grow the vector unbounded.
4. Create a private RAII guard, for example `AssimpLogCaptureGuard`.
5. The guard must:
   - Use a file-scope `std::mutex` because Assimp default logger is global.
   - If `Assimp::DefaultLogger::isNullLogger()` is true, call `Assimp::DefaultLogger::create("", Assimp::Logger::NORMAL, 0)`.
   - Record whether the guard created the logger.
   - Attach separate streams for `Warn` and `Err`. `Info` is optional.
   - Detach every attached stream in the destructor.
   - If the guard created the logger, call `Assimp::DefaultLogger::kill()` only after detaching its streams.
   - If a non-null logger already existed, do not call `kill()`; only detach streams that this guard attached.
   - Do not call `kill()` while an existing application-owned or library-owned logger may be active.
   - Use `std::unique_ptr` for stream lifetime; no naked `new` / `delete`.
   - Account for Assimp ownership transfer: `Logger::attachStream()` takes ownership of the stream, and `detachStream()` returns ownership to the caller. The safe pattern is create `unique_ptr`, attach with the raw pointer, `release()` only after a successful attach, store the raw pointer plus severity mask, then `detachStream()` and `reset(raw)` in the guard destructor.

Required warning integration:

- Replace current `TraverseResult::warningCount` with `std::vector<MeshImportWarning> warnings`, or add a helper:

```cpp
void AddWarning(TraverseResult& result,
                const MeshImportOptions& options,
                MeshImportWarningSeverity severity,
                std::string message);
```

- Missing normals, missing UV0, missing tangents, non-finite texcoords, invalid normal transform fallback, and material-free placeholder slot should push structured warnings.
- `AddWarning` must enforce `options.maxWarnings`. Preserve the first `maxWarnings - 1` detailed warnings and reserve the last entry for a single summary warning such as `additional import warnings suppressed`.
- Track the suppressed-warning count locally if useful, but do not extend `MeshImportResult` just for that count in 9A.
- At the end set `importResult.warningCount = static_cast<std::uint32_t>(importResult.warnings.size())`.

Acceptance:

- Successful imports can contain warning entries with message text.
- No warning is counted without a corresponding `MeshImportWarning`.
- Warning output is bounded by `MeshImportOptions::maxWarnings`, including Assimp log spam.
- Early returns still detach streams.
- Header files remain Assimp-free.

### Task 3 — Material Metadata Extraction

Files:

- `tools/asset_importer/assimp_mesh_import.cpp`
- `tools/asset_importer/mesh_import.h`

Private includes only in `.cpp`:

```cpp
#include <assimp/material.h>
#include <assimp/pbrmaterial.h>
#include <assimp/GltfMaterial.h>
```

Assimp mapping:

| Duct field | Read with |
|------------|-----------|
| `materialName` | `material->Get(AI_MATKEY_NAME, aiString)` |
| `albedoTextureUri` | `material->GetTexture(aiTextureType_BASE_COLOR, 0, &aiString)` first; fallback to `AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_BASE_COLOR_TEXTURE` if needed |
| `metallicRoughnessTextureUri` | `material->GetTexture(aiTextureType_GLTF_METALLIC_ROUGHNESS, 0, &aiString)` or `AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_METALLICROUGHNESS_TEXTURE` |
| `normalTextureUri` | `material->GetTexture(aiTextureType_NORMALS, 0, &aiString)` |
| `occlusionTextureUri` | `material->GetTexture(aiTextureType_LIGHTMAP, 0, &aiString)` |
| `emissiveTextureUri` | `material->GetTexture(aiTextureType_EMISSIVE, 0, &aiString)` |
| `baseColorFactor` | `material->Get(AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_BASE_COLOR_FACTOR, aiColor4D)` |
| `metallicFactor` | `material->Get(AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_METALLIC_FACTOR, float)` |
| `roughnessFactor` | `material->Get(AI_MATKEY_GLTF_PBRMETALLICROUGHNESS_ROUGHNESS_FACTOR, float)` |
| `alphaMode` | `material->Get(AI_MATKEY_GLTF_ALPHAMODE, aiString)` |
| `alphaCutoff` | `material->Get(AI_MATKEY_GLTF_ALPHACUTOFF, float)` |
| `doubleSided` | `material->Get(AI_MATKEY_TWOSIDED, int)` |

Do not use:

- `AI_MATKEY_GLTF_TEXTURE_NORMAL`
- `AI_MATKEY_GLTF_TEXTURE_OCCLUSION`
- `AI_MATKEY_GLTF_TEXTURE_EMISSIVE`
- string-built Assimp keys

Implementation helpers:

```cpp
auto ToString(const aiString& value) -> std::string;
auto TryGetTextureUri(const aiMaterial& material, aiTextureType type) -> std::string;
auto ExtractMaterialSlotInfo(const aiMaterial& material, std::uint32_t slot)
    -> MaterialSlotInfo;
auto ExtractMaterialSlots(const aiScene& scene) -> std::vector<MaterialSlotInfo>;
```

Default behavior:

- Missing property is legal and should not warn.
- Empty texture URI returned by Assimp should warn because it indicates an unusable texture reference.
- Clamp nothing in 9A. Preserve factor values as imported unless they are non-finite.
- If a factor is non-finite, use the default and add warning.

Acceptance:

- `BoxTextured` or generated material fixture produces non-empty material name/texture URI.
- Material-free scene has `materialSlots.empty() == true` and still imports.
- Existing `.ductmesh` write/load tests pass unchanged.

### Task 4 — glTF/GLB Draco Preflight

Files:

- Preferred new private helper files:
  - `tools/asset_importer/gltf_preflight.h`
  - `tools/asset_importer/gltf_preflight.cpp`
- Modify `tools/asset_importer/CMakeLists.txt`.
- Call from `ImportMesh()` or `ImportMeshAssimp()` before `importer.ReadFile()`.

Important dependency decision:

- Do not add a JSON dependency in 9A.
- Do not claim there is an existing JSON parser.
- Implement only a small preflight scanner for the specific `KHR_draco_mesh_compression` checks.
- If the implementer believes a full JSON parser is required, stop and ask for a separate dependency decision.

API:

```cpp
enum class GltfDracoUsage {
    None,
    UsedOnly,
    Required,
    Primitive,
};

struct GltfPreflightReport {
    GltfDracoUsage dracoUsage = GltfDracoUsage::None;
    bool malformedContainer = false;
    std::string message;
};

[[nodiscard]] auto RunGltfPreflight(const std::filesystem::path& path)
    -> duct::Result<GltfPreflightReport>;
```

Rules:

1. `.gltf`: read text file into memory with a size cap, for example 16 MiB.
2. `.glb`: parse only the GLB container:
   - 12-byte header.
   - magic `0x46546C67`.
   - version `2`.
   - total length equals file size.
   - each chunk has `chunkLength` and `chunkType`.
   - find JSON chunk type `0x4E4F534A`.
   - reject chunk lengths that exceed file size or overflow.
3. Do not scan the whole binary GLB.
4. The scanner must understand JSON strings enough to avoid matching escaped or binary garbage:
   - parse JSON string tokens and handle backslash escapes.
   - ignore text outside string tokens.
   - key-aware detection is required for `extensionsRequired`, `extensionsUsed`, and primitive `extensions`.
5. Detection policy:
   - `extensionsRequired` contains `KHR_draco_mesh_compression` -> `Required`.
   - any `meshes[*].primitives[*].extensions.KHR_draco_mesh_compression` key exists -> `Primitive`.
   - only `extensionsUsed` contains it -> `UsedOnly`.
   - otherwise `None`.
6. Import policy:
   - `Required` -> return `ErrorCode::InvalidData`.
   - `Primitive` -> return `ErrorCode::InvalidData`.
   - `UsedOnly` -> add warning and continue.
   - malformed `.glb` -> return `ErrorCode::InvalidData` before Assimp.

Suggested scanner implementation:

Do not build a full DOM. Build a tiny token scanner with enough state for this one job.

```cpp
enum class JsonTokenKind {
    BeginObject,
    EndObject,
    BeginArray,
    EndArray,
    Colon,
    Comma,
    String,
    Other,
    End,
    Invalid,
};

struct JsonToken {
    JsonTokenKind kind = JsonTokenKind::Invalid;
    std::string text;      // only filled for String
    std::size_t offset = 0;
};
```

Scanner rules:

- `NextJsonToken(std::string_view json)` skips whitespace.
- For strings, consume from `"` to the matching unescaped `"`.
- Handle at least these escapes: `\"`, `\\`, `\/`, `\b`, `\f`, `\n`, `\r`, `\t`, and `\uXXXX`.
- The scanner does not need to decode Unicode for this task; it only needs to avoid treating escaped quotes as string terminators.
- Return `Invalid` for unterminated strings, invalid escape sequences, or EOF inside a string.

Detection helper shape:

```cpp
struct DracoScanState {
    bool inExtensionsRequiredArray = false;
    bool inExtensionsUsedArray = false;
    bool lastStringWasKey = false;
    std::string lastKey;
    int objectDepth = 0;
    int arrayDepth = 0;
    // Implementers may replace these booleans with a small explicit path stack.
    bool inMeshesArray = false;
    bool inPrimitivesArray = false;
    bool inPrimitiveObject = false;
    bool inPrimitiveExtensionsObject = false;
};

[[nodiscard]] auto ScanGltfJsonForDraco(std::string_view json)
    -> duct::Result<GltfPreflightReport>;
```

Minimum acceptable logic:

- When a string token is followed by `:`, treat it as an object key.
- If key is `extensionsRequired` and the next value is an array, scan direct string elements of that array.
- If key is `extensionsUsed` and the next value is an array, scan direct string elements of that array.
- For primitive Draco detection, do not treat any `extensions` object as primitive-level. The key `KHR_draco_mesh_compression` reports `Primitive` only when the scanner is inside the path `meshes[*].primitives[*].extensions`.
- A material, texture, asset, node, scene, extras, or extension object that also contains a string/key named `KHR_draco_mesh_compression` must not report `Primitive`.
- Do not report `Primitive` just because the string appears in `asset.extras`, comments (JSON has no comments), URI text, or material names.
- If scanner state becomes ambiguous or malformed, prefer returning `InvalidData` for malformed preflight rather than allowing a possibly unsupported Draco asset through silently.
- False-negative policy: do not allow an asset with clear primitive-level `KHR_draco_mesh_compression` through to Assimp.
- False-positive policy: avoid rejecting non-mesh extension metadata; when the small scanner cannot distinguish path context, return malformed/unsupported with a clear preflight message rather than doing whole-file substring matching.

Do not use:

- `Assimp::Importer::IsExtensionSupported("KHR_draco_mesh_compression")`; it checks file extensions, not glTF extensions.
- raw whole-file string search over `.glb`.
- Draco libraries.
- `vcpkg.json` changes.

Acceptance:

- Minimal `.gltf` with only `extensionsUsed` imports and warns.
- Minimal `.gltf` with `extensionsRequired` returns `InvalidData`.
- Minimal `.gltf` with primitive Draco extension returns `InvalidData`.
- Minimal `.glb` with primitive Draco extension returns `InvalidData`.
- Malformed GLB header/chunk length returns `InvalidData` with a container error message.

### Task 5 — Vertex/Index Caps

Files:

- `tools/asset_importer/assimp_mesh_import.cpp`

Implementation:

1. After Assimp returns a scene and before `TraverseNode()`, iterate `scene->mMeshes`.
2. Accumulate:

```cpp
std::uint64_t totalVertices = 0;
std::uint64_t totalIndices = 0;
```

3. For each mesh:
   - null mesh remains `InvalidData`.
   - `totalVertices += mesh->mNumVertices`.
   - `totalIndices += mesh->mNumFaces * 3`.
   - check after each addition.
4. If a cap is exceeded, return `ErrorCode::InvalidData`.
5. Error message must include actual count and cap.

Acceptance:

- `maxVertices=1` rejects a 3-vertex mesh before vector append.
- `maxIndices=1` rejects a triangle before vector append.
- Default caps do not reject existing tests.

### Task 6 — Scene Flags and Source Identity

Files:

- `tools/asset_importer/assimp_mesh_import.cpp`
- `tools/asset_importer/mesh_import.h`

Implementation:

- `sceneName`: from `scene->mName.C_Str()` when non-empty.
- `incompleteScene`: true if `scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE`.
- if incomplete, push warning:

```text
Assimp reports AI_SCENE_FLAGS_INCOMPLETE for this scene
```

- `sourceVersion` and `sourceGenerator`: best-effort only. If preflight metadata scanner cannot reliably extract `asset.version` and `asset.generator`, leave empty. Do not add full JSON parsing just for this.

Acceptance:

- `incompleteScene` is represented in both result and warnings.
- Empty scene name is legal.

### Task 7 — CLI `--force`, Write Errors, and Report

Files:

- `tools/asset_importer/main.cpp`
- Optional new helper:
  - `tools/asset_importer/asset_importer_cli_report.h`
  - `tools/asset_importer/asset_importer_cli_report.cpp`

Argument parsing:

- Add `--force` and `-f`.
- Unknown arguments remain failure.
- Missing value after `--input` or `--output` must fail with usage.
- Testability prerequisite: update the CLI test helper in `tests/integration/tools/test_asset_importer_cli.cpp` so it can run arbitrary argv vectors, not only the current fixed `--input <path> --output <path>` shape. `--help`, missing-value, unknown-arg, and `--force` tests all depend on this.
- On Windows, keep `_spawnv` but build `std::vector<std::string>` storage and a matching `std::vector<const char*>` argv. On non-Windows, avoid composing an unescaped shell command for new tests; prefer `fork/exec` if available, or keep shell use limited to the existing fixed path test cases.

Overwrite behavior:

- If output exists and `--force` is false: fail before import with `ErrorCode::AlreadyExists`.
- If output exists and `--force` is true: allow replacement.
- If output extension is not `.ductmesh`: fail before import with `ErrorCode::InvalidPath`.

Write helper:

Replace current `bool WriteFile(...)` with a `Result` helper:

```cpp
[[nodiscard]] auto WriteFile(const std::filesystem::path& path,
                             std::span<const std::byte> data) -> duct::Result<void>;
```

Classify common file errors:

| `std::errc` / condition | Duct error |
|-------------------------|------------|
| `permission_denied` | `ErrorCode::PermissionDenied` |
| `no_space_on_device` | `ErrorCode::DiskFull` |
| target exists without force | `ErrorCode::AlreadyExists` |
| invalid path or parent missing | `ErrorCode::InvalidPath` |
| unknown write/rename failure | `ErrorCode::Unknown` |

Portability note:

- `std::ofstream` does not reliably expose a portable `std::errc` for every open/write failure.
- Use `std::filesystem` operations with `std::error_code` for existence, parent-directory, temp cleanup, and rename/replace classification.
- For stream open/write failures where no reliable platform-neutral condition is available, return `ErrorCode::Unknown` with a message that includes the path and operation.
- Do not add Windows-only `GetLastError()` plumbing unless a test proves the generic path is insufficient.

Temp-file rules:

- Temp file must be in the output directory, not repo root.
- Temp name should include output filename plus `.tmp`.
- On every failure path after temp creation, attempt to remove temp.
- Do not delete an existing output unless `--force` was explicitly passed.

Report formatting:

The report should include:

- input path
- output path
- vertices, indices, triangles
- source mesh count
- submesh count
- materialSlotCount
- material slot details when available
- scene name when available
- warnings with severity tags

To make tests easier, prefer extracting report formatting:

```cpp
[[nodiscard]] auto BuildImportReport(const MeshImportResult& result,
                                     const std::filesystem::path& inputPath,
                                     const std::filesystem::path& outputPath) -> std::string;
```

If this helper is added, it can live in a small CLI support file and be unit-tested without spawning
the executable. If not added, CLI tests may only validate exit code/output file and should not try
fragile Windows shell redirection.

Acceptance:

- `--force` overwrites an existing `.ductmesh`.
- without `--force`, existing output is preserved byte-for-byte.
- temp file is removed after failed write/finalize.
- error output includes the Duct error code name or a clear equivalent string.
- successful report includes material and warning information when present.

### Task 8 — Optional Khronos Sample Assets

Files:

- `tests/data/CMakeLists.txt`
- `tests/data/fetch_gltf_samples.py`
- `tests/data/gltf_samples_manifest.json`
- `tests/data/README.md`
- relevant test CMake files

Default policy:

- `DUCT_FETCH_TEST_ASSETS=OFF`.
- Default `cmake --preset debug-vcpkg` must not use network.
- Default `ctest --preset debug --output-on-failure` must pass without external samples.

Suggested CMake:

```cmake
option(DUCT_FETCH_TEST_ASSETS "Download optional external glTF sample assets" OFF)

if(DUCT_FETCH_TEST_ASSETS)
    # run tests/data/fetch_gltf_samples.py into ${CMAKE_BINARY_DIR}/test_data/gltf_samples
endif()
```

Manifest shape:

```json
{
  "repository": "KhronosGroup/glTF-Sample-Assets",
  "commit": "<pinned commit hash>",
  "samples": [
    {
      "name": "Triangle",
      "path": "Models/Triangle/glTF-Binary/Triangle.glb",
      "sha256": "<optional>"
    }
  ]
}
```

Test behavior:

- Tests that require external assets must detect missing files and print `[SKIP] ...`, then return success for that test path.
- Core importer behavior must still be tested with generated fixtures.

Acceptance:

- Default configure/test does not download anything.
- Optional fetch writes only under build directory.
- No external sample asset is committed to the repo.

## 6. Test Plan

Use the current standalone `assert()` style. Do not introduce doctest macros in this batch.

### 6.1 Unit Tests — `tests/unit/tools/test_mesh_import_core.cpp`

Add or update tests:

| Test | Required checks |
|------|-----------------|
| `TestImportMeshMinimalGlb` | existing roundtrip still works; updated result fields sane |
| `TestImportMeshUnsupportedExtension` | still `InvalidPath` |
| `TestImportMeshFileNotFound` | still `FileNotFound` |
| `TestImportMeshExtensionCaseInsensitive` | still passes extension gate |
| `TestImportDracoRequiredRejectedGltf` | generated `.gltf`; `InvalidData`; message mentions `KHR_draco_mesh_compression` |
| `TestImportDracoPrimitiveRejectedGltf` | primitive extension rejected before Assimp |
| `TestImportDracoUsedOnlyWarnsGltf` | imports if otherwise valid; warning exists |
| `TestImportDracoPrimitiveRejectedGlb` | generated `.glb`; JSON chunk only; rejected |
| `TestImportMalformedGlbRejected` | bad magic/version/length returns `InvalidData` |
| `TestImportVertexCapEnforced` | `maxVertices=1` rejects triangle |
| `TestImportIndexCapEnforced` | `maxIndices=1` rejects triangle |
| `TestImportWarningCapEnforced` | generated fixture produces more warnings than `maxWarnings`; result has exactly capped warnings and the final warning mentions suppression |

Note: If `RunGltfPreflight()` is private and not directly exposed, these tests can call
`ImportMesh()` with generated files.

Warning cap test guidance:

- Prefer a generated local fixture that triggers deterministic importer-generated warnings, such as repeated primitives missing normals/UVs/tangents.
- Do not rely on exact Assimp log text for this test; Assimp warning wording can vary by version.
- Use a small cap such as `maxWarnings=2` and verify the last warning is the suppression summary.

### 6.2 Integration Tests — `tests/integration/tools/test_mesh_import_assimp.cpp`

Add generated fixtures first:

| Test | Required checks |
|------|-----------------|
| `TestImportMaterialMetadata` | material name, base color factor, alpha mode, double sided, and at least one texture URI |
| `TestImportMaterialFreeScene` | import succeeds; `materialSlots.empty()`; submesh slot placeholder remains valid |
| `TestImportMultipleSourceMeshes` | keep existing checks; add material slot metadata checks |
| `TestImportMultiPrimitiveMesh` | one glTF mesh with two primitives becomes two submeshes |
| `TestImportNegativeScaleNode` | import succeeds or rejects clearly; no crash; normals finite |
| `TestImportDeepNodeHierarchy` | 5+ nested nodes; baked transform correct |
| `TestImportCorruptedGlb` | malformed/truncated GLB returns `InvalidData` or `AssetCorrupted` as specified in implementation |

Keep existing rejection tests:

- `TestImportAnimationRejected`
- `TestImportBonesRejected`
- `TestImportMorphTargetsRejected`
- `TestImportNullPath`

### 6.3 CLI Tests — `tests/integration/tools/test_asset_importer_cli.cpp`

Existing helper uses `_spawnv` on Windows. Preserve that for process execution.

Before adding the tests below, generalize the helper:

```cpp
auto RunImporter(std::span<const std::string> args) -> int;
```

Rules:

- The helper receives arguments after the executable name.
- Windows implementation builds `_spawnv` argv as `{exe, args..., nullptr}` with stable string storage.
- Existing `RunImporter(input, output)` may remain as a thin wrapper around the vector-based helper.
- This change is required before testing `--help`, missing option values, unknown args, and `--force`.

Add:

| Test | Required checks |
|------|-----------------|
| `TestForceOverwrite` | existing output replaced only with `--force` |
| `TestHelpFlag` | `--help` and `-h` return 0 |
| `TestShortOptions` | `-i` / `-o` still work |
| `TestWrongOutputExtension` | `.fbx` output path rejected |
| `TestMissingValueForInput` | `--input` with no value fails |

Conditional tests:

- Permission denied is platform/filesystem sensitive. Implement only if reliable. Otherwise document as manual smoke.
- Disk full should not be simulated by filling a disk. Do not write a destructive disk-full test.

### 6.4 Optional External Asset Tests

Only run when sample assets exist in build cache.

Suggested samples:

| Sample | Purpose |
|--------|---------|
| `Triangle` | real minimal GLB |
| `BoxTextured` | texture URI/material extraction |
| `TwoSidedPlane` | double-sided material |
| `AlphaBlendModeTest` | alpha mode/cutoff |
| `SparseAccessor` | sparse accessor import if Assimp handles it |

If a sample behaves differently across Assimp versions, do not make it a default hard assertion.
Prefer generated fixtures for hard behavior tests.

## 7. File Change Checklist

### Modified Files

| File | Required change |
|------|-----------------|
| `tools/asset_importer/mesh_import.h` | add warning/material/source fields and caps |
| `tools/asset_importer/mesh_import.cpp` | validate caps; pass options; call preflight if placed here |
| `tools/asset_importer/assimp_mesh_import.h` | add options parameter; remain Assimp-free |
| `tools/asset_importer/assimp_mesh_import.cpp` | warning capture, material extraction, caps, scene flags, source identity |
| `tools/asset_importer/main.cpp` | `--force`, Result-based writes, report |
| `tools/asset_importer/CMakeLists.txt` | add preflight/report helper files if created |
| `tests/unit/tools/test_mesh_import_core.cpp` | generated preflight/cap tests |
| `tests/integration/tools/test_mesh_import_assimp.cpp` | material/scene hardening tests |
| `tests/integration/tools/test_asset_importer_cli.cpp` | CLI flag/error tests |
| `tests/integration/tools/CMakeLists.txt` | only if new CLI/report test target is added |

### New Files

Create only if needed:

| File | Purpose |
|------|---------|
| `tools/asset_importer/gltf_preflight.h` | private preflight declarations |
| `tools/asset_importer/gltf_preflight.cpp` | GLB JSON chunk extraction and Draco metadata scan |
| `tools/asset_importer/asset_importer_cli_report.h` | report helper if testing report output directly |
| `tools/asset_importer/asset_importer_cli_report.cpp` | report formatter |
| `tests/data/CMakeLists.txt` | optional external asset option |
| `tests/data/fetch_gltf_samples.py` | optional downloader |
| `tests/data/gltf_samples_manifest.json` | pinned asset list |
| `tests/data/README.md` | external sample workflow |

### Do Not Modify

- `engine/resource/resource_types/mesh_resource.h`
- `engine/resource/resource_types/mesh_resource.cpp`
- `engine/resource/CMakeLists.txt`
- `engine/core/error/error_code.h` unless an actually missing code is proven; current needed codes already exist.
- `vcpkg.json`
- runtime/editor targets

## 8. Execution Order for Implementer

Follow this order. Do not jump ahead.

1. Read the mandatory repo instructions and relevant architecture docs before editing code:
   - `.github/copilot-instructions.md`
   - `docs/engineering/agent-coding-guidelines.md`
   - `docs/engineering/project-coding-overrides.md`
   - `README.md`
   - `docs/architecture/02-systems/06-resource.md`
   - `docs/architecture/05-infrastructure/29-tools-cli.md`
   - `docs/architecture/05-infrastructure/28-testing.md`
   - the files listed in "Repo Reality Snapshot"
2. Update `mesh_import.h` API.
3. Update backend signature and fix compile errors.
4. Add cap validation and cap tests.
5. Add structured warning type and convert existing warning counts to warning entries.
6. Add Assimp log capture RAII guard.
7. Add material metadata extraction.
8. Add scene flag/source name fields.
9. Add glTF/GLB preflight helper and tests.
10. Add CLI `--force` and Result-based write errors.
11. Add CLI report formatting.
12. Add optional Khronos sample infra last.
13. Update docs and test counts.
14. Run validation commands.

After steps 2-4, run targeted build/tests before continuing. This catches signature drift early.

## 9. Stop Conditions

Stop and ask before continuing if any of these happen:

- You need to change `.ductmesh` binary format.
- You need to create `MaterialResource`, `TextureResource`, or asset registry records.
- You need to modify `vcpkg.json`.
- You need a full JSON parser dependency.
- You need to link Draco or enable an Assimp Draco feature.
- You need to include Assimp headers from public importer headers.
- You cannot keep default configure/test offline.
- You need to rely on shell string command composition for Windows path-sensitive CLI tests.
- You need to delete or rewrite unrelated test infrastructure.

## 10. Validation Commands

Targeted first:

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_mesh_import_core duct_test_mesh_import_assimp duct_test_asset_importer_cli
.\tools\with_msvc_env.ps1 ctest --preset debug -R "duct_test_mesh_import_core|duct_test_mesh_import_assimp|duct_test_asset_importer_cli" --output-on-failure
```

Boundary check:

```powershell
python tools\check_include_boundaries.py --root .
```

Full local gate:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
.\tools\with_msvc_env.ps1 ctest --preset debug -N
```

Optional external assets:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_mesh_import_assimp
.\tools\with_msvc_env.ps1 ctest --preset debug -R duct_test_mesh_import_assimp --output-on-failure
```

Manual smoke:

```powershell
.\build\debug\tools\asset_importer\duct_asset_importer.exe --input model.gltf --output model.ductmesh
.\build\debug\tools\asset_importer\duct_asset_importer.exe --input model.gltf --output model.ductmesh --force
```

## 11. Documentation Updates Required After Implementation

Update after code/tests are complete:

| File | Update |
|------|--------|
| `docs/architecture/05-infrastructure/28-testing.md` | CTest count and optional external asset workflow if test count changes |
| `docs/architecture/05-infrastructure/29-tools-cli.md` | `duct_asset_importer` user-visible CLI flags, report format, error behavior, or optional external asset workflow if changed |
| `docs/architecture/02-systems/06-resource.md` | current-state note if importer report/material metadata behavior is public enough to document |
| `docs/architecture/05-infrastructure/module-registry.md` | only if CMake targets change; helper `.cpp` files inside existing target do not require registry change |

Do not update architecture docs for planned future material cook. 9A does not implement it.

## 12. Final Acceptance Checklist

- `.gltf` and `.glb` still import to the same `.ductmesh` v0 format.
- Existing Batch 8 importer tests still pass.
- Material metadata exists in `MeshImportResult` but not in `.ductmesh`.
- Assimp warnings are visible as structured warnings.
- Structured warning output is capped by `MeshImportOptions::maxWarnings`, including importer-generated and Assimp-captured warnings.
- Draco assets are rejected before Assimp when required or used by primitive.
- `extensionsUsed`-only Draco produces warning, not failure.
- Cap options reject oversized assets before vector growth.
- CLI refuses overwrite unless `--force`.
- CLI write failures carry specific `ErrorCode` when possible.
- Default configure/test does not use the network.
- Optional sample assets are fetched only under build directory.
- Include boundary check passes.
- Full `ctest --preset debug --output-on-failure` passes.
- `ctest -N` count is updated in docs if it changes.

## 13. Change Log

| Date | Change |
|------|--------|
| 2026-05-05 | Initial 9A hardening plan created |
| 2026-05-05 | Rewritten after three review rounds for secondary-model execution; corrected Assimp keys, Draco preflight, offline test asset policy, CLI write-error handling, and handoff details |
| 2026-05-05 | Added warning-cap test coverage and explicit baseline re-verification before implementation |
