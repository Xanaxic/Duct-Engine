# Phase 2 Batch 11 — Asset Manifest / Imported Asset Registration v0 Plan

> **Superseded identity note (2026-05-13):** This historical plan predates the
> project-stable GUID/asset-database route and is retained only as batch history.
> Do **not** execute the identity-related body text below: `MakeImportedAssetId`,
> `imported_asset_ids.*`, imported-output IDs, and 32-hex manifest IDs have been
> deleted/superseded. Current code must use `duct::core::Guid`/`AssetId`,
> `duct_asset_database`, and `.ductmanifest` v2 canonical UUID strings as
> documented in `docs/architecture/02-systems/06-resource.md`.
>
> Created: 2026-05-06
> Baseline: Batch 10BC (Texture/Material Asset Pipeline v0) merged to `main`.
> Goal: Replace test-side manual AssetId→path→type registration with a `.ductmanifest` file that the importer produces alongside sidecars. Tool/test/editor/cook code parses the file into `AssetManifest`; runtime-facing resource code registers the parsed manifest under a caller-chosen VFS root in one step.

## 0. Problem

Batch 10BC closed the asset supply gap: `.gltf/.glb` → importer → `.ductmesh` + `.ducttexture` + `.ductmaterial`. But connecting those files to the runtime still requires handwritten glue:

```cpp
// Current state — every test manually does this:
auto meshId = MakeImportedAssetId("model.ductmesh", "mesh", 0);
auto texId  = MakeImportedAssetId("model.ductmesh", "albedo_texture", 0);
auto matId  = MakeImportedAssetId("model.ductmesh", "material", 0);
registry.RegisterAsset(meshId, "/assets/model.ductmesh", meshHash);
registry.RegisterAsset(texId,  "/assets/model_0.ducttexture", texHash);
registry.RegisterAsset(matId,  "/assets/model_0.ductmaterial", matHash);
```

This glue code:
- Duplicates the importer's knowledge of what was produced
- Hardcodes slot numbering and path derivation
- Scales poorly when material slots increase or new sidecar types are added
- Has no connection to the actual files on disk — the test "knows" what should exist

The `.ductmaterial` file already encodes the material→texture dependency via `MaterialResource::GetAlbedoMap().assetId`. What's missing is a **table of contents** that tells any consumer "these are the assets this import produced, their types, their paths, and how they relate."

**Direction check:** this batch is intentionally an **asset registration** batch, not a renderer, scene-file, or editor batch. That is the right long-term order: a durable imported-asset manifest gives future scene loading, editor asset databases, dependency views, and cook/bundle steps one shared contract. Jumping straight to automatic scene assembly would couple the scene layer to importer output shape too early and would hide the missing AssetRegistry persistence boundary instead of making it explicit.

## 1. Current Repo Facts

| Area | Current reality |
|------|-----------------|
| **AssetRegistry** | `RegisterAsset(AssetId, vfsPath, typeHash)`, `GetPath`, `GetRegisteredTypeHash`, `GetEntryCount`. In-memory only; no persistence. |
| **ResourceRegistry** | `Load<T>(path)` reads via VFS, `RegisterLoaded<T>(path, resource)` for pre-built resources. |
| **Importer** | `main.cpp` writes `.ductmesh` + sidecars via `BuildSidecarOutputs()` → `material_asset_output.cpp`. Uses preflight/temp-file/finalize atomicity. Outputs `ProducedAssetInfo` with AssetId/kind/slot/path. |
| **MakeImportedAssetId** | Historical only; superseded by `duct_asset_database` and canonical UUID AssetIds. |
| **ResourceTraits** | `GetTypeHash()` returns FNV-1a of stable name; `GetTypeName()` returns string like `"duct.resource.MeshResource"`. Both are `static constexpr`. |
| **ResourceTypeHash** | `inline constexpr` free function in `resource_traits.h`, delegates to `duct::core::StableTypeHash`. |
| **VFS** | `Mount({virtualRoot, physicalRoot, priority})`, `ReadBinary(virtualPath)`, `Exists`. Path traversal protected. |
| **nlohmann-json** | vcpkg port `nlohmann-json` provides `nlohmann_json::nlohmann_json` CMake target. Not yet in `vcpkg.json` dependencies. Use the repo bootstrap/vcpkg install flow before configure after adding it. |
| **Local vcpkg restore** | `debug-vcpkg` and `debug-vcpkg-nmake` presets set `VCPKG_MANIFEST_INSTALL=OFF`. Adding `nlohmann-json` to `vcpkg.json` requires explicit `vcpkg install` before configure. |
| **Include boundary checker** | `tools/check_include_boundaries.py`. Already enforces stb_image.h is importer-only; `engine/resource/**` has strict rules against platform/rendering/ECS/Scene/SDL/Vulkan/EnTT. |
| **CTest labels** | Tests labeled `unit` or `integration;tools`. Non-GPU integration tests run in CI via `ctest -L integration -LE "gpu|window|vulkan"`. |
| **Importer output pattern** | Sidecar paths: `model_0.ducttexture`, `model_0.ductmaterial` via `MakeSidecarOutputPath(meshOutputPath, slot, kind)`. |

### 1.1 Mandatory Pre-Read for Implementation

Before editing code, read these files in order:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/02-systems/06-resource.md`
5. `docs/architecture/05-infrastructure/29-tools-cli.md`
6. `docs/architecture/05-infrastructure/module-registry.md`
7. `docs/architecture/05-infrastructure/28-testing.md`
8. Build/dependency files: `CMakeLists.txt`, `vcpkg.json`, `CMakePresets.json`, `engine/resource/CMakeLists.txt`, `tools/asset_importer/CMakeLists.txt`, `tools/bootstrap_vcpkg.ps1`
9. Historical baseline files at the time: `engine/resource/asset_registry.h/.cpp`, `engine/resource/resource_traits.h`, `engine/core/identity/asset_id.h`, `tools/asset_importer/main.cpp`, `tools/asset_importer/material_asset_output.h/.cpp`, and `tools/check_include_boundaries.py`. The old `tools/asset_importer/imported_asset_ids.*` files have since been deleted.
10. Resource type headers for `GetTypeName()` references: `engine/resource/resource_types/mesh_resource.h`, `engine/resource/resource_types/texture_resource.h`, `engine/resource/resource_types/material_resource.h`

Files under `tools/asset_manifest_io/` are new Batch 11 files. Create/read them during implementation, but do not treat them as existing pre-read inputs in a clean checkout.

## 2. Architecture Decisions

### 2.1 Manifest Format — JSON via Tool-Side nlohmann-json

**Decision**: Use JSON as the long-lived imported-asset manifest format. Parse/serialize it with nlohmann-json (header-only, vcpkg port `nlohmann-json`) in the asset importer/tool layer only.

**Rationale**:
- **Human readable**: The manifest is a tooling/debug boundary. Being able to `cat model.ductmanifest` and see what was imported is more valuable than saving a few bytes.
- **Zero new parsing code**: nlohmann-json handles all JSON parsing/serialization. No custom text parser to write, test, or maintain.
- **Stable source/tooling contract**: `.ductmanifest` is the canonical imported-asset table of contents for importer output, dependency tooling, tests, and future cook/editor ingestion. A future packed runtime bundle may compile this data into another representation, but that does not make `.ductmanifest` a disposable transition format.
- **No runtime JSON dependency**: Runtime/resource code should not pull in a JSON library just because tools need a readable interchange format. JSON IO belongs beside importer-owned file production.
- **nlohmann-json is well-understood**: Most C++ developers can read/write nlohmann-json code without documentation.

**Why not TOML**: Adding a TOML parser (tomlplusplus or similar) is a heavier dependency for v0. JSON covers readability needs without introducing a less-common library.

**Why not a custom binary format**: The `.ductmesh`/`.ducttexture`/`.ductmaterial` binary formats are justified because they're runtime-loadable and size-sensitive. The manifest is a small tool/debug/import-cache contract consumed by tests, importer-adjacent tools, editor preview, and future cook ingestion — binary format brings no benefit at v0.

### 2.2 Data Model and JSON IO Placement — Split Runtime Model from Tool Serialization

**Decision**: Put manifest data types plus runtime-safe validation/registration helpers in `engine/resource/asset_manifest.h/.cpp`. Put JSON parse/write functions in a separate tool-side `duct_asset_manifest_io` library, not in `duct_resource` and not inside importer core.

**Rationale**:
- The importer (`tools/asset_importer/`) already depends on `duct_resource` PUBLIC, so it can use the shared `AssetManifest` data model without reversing dependencies.
- Runtime code and tests link `duct_resource` and can call `ValidateAssetManifest()` + `RegisterManifestAssets(manifest, registry, virtualRoot)` after a tool/test helper has parsed JSON into the data model.
- Layer rule: `tools/` → `engine/resource/` is valid; `engine/resource/` → `tools/` is forbidden.
- nlohmann-json is a PRIVATE dependency of `duct_asset_manifest_io`. It must not be linked into `duct_resource` or `duct_asset_importer_core`, and `<nlohmann/json.hpp>` must not appear under `engine/**` or importer core files.
- This keeps the long-term contract explicit: resource owns "what a manifest means"; tools own "how the manifest is serialized on disk."

### 2.3 Type Identification — TypeName String with v0 Whitelist

**Decision**: Store the stable type name string (e.g., `"duct.resource.MeshResource"`) in JSON, but validate it against an explicit Batch 11 whitelist before registration:

| `kind` | Required `typeName` | Registered type hash |
|--------|---------------------|----------------------|
| `"mesh"` | `ResourceTraits<MeshResource>::GetTypeName()` | `ResourceTraits<MeshResource>::GetTypeHash()` |
| `"material"` | `ResourceTraits<MaterialResource>::GetTypeName()` | `ResourceTraits<MaterialResource>::GetTypeHash()` |
| `"albedo_texture"` | `ResourceTraits<TextureResource>::GetTypeName()` | `ResourceTraits<TextureResource>::GetTypeHash()` |

**Rationale**:
- `DUCT_RESOURCE_TRAITS` macros already define `GetTypeName()` returning these stable strings.
- A human reading `cat model.ductmanifest` can understand `"duct.resource.MeshResource"`. A numeric hash tells them nothing.
- A corrupted manifest must not silently register an unknown `typeName` hash. Registering unknown type hashes creates delayed failures in `ResolveRef<T>()` and is avoidable in v0 because the manifest only supports three resource kinds.
- If a stable name changes (which should be treated as a versioned compatibility break), the manifest parser returns a clear error such as `"Asset entry N: typeName does not match kind 'mesh'"`.

### 2.4 AssetId JSON Encoding — Fixed Hex String

**Decision**: AssetIds are serialized as fixed-width 32-character uppercase hexadecimal strings:

```json
"assetId": "0123456789ABCDEF1122334455667788"
```

The first 16 hex digits encode `AssetId::hi`; the last 16 encode `AssetId::lo`.

**Rationale**:
- JSON numeric `uint64_t` values are accepted by nlohmann-json, but many JSON tools and JavaScript-based viewers round integers above 2^53. This is exactly the kind of long-term tooling debt a manifest format should avoid.
- The importer already reports AssetIds as 32 hex digits, so the manifest uses the same human-inspectable representation.
- Parsing fixed-length hex strings is small, deterministic, and covered by unit tests. No custom full JSON parser is introduced.

### 2.5 Path Model — Manifest-Relative Path + VFS Root at Registration

**Decision**: Manifest `path` values are **manifest-relative asset paths** such as `"model.ductmesh"` or `"subdir/model_0.ducttexture"`, not final VFS keys. Registration composes them with a caller-provided VFS root:

```cpp
RegisterManifestAssets(manifest, registry, "/assets");
// "model.ductmesh" registers as "/assets/model.ductmesh"
```

The manifest parser enforces relative path hygiene: no absolute paths, no `..` traversal, no backslashes, no empty components. `RegisterManifestAssets()` validates the VFS root and produces normalized VFS keys with a leading slash. Full filesystem-level security (symlink checks, canonicalization, existence verification) happens in VFS at load time, not in the manifest parser.

**Rationale**:
- The importer cannot know whether the consumer will mount the directory at `"/assets"`, `"/imported"`, `"/test"`, or another root. Baking that root into the manifest would make the file less portable.
- `AssetRegistry` stores paths later passed to `ResourceRegistry::Load<T>()` and `ResolveRef<T>()`, so it must receive final VFS keys, not bare filenames.
- The manifest parser's job is to reject structurally invalid relative paths. The registration helper's job is to join a valid VFS root and a valid manifest-relative path.
- 10BC's `ResolveTextureUriToFile` operates on real filesystem paths (it resolves a URI to a physical file to load pixels from it). The manifest operates at the VFS abstraction layer, not the filesystem layer. The security properties are different — and both layers are needed.

### 2.6 AssetId — Historical MakeImportedAssetId Plan

**Historical decision**: The original Batch 11 plan used `MakeImportedAssetId(outputPath, kind, slot)` to compute imported-output AssetIds. This route is superseded. Current code uses `duct_asset_database` and canonical UUID AssetIds for generated assets.

**Rationale**:
- Historical only: `MakeImportedAssetId` was deterministic, but it must not be reintroduced for current project-stable identity.
- The manifest is produced by the importer in the same process, using the same helper function. There is no consistency risk at manifest-write time.
- Project-managed assets need rename/move-stable identities. A path-derived imported-output ID is acceptable for v0 loose imported files and tests, but it must not be documented as the final project asset identity model.
- A future Project Asset Database can either adopt an imported-output ID for temporary preview/import-cache entries or allocate a stable ProjectAssetId and rewrite/import-cook references from imported-output IDs to project IDs.
- If a future batch changes ID computation or introduces project-owned IDs, the manifest format version and Project Asset Database mapping control compatibility.

### 2.7 Dependencies — Manifest and Material Sidecar Must Agree

**Decision**: Include a `dependencies[]` section as the user requested, and require importer output verification to prove it matches the produced `.ductmaterial` references. `RegisterManifestAssets()` still does not load binary resource files, but the importer/integration tests must reject or fail any manifest/material divergence.

**Rationale**:
- `.ductmaterial` already stores the albedo texture reference as `MaterialResource::GetAlbedoMap().assetId`. The manifest dependency duplicates this information, which creates a theoretical consistency risk.
- However, the manifest's purpose is to answer "what depends on what" without loading binary files. This enables tooling (dependency graph visualization, load-order optimization, asset database queries) to work without deserializing every resource.
- The right contract is not "trust that two files probably match"; it is "derive both from the same importer-side material slot data and test the serialized outputs against each other."
- For v0, `BuildImportManifest()` builds dependencies from the same slot result that writes `.ductmaterial`. The importer integration test then parses the manifest, loads the produced `.ductmaterial`, and asserts `material.GetAlbedoMap().assetId` equals the manifest dependency `toAssetId` for the matching material entry.
- `RegisterManifestAssets()` validates only manifest-internal structure: dependency endpoints exist, `usage` is exactly `"albedo"`, and the shape is material → albedo_texture. It intentionally does not read `.ductmaterial`; cross-file consistency is an importer-output correctness requirement, not a runtime registry side effect.

### 2.8 Loader Semantics — Register Only, No Auto-Load

**Decision**: `RegisterManifestAssets(manifest, registry, virtualRoot)` iterates manifest entries, resolves each v0 type via the whitelist, joins `virtualRoot + entry.path`, and calls `registry.RegisterAsset(assetId, vfsPath, typeHash)` for each. It does **not** call `ResourceRegistry::Load<T>()`. Actual resource loading remains the caller's responsibility, via the existing `Load<T>(path)` path.

**Rationale**:
- Keeps the manifest loader simple and predictable.
- The caller controls load order, error handling, and which resources to eagerly load.
- AssetRegistry registration is cheap (hash-map insert). Resource loading involves VFS reads and binary deserialization — mixing these concerns would make the loader harder to reason about.
- Passing `virtualRoot` makes the portability boundary explicit. A manifest can move with its sidecars; the consumer decides where that directory is mounted.

### 2.9 Project-Managed Asset Compatibility

**Decision**: `.ductmanifest` is the importer output contract, not the project asset database. It records one import result: produced intermediate resources, their imported-output AssetIds, manifest-relative paths, type names, root mesh, and direct import-discovered dependencies. Future project management owns stable project identity, source-file indexing, import settings, dirty/reimport state, dependency graph indexing, cook selection, and package layout.

**Long-term layering**:

| Layer | Owner | Persistent identity | Owns |
|-------|-------|---------------------|------|
| Source content | Project workspace | Project path + future ProjectAssetId | User-authored `.gltf`, `.png`, `.fbx`, scene/source files |
| Import result manifest | Importer/tool IO | Imported-output AssetIds | Produced `.ductmesh`/`.ducttexture`/`.ductmaterial`, direct dependencies, relative output paths |
| Project Asset Database | Future editor/project tooling | Stable ProjectAssetId | Source path mapping, import settings hash, output manifest links, tags/folders, rename/move stability, dependency index |
| Cook graph | Future `duct-cook` | ProjectAssetId dependency closure | Platform transforms, project ID remap, bundle membership, incremental cook state |
| Runtime package | Future `duct-pack` / runtime VFS | Runtime/cooked IDs derived from ProjectAssetId | `.ductbundle` resource table and dependency table |

**Rules to prevent future technical debt**:
- Do not put project metadata into `.ductmanifest`: no tags, editor folders, import UI state, source-control status, package rules, or user-facing asset names.
- Do not make `MakeImportedAssetId(outputPath, kind, slot)` the project identity contract. Treat it as an imported-output identity domain for this import result.
- Do not require future editor/cook code to depend on `duct_asset_importer_core`. Shared JSON IO lives in `duct_asset_manifest_io`; importer core only produces the in-memory `AssetManifest`.
- Future Project Asset Database ingestion should read `.ductmanifest`, allocate or look up stable ProjectAssetIds, then record a mapping from imported-output AssetId → ProjectAssetId for that source asset's outputs.
- Future cook may rewrite resource references from imported-output AssetIds to ProjectAssetIds/cooked IDs before writing bundles. Batch 11 must not assume `.ductmaterial` v0 bytes are the final packaged identity representation.
- `RegisterManifestAssets()` remains useful for tests, editor preview, and loose-file development loading. Shipping runtime should continue toward the architecture-doc direction: cooked `.ductbundle` consumption rather than JSON manifest parsing in runtime.

**Future batch boundary**: Project-managed asset work should be a separate Project Asset Database batch, not an expansion of Batch 11. That batch should define project files, stable ID allocation, source-path rename handling, import settings hashing, manifest ingestion, reimport invalidation, dependency graph queries, and cook graph input.

### 2.10 Scope Boundary

| In Scope | Out of Scope |
|----------|-------------|
| `.ductmanifest` JSON format v0 | Persistent AssetDatabase |
| Importer writes manifest alongside sidecars | Editor asset browser |
| Runtime-safe manifest data model + validation in duct_resource | Bundle/package system |
| Tool-side `duct_asset_manifest_io` JSON IO (`ParseManifestFromJson` / `WriteManifestToJson`) | Runtime JSON parsing dependency |
| `RegisterManifestAssets` — virtual-root path/type registration only | Hot reload |
| Unit tests for manifest parser/validator | Async loading |
| Integration tests for importer manifest output | Scene file auto-reference |
| E2E CPU: importer → manifest → register → `Load<T>` | PBR texture slot expansion |
| Include boundary enforcement for tool-only nlohmann-json | Golden image rendering tests |
| | Automatic scene assembly from manifest |
| | Incremental manifest updates |
| | Project-level stable ID allocation / rename tracking |
| | Import settings database / dirty reimport tracking |
| | Cook graph / bundle layout decisions |
| | GPU-level E2E (SceneRenderer draw command) — done by existing 10BC tests, not duplicated here |

## 3. .ductmanifest v0 Format

### 3.1 JSON Schema

```json
{
  "manifestVersion": 1,
  "rootMeshAssetId": "0123456789ABCDEF1122334455667788",
  "assets": [
    {
      "assetId": "0123456789ABCDEF1122334455667788",
      "typeName": "duct.resource.MeshResource",
      "path": "model.ductmesh",
      "kind": "mesh",
      "slot": 0
    },
    {
      "assetId": "11111111111111112222222222222222",
      "typeName": "duct.resource.TextureResource",
      "path": "model_0.ducttexture",
      "kind": "albedo_texture",
      "slot": 0
    },
    {
      "assetId": "33333333333333334444444444444444",
      "typeName": "duct.resource.MaterialResource",
      "path": "model_0.ductmaterial",
      "kind": "material",
      "slot": 0
    }
  ],
  "dependencies": [
    {
      "fromAssetId": "33333333333333334444444444444444",
      "toAssetId":   "11111111111111112222222222222222",
      "usage": "albedo"
    }
  ]
}
```

### 3.2 Field Definitions

| Field | Type | Required | Description |
|-------|------|----------|-------------|
| `manifestVersion` | uint32 | Yes | Historical Batch 11 value was 1; current `.ductmanifest` is v2. Reject unknown versions. |
| `rootMeshAssetId` | string | Yes | Historical Batch 11 used 32-char hex; current v2 uses canonical UUID strings. For v0 mesh import, this is non-null and must reference a mesh entry. |
| `assets[]` | array | Yes | Must contain at least 1 entry. |
| `assets[].assetId` | string | Yes | Historical Batch 11 used 32-char hex; current v2 uses canonical UUID strings. Must be non-null. |
| `assets[].typeName` | string | Yes | Stable type name. Must match the v0 `kind` whitelist. |
| `assets[].path` | string | Yes | Manifest-relative path. Non-empty. Reject absolute paths, `..` segments, backslashes, empty components. |
| `assets[].kind` | string | Yes | One of: `"mesh"`, `"material"`, `"albedo_texture"`. |
| `assets[].slot` | uint32 | Yes | Output slot index for this `kind`. Reject negative values, floats, and values above `std::numeric_limits<std::uint32_t>::max()`. For v0 mesh import: mesh slot is 0; material/texture slots match the mesh's material-slot numbering. Current identity also keys the generated output path in `duct_asset_database`. |
| `dependencies[]` | array | No | May be empty. If the JSON field is missing or null, defaults to empty array. |
| `dependencies[].fromAssetId` | string | Yes | AssetId string for the active manifest version. Must reference an existing assetId in `assets[]`. |
| `dependencies[].toAssetId` | string | Yes | AssetId string for the active manifest version. Must reference an existing assetId in `assets[]`. Must not equal `fromAssetId`. |
| `dependencies[].usage` | string | Yes | Must be `"albedo"` in v0. |

### 3.3 Validation Rules (ParseManifestFromJson + ValidateAssetManifest)

Executed in order. First failure returns the error. JSON type checks happen in the tool-side parser; structural checks that can be expressed on `AssetManifest` also run in `duct::resource::ValidateAssetManifest()`.

Parser note (forward compatibility): ignore unknown object fields at the top level and inside `assets[]`/`dependencies[]`. Only read and validate fields listed in §3.2.

1. Input data is valid UTF-8 JSON → `Err(InvalidData, "Manifest is not valid JSON: ...")`
2. `manifestVersion` field is present and is an unsigned integer → `Err(InvalidData, "Missing or invalid manifest version")`. Reject non-integer types (string, float, boolean, null, array, object).
3. Historical Batch 11 required `manifestVersion == 1`; current code requires v2 → `Err(InvalidData, "Unsupported manifest version: N")`
4. `assets` is present and is a JSON array → `Err(InvalidData, "Missing or invalid assets array")`. Reject non-array types.
5. `assets` is non-empty → `Err(InvalidData, "Manifest must contain at least one asset")`
6. `rootMeshAssetId` is present and is a valid AssetId string for the active manifest version → `Err(InvalidData, "Missing or invalid rootMeshAssetId")`. If non-null, it must reference an existing `assets[]` entry whose `kind` is `"mesh"` and whose `typeName` equals `ResourceTraits<MeshResource>::GetTypeName()` → `Err(InvalidData, "rootMeshAssetId must reference a mesh asset")`.
7. `dependencies` field: if present and not null, must be a JSON array → `Err(InvalidData, "dependencies must be an array")`. If absent or null, default to empty dependencies.
8. For each asset entry:
   a. Historical Batch 11 expected a 32-character hex `assetId`; current v2 expects a canonical UUID string → `Err(InvalidData, "Asset entry N: missing or invalid assetId")`. Reject numbers, objects, null, wrong length, and malformed characters.
   b. `assetId` is non-null (not all zeroes) → `Err(InvalidData, "Asset entry N: assetId must not be null")`
   c. `typeName` is a non-empty string → `Err(InvalidData, "Asset entry N: typeName must be non-empty")`
   d. `path` is a non-empty string → `Err(InvalidData, "Asset entry N: path must be non-empty")`
   e. `path` does not start with `/` or `\` → `Err(InvalidData, "Asset entry N: path must be relative")`
   f. `path` components do not include `".."` (component-level check, not substring) → `Err(InvalidData, "Asset entry N: path traversal not allowed")`. Split on `/`, check each component for exact equality to `".."`.
   g. `path` does not contain backslash characters → `Err(InvalidData, "Asset entry N: path must use forward slashes")`
   h. `path` does not contain consecutive `/` or trailing `/` (empty components) → `Err(InvalidData, "Asset entry N: path must not contain empty components")`
   i. `kind` is one of `"mesh"`, `"material"`, `"albedo_texture"` → `Err(InvalidData, "Asset entry N: unknown kind '...'")`
   j. `slot` field is present and is an unsigned integer within `uint32_t` range → `Err(InvalidData, "Asset entry N: missing or invalid slot")`. Reject missing, null, boolean, string, float, negative, object, array, and out-of-range numeric values.
   k. `typeName` matches the required type for `kind` per §2.3 → `Err(InvalidData, "Asset entry N: typeName does not match kind '...'")`
9. No duplicate `assetId` across entries → `Err(InvalidData, "Asset entry N: duplicate assetId")`
10. No duplicate `path` across entries → `Err(InvalidData, "Asset entry N: duplicate path")`
11. No duplicate `(kind, slot)` pairs across entries → `Err(InvalidData, "Asset entry N: duplicate kind/slot")`
12. For each dependency entry:
   a. `fromAssetId` and `toAssetId` are valid AssetId strings for the active manifest version → `Err(InvalidData, "Dependency entry N: missing or invalid assetId")`
   b. `fromAssetId` exists in `assets[]` → `Err(InvalidData, "Dependency entry N: fromAssetId not in assets")`
   c. `toAssetId` exists in `assets[]` → `Err(InvalidData, "Dependency entry N: toAssetId not in assets")`
   d. `fromAssetId != toAssetId` → `Err(InvalidData, "Dependency entry N: self-referencing dependency")`
   e. `usage` is exactly `"albedo"` → `Err(InvalidData, "Dependency entry N: unsupported usage")`
   f. `fromAssetId` entry is `kind == "material"` and `toAssetId` entry is `kind == "albedo_texture"` → `Err(InvalidData, "Dependency entry N: invalid dependency shape")`

### 3.4 WriteManifestToJson Behavior (Tool-Side)

- Historical Batch 11 wrote `"manifestVersion": 1`; current code writes v2.
- Historical Batch 11 wrote AssetIds as uppercase 32-character hex strings. Current code writes canonical UUID strings for `rootMeshAssetId`, `assets[].assetId`, and dependency endpoints.
- Always writes `assets[].slot` as a JSON integer.
- `assets[]` is never empty; caller is responsible for providing at least one entry.
- `dependencies[]` is written even if empty (`[]`).
- Output is compact JSON (no pretty-printing). Output determinism requires the serialization code to insert keys in a fixed order. Use `nlohmann::ordered_json` or consistently insert keys in the same sequence within the writer implementation.
- Ordering note: `WriteManifestToJson` preserves the input vector order for `assets[]` and `dependencies[]`. Importer-side builders should emit deterministic ordering (e.g. mesh first, then stable-sort by `kind` then `slot`; dependencies stable-sort by `fromAssetId`, `usage`, `toAssetId`). Consumers must not depend on ordering for correctness.
- Returns `Err(InvalidData)` if any asset entry has a null AssetId.
- Returns `Err(InvalidData)` if any path is empty.
- Returns `Err(InvalidData)` if any `kind`/`typeName` pair is unsupported or mismatched.
- Calls `duct::resource::ValidateAssetManifest(manifest)` before serializing; invalid manifests must not be written just because they came from C++ objects rather than JSON.

### 3.5 RegisterManifestAssets Behavior

```cpp
auto RegisterManifestAssets(const AssetManifest& manifest,
                            AssetRegistry& registry,
                            std::string_view virtualRoot)
    -> Result<std::size_t>;
```

- Iterates `manifest.assets` in order.
- Validates `virtualRoot` as a VFS root: non-empty, starts with `/`, no backslashes, no `..` components, no empty components except the root path `/`.
- For each entry: resolves the v0 type hash from the `kind`/`typeName` whitelist, joins `virtualRoot` and `entry.path`, then calls `registry.RegisterAsset(entry.assetId, joinedVfsPath, typeHash)`.
- If any `RegisterAsset` call fails, returns that error immediately. Already-registered assets from earlier entries in this manifest remain registered (no rollback).
- If an AssetId is already registered with the same path and typeHash, skip (idempotent success — does not count as an error).
- If an AssetId is already registered with a different path or different typeHash, returns `Err(AlreadyExists, ...)`.
- On success, returns the number of newly registered assets.
- Does **not** validate dependencies against binary resource files.
- Does **not** interact with ResourceRegistry or VFS.
- Expects the caller/tooling layer to have already verified importer-output cross-file consistency where needed.

## 4. Manifest C++ Data Model

### 4.1 asset_manifest.h

```cpp
#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::resource {

struct ManifestEntry {
    duct::core::AssetId assetId{};
    std::string typeName{};   // "duct.resource.MeshResource"
    std::string path{};       // "model.ductmesh" (relative, forward-slash)
    std::string kind{};       // "mesh", "material", "albedo_texture"
    std::uint32_t slot = 0;   // kind-specific output slot
};

struct ManifestDependency {
    duct::core::AssetId fromAssetId{};
    duct::core::AssetId toAssetId{};
    std::string usage{};      // "albedo"
};

struct AssetManifest {
    std::uint32_t manifestVersion = 1; // Historical Batch 11 value; current code uses v2.
    duct::core::AssetId rootMeshAssetId{};  // null = no root mesh
    std::vector<ManifestEntry> assets;
    std::vector<ManifestDependency> dependencies;
};

class AssetRegistry;

/// Validate manifest structure, v0 kind/typeName pairs, paths, root mesh, and dependency shape.
/// Does not parse JSON and does not read binary resource files.
[[nodiscard]] auto ValidateAssetManifest(const AssetManifest& manifest) -> Result<void>;

/// Register all assets from a manifest into an AssetRegistry.
/// Joins manifest-relative paths with virtualRoot, then registers paths and type hashes.
/// Does NOT load resources.
/// Returns the count of newly registered assets (skips already-registered with same data).
/// Idempotent: re-registering the same manifest is safe.
[[nodiscard]] auto RegisterManifestAssets(const AssetManifest& manifest,
                                          AssetRegistry& registry,
                                          std::string_view virtualRoot) -> Result<std::size_t>;

} // namespace duct::resource
```

### 4.2 asset_manifest.cpp — Key Implementation Notes

- Does **not** include `<nlohmann/json.hpp>`.
- Path validation uses component-level checks: `path.starts_with('/')`, split on `/` and check each component for exact equality to `".."`, `path.find('\\')` for backslashes, check for empty components (consecutive `/` or trailing `/`).
- Type validation lives in `asset_manifest.cpp` as a private v0 helper, for example `ResolveManifestTypeHash(kind, typeName)`, and includes only the three v0 resource type headers. Do not register arbitrary `ResourceTypeHash(entry.typeName)` values.
- `ValidateAssetManifest` owns structural checks that are independent of JSON syntax: version, non-empty assets, non-null AssetIds, duplicate IDs, duplicate paths, duplicate kind/slot pairs, root mesh reference, v0 kind/typeName whitelist, dependency endpoint existence, dependency usage, and dependency shape.
- `RegisterManifestAssets` must inspect an already-registered AssetId using `GetPath()` and `GetRegisteredTypeHash()` before deciding idempotent success. Do not call `RegisterAsset()` first and treat every `AlreadyExists` as success; current `AssetRegistry::RegisterAsset()` does not distinguish same-data duplicates from conflicts.
- `RegisterManifestAssets` joins `virtualRoot` and `entry.path` locally. It must register paths with a leading `/` because those strings are later passed to `ResourceRegistry::Load<T>()` / `ResolveRef<T>()`.

### 4.3 Tool-Side Manifest JSON IO

New files in `tools/asset_manifest_io/`:

```cpp
#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/asset_manifest.h"

#include <cstddef>
#include <span>
#include <vector>

namespace duct::asset_manifest_io {

/// Parse a .ductmanifest JSON byte buffer into an AssetManifest.
/// Performs JSON syntax/type validation, then calls duct::resource::ValidateAssetManifest().
[[nodiscard]] auto ParseManifestFromJson(std::span<const std::byte> jsonData)
    -> duct::Result<duct::resource::AssetManifest>;

/// Serialize an AssetManifest to compact JSON bytes.
/// Calls duct::resource::ValidateAssetManifest() before writing.
[[nodiscard]] auto WriteManifestToJson(const duct::resource::AssetManifest& manifest)
    -> duct::Result<std::vector<std::byte>>;

} // namespace duct::asset_manifest_io
```

Implementation notes:
- Historical Batch 11 allowed `<nlohmann/json.hpp>` only in `asset_manifest_json.cpp`. Current code also allows it in `tools/asset_database/asset_database.cpp`; it remains forbidden in engine/runtime/editor/tests, importer core, and public headers.
- `ParseManifestFromJson` uses `nlohmann::json::parse()` with error-handling callback. On parse failure, returns `Err(InvalidData, "Manifest is not valid JSON: <what>")`.
- AssetId parse/write lives in `asset_manifest_json.cpp` as private helpers, for example `ParseAssetIdHex(std::string_view)` and `FormatAssetIdHex(AssetId)`. Parse accepts uppercase or lowercase hex but writer emits uppercase.
- `WriteManifestToJson` builds `nlohmann::ordered_json` or inserts keys deterministically, then calls `dump()`.

## 5. Importer Changes

### 5.1 Manifest Output Path

New helper in `tools/asset_importer/material_asset_output.h`:

```cpp
/// Generate the manifest output path from the mesh output path.
/// Example: "model.ductmesh" → "model.ductmanifest"
[[nodiscard]] auto MakeManifestOutputPath(const std::filesystem::path& meshOutputPath)
    -> std::filesystem::path;
```

Implementation: replaces the extension of the stem, preserving the parent directory:
```cpp
auto MakeManifestOutputPath(const std::filesystem::path& meshOutputPath)
    -> std::filesystem::path {
    auto stem = meshOutputPath.stem().string();
    auto parent = meshOutputPath.parent_path();
    return parent / (stem + ".ductmanifest");
}
```

This function lives alongside `MakeSidecarOutputPath` in `material_asset_output.h` because both are importer-private path derivation helpers. It does NOT belong in `engine/resource/` — path derivation from mesh output path is importer-specific logic.

### 5.2 Manifest Content Assembly

New helper function in `tools/asset_importer/material_asset_output.h`:

```cpp
/// Build the AssetManifest from import result and sidecar asset info.
/// The caller passes the mesh AssetId, sidecar ProducedAssetInfos, and final manifest path.
[[nodiscard]] auto BuildImportManifest(duct::core::AssetId meshAssetId,
                                       const std::vector<ProducedAssetInfo>& sidecarInfos,
                                       const std::filesystem::path& outputMeshPath,
                                       const std::filesystem::path& manifestOutputPath)
    -> duct::Result<duct::resource::AssetManifest>;
```

Implementation sketch:
1. Create a `ManifestEntry` for the mesh:
   - `assetId = meshAssetId` (pre-computed by caller via `MakeImportedAssetId(outputPath, "mesh", 0)`)
   - `typeName = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()` (from `mesh_resource.h`)
   - `path = MakeManifestRelativeAssetPath(outputMeshPath, manifestOutputPath.parent_path())`
   - `kind = "mesh"`
   - `slot = 0`
2. For each `ProducedAssetInfo` in `sidecarInfos`:
    - Create a `ManifestEntry` with the info's assetId, kind, and manifest-relative path
    - Determine `typeName` from the kind using `GetTypeName()`:
      - `"albedo_texture"` → `duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName()`
      - `"material"` → `duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName()`
    - Never hardcode the string literal — always use the ResourceTraits constant so typeName changes propagate automatically.
    - Set `slot = info.slot`
3. Build dependencies: for each material entry, if there's a texture entry for the same slot, add a dependency: `material.assetId → texture.assetId` with `usage = "albedo"`.
4. Set `rootMeshAssetId = meshAssetId`.
5. Historical Batch 11 set `manifestVersion = 1`; current code writes v2.
6. Call `duct::resource::ValidateAssetManifest(manifest)` before returning; propagate the error if validation fails.

Implementation notes:
- Paths stored in the manifest are relative to `manifestOutputPath.parent_path()` (e.g., `"model.ductmesh"`, `"model_0.ducttexture"`, or future `"textures/model_0.ducttexture"`). Use purely lexical path operations (`assetOutputPath.lexically_proximate(manifestDirectory).lexically_normal().generic_string()`) and then run the same manifest path validation. Do not call filesystem-touching helpers like `std::filesystem::relative()` because outputs may not exist yet and import should not depend on the filesystem state beyond preflight. If the computed path is empty, absolute, contains backslashes, or escapes through `..`, return `Err(InvalidPath, ...)`.
- v0 importer outputs mesh, texture, material, and manifest as siblings, so current emitted paths are filenames. That is an implementation outcome, not the format contract.
- Historical Batch 11 AssetIds came from `MakeImportedAssetId`; current code allocates/reuses UUIDs through `duct_asset_database`.
- `BuildImportManifest` does NOT include Assimp API types, Vulkan, or rendering headers. It only needs `AssetManifest` and `ProducedAssetInfo` types.

### 5.3 main.cpp Integration

In `tools/asset_importer/main.cpp`, after collecting sidecar data and before preflight:

```cpp
// Build manifest
// Historical only. Current code asks duct_asset_database for the mesh AssetId.
auto meshAssetId = duct::asset_importer::MakeImportedAssetId(outputPath.string(), "mesh", 0);
auto manifestPath = duct::asset_importer::MakeManifestOutputPath(outputPath);

auto manifestResult = duct::asset_importer::BuildImportManifest(
    meshAssetId, sidecarData.assetInfos, outputPath, manifestPath);
if (manifestResult.IsErr()) {
    std::fprintf(stderr, "Error building manifest [%s]: %s\n",
                 ErrorCodeName(manifestResult.GetError()),
                 std::string(manifestResult.GetMessage()).c_str());
    return 1;
}
auto manifest = std::move(manifestResult).Unwrap();

auto manifestJsonResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
if (manifestJsonResult.IsErr()) {
    std::fprintf(stderr, "Error writing manifest [%s]: %s\n",
                 ErrorCodeName(manifestJsonResult.GetError()),
                 std::string(manifestJsonResult.GetMessage()).c_str());
    return 1;
}

// Add manifest to write plans
WritePlan manifestPlan;
manifestPlan.tempPath = manifestPath;
manifestPlan.tempPath += ".tmp";
manifestPlan.finalPath = manifestPath;
manifestPlan.bytes = std::move(manifestJsonResult).Unwrap();
manifestPlan.label = "manifest";
manifestPlan.slot = 0;
allPlans.push_back(std::move(manifestPlan));
```

The manifest write plan uses the same preflight/temp-file/finalize flow as mesh and sidecar files. No special handling needed — the existing `WritePlan`/`FinalizeState` infrastructure handles it.

The CLI report (`PrintReport`) already prints `ProducedAssetInfo` entries. The manifest path should also be printed so users know it was produced.

## 6. File Changes

### 6.1 New Files

| File | Purpose |
|------|---------|
| `engine/resource/asset_manifest.h` | AssetManifest, ManifestEntry, ManifestDependency types + ValidateAssetManifest / RegisterManifestAssets declarations |
| `engine/resource/asset_manifest.cpp` | Runtime-safe validation, v0 kind/typeName mapping, virtual-root join, and register functions; no JSON dependency |
| `tools/asset_manifest_io/CMakeLists.txt` | Defines `duct_asset_manifest_io`, linked by importer CLI and JSON IO tests |
| `tools/asset_manifest_io/asset_manifest_json.h` | Tool-side ParseManifestFromJson / WriteManifestToJson declarations |
| `tools/asset_manifest_io/asset_manifest_json.cpp` | nlohmann-json parser/writer implementation; calls ValidateAssetManifest before returning/writing |
| `tests/unit/resource/test_asset_manifest.cpp` | Unit tests: manifest data-model validation and RegisterManifestAssets |
| `tests/unit/tools/test_asset_manifest_json.cpp` | Unit tests: manifest JSON parse/write roundtrip, JSON type errors, AssetId hex encoding |
| `tests/unit/tools/test_import_manifest_build.cpp` | Unit tests: BuildImportManifest path relativity, dependency assembly, and validation propagation |
| `tests/integration/tools/test_importer_manifest.cpp` | Integration: importer produces manifest, manifest is valid, manifest loads + registers |

### 6.2 Modified Files

| File | Change |
|------|--------|
| `CMakeLists.txt` | Add `add_subdirectory(tools/asset_manifest_io)` before `tools/asset_importer` so importer can link the IO target |
| `vcpkg.json` | Add `"nlohmann-json"` dependency |
| `engine/resource/CMakeLists.txt` | Add `asset_manifest.h/.cpp`; do not add nlohmann-json linkage |
| `tools/asset_importer/CMakeLists.txt` | Link the importer executable PRIVATE to `duct_asset_manifest_io`; do not link `duct_asset_importer_core` to nlohmann-json |
| `tools/asset_importer/material_asset_output.h` | Add `MakeManifestOutputPath()` and `BuildImportManifest()` declarations |
| `tools/asset_importer/material_asset_output.cpp` | Implement `MakeManifestOutputPath()` and `BuildImportManifest()` |
| `tools/asset_importer/main.cpp` | Assemble manifest from sidecar data, add manifest to write plans, print manifest path in report |
| `tests/unit/resource/CMakeLists.txt` | Register `duct_test_asset_manifest` as `unit` |
| `tests/unit/tools/CMakeLists.txt` | Register `duct_test_asset_manifest_json` and `duct_test_import_manifest_build` as `unit`; link JSON tests to `duct_asset_manifest_io` and builder tests to `duct_asset_importer_core` |
| `tests/integration/tools/CMakeLists.txt` | Register `duct_test_importer_manifest`, link to `duct_asset_manifest_io`, add dependency on `duct_asset_importer`, pass `$<TARGET_FILE:duct_asset_importer>` |
| `tools/check_include_boundaries.py` | Add rules that `nlohmann/json.hpp` may appear only in allowed tool-side implementation files; current allowed files are `tools/asset_manifest_io/asset_manifest_json.cpp` and `tools/asset_database/asset_database.cpp`. It must not appear in public headers, `engine/**`, importer core, runtime/editor apps, rendering, scene, or tests |
| `docs/architecture/02-systems/06-resource.md` | Document .ductmanifest v0 format and manifest loader API; fix stale `.ductmaterial` v0 notes to match `MaterialResource::GetAlbedoMap().assetId` naming |
| `docs/architecture/05-infrastructure/29-tools-cli.md` | Document importer manifest output and `--force` semantics for manifest; fix importer description to reflect it does serialize `MaterialResource`/`TextureResource` sidecars (but still does not create AssetRegistry records, bundles, or UI state) |
| `docs/architecture/05-infrastructure/module-registry.md` | Document `duct_asset_manifest_io` as a tool-side IO target with PRIVATE nlohmann_json; `duct_resource` and `duct_asset_importer_core` remain JSON-free |
| `docs/architecture/05-infrastructure/28-testing.md` | Update only if this file still maintains exact CTest counts; otherwise do not churn count-only docs |

### 6.3 NOT Modified

- `engine/resource/asset_registry.*` — RegisterAsset API is already sufficient
- `engine/resource/resource_registry.*` — Load path unchanged
- `engine/resource/resource_traits.h` — type hashing unchanged
- `engine/resource/resource_types/*` — resource binary formats unchanged
- `engine/core/identity/asset_id.h` — AssetId unchanged
- `engine/core/error/error_code.h` — all needed codes exist
- `engine/rendering/` — no rendering changes
- `engine/scene/` — no scene changes
- `engine/ecs/` — no ECS changes
- `runtime-app/` — no runtime changes
- `editor-app/` — no editor changes
- `shaders/` — no shader changes
- `tools/asset_importer/imported_asset_ids.*` — historical only; deleted by the project-stable GUID/asset-database migration
- `tools/asset_importer/texture_decode.*` — unchanged
- `tools/asset_importer/mesh_import.*` — unchanged

## 7. Test Plan

### 7.1 Unit: Manifest data model — `tests/unit/resource/test_asset_manifest.cpp`

Tag: `unit`. Links: `duct_resource`.

Tests construct `AssetManifest` values directly. This keeps `duct_resource` JSON-free and verifies the runtime-safe contract independently of the tool serializer.

| # | Test | Assertions |
|---|------|------------|
| U1 | **Valid mesh-only manifest** | Build AssetManifest with 1 mesh entry, no deps → `ValidateAssetManifest` succeeds |
| U2 | **Valid manifest with deps** | Build manifest with mesh + texture + material + dependency → `ValidateAssetManifest` succeeds and dependency endpoints are accepted |
| U3 | **Valid null root for future manifest kinds** | rootMeshAssetId = null → `ValidateAssetManifest` succeeds; importer tests still require a non-null mesh root in v0 output |
| U4 | **Bad version rejected** | `manifestVersion = 99` → `Err(InvalidData)` with "Unsupported manifest version" |
| U5 | **Empty assets rejected** | `assets.empty()` → `Err(InvalidData)` with "at least one asset" |
| U6 | **Null AssetId rejected** | Asset entry with null AssetId → `Err(InvalidData)` with "must not be null" |
| U7 | **Root must exist** | non-null `rootMeshAssetId` not present in assets → `Err(InvalidData)` with "references unknown" |
| U8 | **Root must reference mesh** | rootMeshAssetId references an existing material or texture asset → `Err(InvalidData)` with "rootMeshAssetId must reference a mesh asset" |
| U9 | **Duplicate AssetId rejected** | Two asset entries with same AssetId → `Err(InvalidData)` with "duplicate" |
| U10 | **Duplicate path rejected** | Two asset entries with different AssetIds but identical `path` → `Err(InvalidData)` with "duplicate path" |
| U11 | **Empty typeName rejected** | Asset entry with `typeName = ""` → `Err(InvalidData)` with "non-empty" |
| U12 | **Empty path rejected** | Asset entry with `path = ""` → `Err(InvalidData)` with "non-empty" |
| U13 | **Absolute path rejected** | Asset entry with `path = "/etc/model.ductmesh"` → `Err(InvalidData)` with "relative" |
| U14 | **Path traversal rejected (component check)** | Asset entry with `path = "../model.ductmesh"` → `Err(InvalidData)` with "traversal"; also test `"sub/../model.ductmesh"` and ensure `"model_v2..0.ductmesh"` is **not** falsely rejected |
| U15 | **Backslash in path rejected** | Asset entry with `path = "sub\\model.ductmesh"` → `Err(InvalidData)` with "forward slashes" |
| U16 | **Empty path components rejected** | Asset entry with `path = "model//mesh.ductmesh"` or trailing slash → `Err(InvalidData)` with "empty components" |
| U17 | **Unknown kind rejected** | Asset entry with `kind = "audio"` → `Err(InvalidData)` with "unknown kind" |
| U18 | **Unknown typeName rejected** | Asset entry with known kind but unknown `typeName` → `Err(InvalidData)` with "typeName" |
| U19 | **Kind/type mismatch rejected** | `kind = "mesh"` with `MaterialResource` typeName → `Err(InvalidData)` with "does not match kind" |
| U19b | **Duplicate kind/slot rejected** | Two asset entries with the same `kind` and `slot` but different assetId/path → `Err(InvalidData)` with "duplicate kind/slot" |
| U20 | **Dependency fromAssetId not in assets** | Dependency references non-existent fromId → `Err(InvalidData)` with "not in assets" |
| U21 | **Dependency toAssetId not in assets** | Dependency references non-existent toId → `Err(InvalidData)` with "not in assets" |
| U22 | **Self-dependency rejected** | fromAssetId == toAssetId → `Err(InvalidData)` with "self-referencing" |
| U23 | **Unsupported dependency usage rejected** | Dependency usage `"normal"` in v0 → `Err(InvalidData)` with "unsupported usage" |
| U24 | **Invalid dependency shape rejected** | Dependency from mesh to texture or material to mesh → `Err(InvalidData)` with "invalid dependency shape" |
| U25 | **RegisterManifestAssets populates registry under VFS root** | Valid manifest → `RegisterManifestAssets(manifest, registry, "/assets")` → registry.GetEntryCount() == N, GetPath returns `/assets/<manifest path>`, GetRegisteredTypeHash returns v0 whitelist hashes |
| U26 | **Idempotent re-registration** | First RegisterManifestAssets returns count N, second call with same `virtualRoot` returns count 0, still succeeds |
| U27 | **Cross-check path/type conflict** | Register asset once via manifest under `/assets`; try same AssetId under `/other` or with mismatched typeName via RegisterManifestAssets → `Err(AlreadyExists)` |
| U28 | **Invalid virtual root rejected** | `RegisterManifestAssets(manifest, registry, "assets")`, `"/assets/../x"`, or `"/assets//x"` → `Err(InvalidPath)` |

### 7.2 Unit: Manifest JSON IO — `tests/unit/tools/test_asset_manifest_json.cpp`

Tag: `unit`. Links: `duct_asset_manifest_io`.

These tests cover the serializer/parser and nlohmann-json type handling. The header for this test is `tools/asset_manifest_io/asset_manifest_json.h`; it must not include `<nlohmann/json.hpp>`.

| # | Test | Assertions |
|---|------|------------|
| JU1 | **Roundtrip mesh-only** | Build AssetManifest with 1 mesh entry, no deps → `WriteManifestToJson` → `ParseManifestFromJson` → version=1, assets.size()=1, rootMeshAssetId matches, entry fields including `slot` match |
| JU2 | **Roundtrip with deps** | Build manifest with mesh + texture + material + dependency → write → parse → all 3 entries match including `slot`, dependency present with correct AssetIds |
| JU3 | **Roundtrip null root** | rootMeshAssetId = null → write → parse → rootMeshAssetId.IsNull() |
| JU4 | **Not valid JSON rejected** | Pass `"not json"` bytes → `Err(InvalidData)` with message containing "not valid JSON" |
| JU5 | **Type coercion: string version rejected** | `"manifestVersion": "abc"` (string, not integer) → `Err(InvalidData)` with "invalid manifest version" |
| JU6 | **Type coercion: numeric AssetId rejected** | Asset entry with `"assetId": 123` (number, not string) → `Err(InvalidData)` with "invalid assetId" |
| JU6b | **Missing slot rejected** | Asset entry without `slot` → `Err(InvalidData)` with "invalid slot" |
| JU6c | **Type coercion: slot as string rejected** | Asset entry with `"slot": "0"` (string, not integer) → `Err(InvalidData)` with "invalid slot" |
| JU6d | **Out-of-range slot rejected** | Asset entry with negative, float, or value above `uint32_t` max → `Err(InvalidData)` with "invalid slot" |
| JU7 | **Type coercion: assets as integer rejected** | `"assets": 42` (integer, not array) → `Err(InvalidData)` with "invalid assets array" |
| JU8 | **Missing version rejected** | JSON with no `manifestVersion` field → `Err(InvalidData)` |
| JU9 | **Missing assets rejected** | JSON with no `assets` field → `Err(InvalidData)` |
| JU10 | **Missing dependencies defaults to empty** | Manifest JSON with no `dependencies` field → parse succeeds, `dependencies` is empty vector |
| JU11 | **Malformed hex AssetId rejected** | Asset entry with wrong length or non-hex character → `Err(InvalidData)` with "invalid assetId" |
| JU12 | **Writer emits stable scalar fields** | Written JSON contains 32 uppercase hex characters for every AssetId field, never emits numeric AssetId values, and emits `slot` as a JSON integer |
| JU13 | **Unknown fields ignored** | Extra top-level, asset-entry, or dependency-entry object fields do not fail parsing and are not preserved in the parsed `AssetManifest` |

### 7.3 Unit: Import manifest builder — `tests/unit/tools/test_import_manifest_build.cpp`

Tag: `unit`. Links: `duct_asset_importer_core`.

These tests construct `ProducedAssetInfo` values directly and call `BuildImportManifest()`.

| # | Test | Assertions |
|---|------|------------|
| BU1 | **Sibling outputs become filenames** | mesh, texture, material, and manifest in the same directory → manifest paths are `"model.ductmesh"`, `"model_0.ducttexture"`, `"model_0.ductmaterial"` |
| BU2 | **Subdirectory paths stay manifest-relative** | asset output under a child directory of the manifest directory → manifest path uses forward-slash relative form such as `"textures/model_0.ducttexture"` |
| BU3 | **Escaping paths rejected** | asset output outside the manifest directory produces a relative path containing `..` → `Err(InvalidPath)` |
| BU4 | **Slots propagated to entries** | sidecar ProducedAssetInfo `slot` values are copied into `ManifestEntry.slot` |
| BU5 | **Dependencies assembled by matching slots** | material and albedo texture with the same slot produce exactly one `usage = "albedo"` dependency from material AssetId to texture AssetId |
| BU6 | **Validation errors propagate** | unsupported ProducedAssetInfo kind or duplicate path causes `BuildImportManifest()` to return the `ValidateAssetManifest()` error |

### 7.4 Integration: Importer manifest output — `tests/integration/tools/test_importer_manifest.cpp`

Tag: `integration;tools`. Links: `duct_asset_importer_core`, `duct_asset_manifest_io`. Receives `$<TARGET_FILE:duct_asset_importer>` as argv[1].

Reuses test helper patterns from `test_importer_textured_material.cpp`:
- `CreateTempDir()` / `RemoveTempDir()`
- `WriteMinimalBmp()` / `WriteMinimalGlbWithTexture()` / `WriteMinimalGlbNoTexture()`
- `RunImporter()` (spawns importer process)
- `ReadBinaryFile()`

| # | Test | Assertions |
|---|------|------------|
| I1 | **Importer produces manifest** | Run importer on minimal glb with texture → exit 0 → `.ductmanifest` file exists alongside `.ductmesh`/`.ducttexture`/`.ductmaterial` |
| I2 | **Manifest parses successfully** | Read `.ductmanifest` → `duct::asset_manifest_io::ParseManifestFromJson` → IsOk, version=1 |
| I3 | **Manifest contains all expected assets** | Parsed manifest has 3 entries (mesh, albedo_texture, material) with correct kinds, required `slot` values, and non-null AssetIds |
| I4 | **Mesh AssetId matches project asset database** | Mesh entry has `slot == 0`, and AssetId matches the `duct_asset_database` mesh record |
| I5 | **Texture AssetId matches project asset database** | Texture entry has `slot == 0`, and AssetId matches the `duct_asset_database` texture record |
| I6 | **Material AssetId matches project asset database** | Material entry has `slot == 0`, and AssetId matches the `duct_asset_database` material record |
| I7 | **All paths are manifest-relative** | Every `entry.path` is relative, uses `/`, has no `..`, no `\`, and no empty components. For the current sibling-output importer, entries are plain filenames, but the format allows child subdirectories. |
| I8 | **Dependency links material to texture** | `dependencies[]` contains exactly 1 entry: fromAssetId == material AssetId, toAssetId == texture AssetId, usage == "albedo" |
| I9 | **Manifest dependency matches material sidecar** | Read produced `.ductmaterial` bytes → `ResourceTraits<MaterialResource>::LoadFromBytes()` → assert `material.GetAlbedoMap().assetId` equals the manifest dependency `toAssetId` for the matching material entry |
| I10 | **Manifest + AssetRegistry + Load chain** | Parse manifest → `RegisterManifestAssets(manifest, assets, "/assets")` → VFS mount temp dir at `/assets` → `resources.Load<MeshResource>("/assets/model.ductmesh")` + `Load<TextureResource>` + `Load<MaterialResource>` using registered paths all succeed |
| I11 | **No-texture material → no dependency, null texture AssetId** | Import glb with material but no texture URI → manifest has mesh + material entries (2 total), material entry typeName is MaterialResource, dependencies is empty array; loaded `.ductmaterial` has `material.GetAlbedoMap().assetId.IsNull()` |
| I12 | **--force overwrites manifest** | Pre-create `.ductmanifest` with junk → importer with `--force` → all outputs replaced with valid data |
| I13 | **Existing manifest rejected without --force** | Pre-create `.ductmanifest` with junk → importer without `--force` → exit non-zero, old manifest content preserved |
| I14 | **Empty dependencies when no textures** | Import glb with no materials at all → manifest has 1 asset (mesh), `dependencies` is `[]` |

## 8. Stop Points

### Stop 1 — Manifest Data Model + Tool JSON IO (unit-test verifiable)
- `engine/resource/asset_manifest.h/.cpp` implemented
- `ValidateAssetManifest` and `RegisterManifestAssets` functional in `duct_resource`
- `tools/asset_manifest_io/asset_manifest_json.h/.cpp` implements `ParseManifestFromJson` and `WriteManifestToJson`
- `BuildImportManifest` returns `duct::Result<AssetManifest>` and validates manifest-relative paths against the final manifest directory
- All unit tests pass (`duct_test_asset_manifest`, `duct_test_asset_manifest_json`, `duct_test_import_manifest_build`)
- nlohmann-json added to vcpkg.json, CMake configured with PRIVATE linkage in `duct_asset_manifest_io`
- **Stop condition**: builds and all unit tests pass; no CLI write-path integration yet

### Stop 2 — Importer Manifest Output (integration-test verifiable)
- `MakeManifestOutputPath` and `BuildImportManifest` wired into importer CLI output
- `BuildImportManifest` derives dependency entries from the same material slot data used to write `.ductmaterial`
- `main.cpp` writes `.ductmanifest` alongside other outputs with preflight/temp-file/finalize semantics
- All integration tests pass (`duct_test_importer_manifest`)
- Integration verifies manifest dependency data matches the serialized `.ductmaterial` albedo AssetId
- **Stop condition**: real `.gltf/.glb` → importer → `.ductmanifest` on disk alongside other outputs

### Stop 3 — E2E Verification & Docs
- Importer → manifest → `ParseManifestFromJson` → `RegisterManifestAssets(manifest, assets, "/assets")` → VFS mount `/assets` → `resources.Load<MeshResource>()` + `Load<TextureResource>()` + `Load<MaterialResource>()` all succeed through the registered VFS paths (validated in integration test I10, CPU-only, no SceneRenderer)
- `tools/check_include_boundaries.py --root .` passes
- Confirm `rg -n 'nlohmann/json.hpp' engine runtime-app editor-app tests tools` reports only allowed tool-side implementation files (`tools/asset_manifest_io/asset_manifest_json.cpp` and `tools/asset_database/asset_database.cpp`)
- Docs updated
- CI: `ctest -L unit` and `ctest -L integration -LE "gpu|window|vulkan"` pass

## 9. Stop Conditions

- If `nlohmann-json` vcpkg port is not found via `find_package(nlohmann_json CONFIG REQUIRED)`, stop and diagnose the port
- If local `debug-vcpkg` / `debug-vcpkg-nmake` configure cannot find `nlohmann-json`, verify explicit `vcpkg install` step first; do not work around by vendoring the header
- If `nlohmann/json.hpp` appears outside allowed tool-side implementation files (`tools/asset_manifest_io/asset_manifest_json.cpp` and `tools/asset_database/asset_database.cpp`) → stop, fix the dependency leak
- If `engine/resource/CMakeLists.txt` links `nlohmann_json::nlohmann_json` → stop, JSON leaked into runtime resource code
- If `tools/asset_importer/CMakeLists.txt` links `duct_asset_importer_core` to `nlohmann_json::nlohmann_json` → stop, JSON leaked into importer core instead of the manifest IO target
- If `tools/asset_manifest_io/asset_manifest_json.h` includes `<nlohmann/json.hpp>` → stop, the tool JSON dependency leaked into public headers
- If manifest dependencies cannot be cross-checked against the produced `.ductmaterial` albedo AssetId in integration tests → stop and fix the importer data flow instead of accepting duplicated inconsistent metadata
- Historical Batch 11 required manifest AssetIds to match `MakeImportedAssetId`; current code must instead match the canonical UUIDs allocated by `duct_asset_database`
- If `BuildImportManifest()` computes paths with `.filename()` instead of manifest-directory-relative paths → stop, the path contract has been narrowed accidentally
- If an asset output outside the manifest directory is accepted into `assets[].path` with `..` traversal → stop, fix manifest-relative path generation
- If manifest registration produces paths without a leading `/` or paths that do not resolve under the caller-provided VFS root → stop, fix `RegisterManifestAssets`
- If any manifest test requires a persistent AssetRegistry file → stop and split a registry-persistence batch
- If implementation starts adding project metadata, stable ProjectAssetId allocation, import settings, dirty/reimport state, or package rules to `.ductmanifest` → stop and split a Project Asset Database batch
- If docs or code describe `MakeImportedAssetId(outputPath, kind, slot)` as rename-stable project identity → stop; it is only the Batch 11 imported-output ID domain
- If a consumer needs automatic resource loading from manifest → stop, that's a separate batch (RegisterManifestAssets is intentionally registration-only)

## 10. Verification Commands

```powershell
# Prerequisite: restore nlohmann-json after adding it to vcpkg.json
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows

# Configure + build (targeted for Stop 1)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_asset_manifest duct_test_asset_manifest_json duct_test_import_manifest_build

# Stop 1: unit tests
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R "duct_test_(asset_manifest|asset_manifest_json|import_manifest_build)$" --output-on-failure

# Stop 2: integration tests (after importer changes)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_importer_manifest
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R duct_test_importer_manifest --output-on-failure

# Stop 3: full unit + non-GPU integration
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan" --output-on-failure

# Include boundary check
python tools\check_include_boundaries.py --root .

# Confirm nlohmann-json stays tool-only and implementation-only
rg -n "nlohmann/json\.hpp" engine runtime-app editor-app tests tools
# Expected current code: tools/asset_manifest_io/asset_manifest_json.cpp and tools/asset_database/asset_database.cpp

# Manual smoke
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --input BoxTextured.gltf --output BoxTextured.ductmesh
# Expect: BoxTextured.ductmesh + BoxTextured_0.ducttexture + BoxTextured_0.ductmaterial + BoxTextured.ductmanifest
# Verify manifest: type BoxTextured.ductmanifest (should be readable JSON)
```

## 11. Change Log

| Date | Change |
|------|--------|
| 2026-05-06 | Initial Batch 11 plan — Asset Manifest / Scene Asset Load v0 |
| 2026-05-06 | Review hardening R1 — reframed scope as imported asset registration, not automatic scene assembly; added direction check and clarified long-term sequencing before scene/editor work |
| 2026-05-06 | Review hardening R2 — changed AssetId JSON encoding from uint64 numbers to fixed 32-char hex strings to avoid JSON precision debt; added v0 kind/typeName whitelist and dependency-shape validation |
| 2026-05-06 | Review hardening R3 — changed `RegisterManifestAssets` to require caller-provided VFS root and register final VFS keys; added idempotency details, virtual-root tests, duplicate-path validation, and stricter nlohmann-json boundary rules |
| 2026-05-06 | Review hardening R4 — split runtime manifest model from tool-side JSON IO; kept `duct_resource` JSON-free; required importer integration tests to cross-check manifest dependencies against serialized `.ductmaterial` albedo refs |
| 2026-05-06 | Review hardening R5 — corrected MaterialResource albedo-ref API names; changed `BuildImportManifest` to return `Result<AssetManifest>` and generate paths relative to the final manifest directory instead of forcing filename-only paths |
| 2026-05-06 | Review hardening R6 — moved JSON IO out of importer core into standalone `duct_asset_manifest_io` so future cook/editor consumers do not depend on importer internals |
| 2026-05-06 | Review hardening R7 — added project-managed asset compatibility section; clarified imported-output AssetIds are not future rename-stable ProjectAssetIds; kept Project Asset Database/cook/package responsibilities out of Batch 11 |
| 2026-05-06 | Review hardening R8 — added explicit manifest `slot` field, forward-compatible unknown-field handling, corrected pre-read list for new `tools/asset_manifest_io` files, and closed missing-slot JSON tests |
