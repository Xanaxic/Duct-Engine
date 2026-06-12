# Phase 2 Batch 12 — Resource Manifest Consumption & Loading Foundation v0

> Created: 2026-05-07
> Baseline: Batch 11 (Asset Manifest / Imported Asset Registration v0) merged to `main`.
> Goal: Build the engine-side consumption boundary for `.ductmanifest` files and a synchronous loading foundation whose API shape can naturally evolve into async without rework.
>
> **Current correction (2026-05-13):** this historical plan predates `duct_asset_database`.
> `nlohmann-json` is now allowed only in tool-side implementation files for
> `duct_asset_manifest_io` and `duct_asset_database`; it is still forbidden under
> `engine/**`, runtime/editor apps, tests, and importer core.

---

## 0. Problem

Batch 11 solved the **producer** side: the importer writes `.ductmanifest`, and `RegisterManifestAssets()` registers manifest entries into an `AssetRegistry` given a manually-provided `virtualRoot`. The data model (`AssetManifest`, `ManifestEntry`, `ManifestDependency`), validation (`ValidateAssetManifest`), JSON IO (`duct_asset_manifest_io`), and unit/integration tests are all in place.

What's **missing** is the engine-side **consumer** path that connects these pieces together without requiring every caller to hand-wire VFS reads, JSON parsing, validation, virtual-root derivation, and registration. Currently a consumer must:

```cpp
// Manual wiring — every consumer must write this:
auto bytes = vfs.ReadBinary("/assets/model.ductmanifest");
auto manifest = ParseManifestFromJson(bytes);
auto result = RegisterManifestAssets(manifest, registry, "/assets");
// Then separately load each resource by path...
```

This creates several problems:
- **Virtual-root drift**: the manifest's directory and the `virtualRoot` passed to `RegisterManifestAssets` can diverge silently
- **Error recovery gaps**: each step has distinct failure modes (VFS miss, JSON invalid, structure invalid, registration conflict) but they aren't diagnosed as a unified operation
- **No structured result**: consumers don't get back the root mesh AssetId, dependency summary, or registration count
- **Load path fragmentation**: after registration, loading still requires the caller to know which types to use for each AssetId, duplicating information already in the manifest
- **No async evolution path**: current ad-hoc loading has no request abstraction that can later become `QueueLoad(request) → Ticket → Poll(ticket)`

This batch closes those gaps with two tightly-scoped additions:

- **Batch 2 (this plan)**: manifest consumption boundary:
  - `MountAssetManifest()` in `duct_resource` consumes an already-parsed `AssetManifest`, registers all assets, and returns a structured mounted-asset/dependency summary.
  - `LoadAndMountManifest()` in `duct_asset_manifest_io` is a tool/editor/dev convenience that reads JSON from VFS, parses it, derives the asset root, and calls `MountAssetManifest()`.
- **Batch 3 (this plan)**: `LoadResourceNow<T>()` — a typed synchronous load function shaped around `ResourceLoadRequest`, using mounted asset/type information to call the correct `ResourceRegistry::Load<T>()`, with a state model that supports future async extension.

Batch 1 (Manifest Hardening) is already complete. This plan covers Batches 2 and 3.

**Core principle**: this round implements only synchronous paths, but the API surface, error model, and state model must not block future async loading, hot-reload, or Asset DB work.

---

## 1. Current Repo Facts (Relevant to Batches 2-3)

| Area | Current reality |
|------|-----------------|
| **AssetManifest** | `engine/resource/asset_manifest.h/.cpp` — `ManifestAssetKind` (Unknown/Mesh/Material/AlbedoTexture), `ManifestDependencyUsage` (Unknown/Albedo), `ManifestEntry`, `ManifestDependency`, `AssetManifest`, `ValidateAssetManifest()`, `RegisterManifestAssets()` |
| **Manifest JSON IO** | `tools/asset_manifest_io/` — `ParseManifestFromJson()`, `WriteManifestToJson()`. nlohmann-json is PRIVATE to this target. Must not leak into `duct_resource`. |
| **AssetRegistry** | `engine/resource/asset_registry.h/.cpp` — `RegisterAsset(AssetId, vfsPath, typeHash)`, `IsRegistered`, `GetPath`, `GetRegisteredTypeHash`, `Unregister`, `GetEntryCount`. In-memory only. |
| **ResourceRegistry** | `engine/resource/resource_registry.h` — `Load<T>(path)` (VFS read + deserialize), `RegisterLoaded<T>(path, resource)` (programmatic), `FindLoaded<T>(path)` (weak lookup), `Get<T>(handle)`, `IsValid<T>`, `Unload<T>`. Holds `duct::io::VFS&`. |
| **ResourceBase** | `engine/resource/resource_base.h` — `ResourceState` enum: `NotLoaded`, `Loading` (reserved for async), `Ready`, `Failed`. `GetTypeHash()`, `GetState()`, `GetRefCount()`, `IsReady()`. |
| **ResourceHandle<T>** | `engine/resource/resource_handle.h` — `{index: uint32_t, generation: uint32_t}`. Null sentinel is `{0, 0}`. |
| **ResourceRef<T>** | `engine/resource/resource_ref.h` — `{AssetId assetId, mutable ResourceHandle<T> cachedHandle}`. `cachedHandle` is a weak runtime cache. |
| **ResolveRef<T>** | `engine/resource/resource_ref_resolve.h` — cache-first → FindLoaded → Load fallback. Requires `ResourceRef<T>` (typed context). |
| **VFS** | `engine/core/io/vfs.h` — `Mount(MountDesc{virtualRoot, physicalRoot, priority})`, `ReadBinary(virtualPath)`, `Exists`, `Resolve`. |
| **Importer output** | Sibling outputs: `model.ductmesh`, `model_0.ducttexture`, `model_0.ductmaterial`, `model.ductmanifest`. Manifest paths are manifest-relative (currently filenames since all outputs are siblings). |
| **ResourceTraits** | `GetTypeHash()` returns FNV-1a of stable type name. `GetTypeName()` returns `"duct.resource.MeshResource"` etc. |
| **duct_resource link** | Links only `duct_core`. Does NOT link `duct_asset_manifest_io` (which depends on nlohmann-json). |
| **ErrorCode** | `FileNotFound`, `InvalidData`, `InvalidPath`, `AlreadyExists`, `ResourceNotFound`, `ResourceTypeMismatch`, `ResourceNotLoaded`, `AssetNotFound`, `AssetCorrupted` — all exist. |

### 1.1 Mandatory Pre-Read for Implementation

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/02-systems/06-resource.md`
5. `docs/architecture/05-infrastructure/module-registry.md`
6. `docs/architecture/05-infrastructure/28-testing.md`
7. Current implementation files: `engine/resource/asset_manifest.h/.cpp`, `engine/resource/asset_registry.h/.cpp`, `engine/resource/resource_registry.h`, `engine/resource/resource_base.h`, `engine/resource/resource_handle.h`, `engine/resource/resource_ref.h`, `engine/resource/resource_ref_resolve.h`, `engine/core/io/vfs.h`, `engine/core/error/error_code.h`
8. Tool-side: `tools/asset_manifest_io/asset_manifest_json.h/.cpp`

---

## 2. Architecture — Batch 2: Manifest Mount API

### 2.1 Problem Statement

`RegisterManifestAssets(manifest, registry, virtualRoot)` already works, but it requires the caller to:
1. Read the `.ductmanifest` file from VFS themselves
2. Parse JSON themselves (via `duct_asset_manifest_io`)
3. Determine the `virtualRoot` themselves (typically the manifest's parent directory)
4. Handle errors at each step manually

This fragments the consumption logic across every development consumer (tests, importer validation, editor preview, future cook ingestion). A single entry point that encapsulates the full "read → parse → validate → register → report" pipeline eliminates this fragmentation without making JSON manifest IO a runtime dependency.

### 2.2 Design Decision — Two-Layer Split: Core Mount in duct_resource, VFS+JSON Convenience in duct_asset_manifest_io

**Decision**: Split manifest consumption into two layers:

1. **`engine/resource/asset_manifest.h/.cpp`** (JSON-free, `duct_resource`):
   - `ManifestMountDesc` struct
   - `ManifestMountedAsset`, `ManifestMountedDependency`, and `ManifestMountResult` structs
   - `MountAssetManifest(const AssetManifest&, AssetRegistry&, const ManifestMountDesc&) → Result<ManifestMountResult>` — the core registration logic. Takes an already-parsed `AssetManifest`. Validates `virtualRoot`, resolves type hashes, does conflict preflight, inserts newly registered assets, and builds a `ManifestMountResult`.

2. **`tools/asset_manifest_io/asset_manifest_json.h/.cpp`** (tool/editor/dev convenience; has nlohmann-json, links `duct_resource`):
   - `LoadAndMountManifest(VFS&, AssetRegistry&, std::string_view manifestVfsPath, const ManifestMountDesc* overrideDesc = nullptr) → Result<ManifestMountResult>` — the full VFS-read + JSON-parse + mount pipeline. Reads the manifest from VFS, calls `ParseManifestFromJson`, derives `virtualRoot` from the manifest's VFS parent directory (when no override is provided), then calls `MountAssetManifest`.

**Rationale**:
- `duct_resource` must not link nlohmann-json (layer rule: `engine/**` must not include `<nlohmann/json.hpp>`). All JSON I/O stays in `tools/asset_manifest_io/`.
- `duct_resource` owns the data model (`AssetManifest`) and registration logic (`RegisterManifestAssets`). `MountAssetManifest` is the natural "structured wrapper" around `RegisterManifestAssets`.
- `duct_asset_manifest_io` already owns `ParseManifestFromJson` / `WriteManifestToJson`. Adding `LoadAndMountManifest` consolidates the full "VFS → JSON → Manifest → Registry" pipeline in one target for importer tests, editor tooling, and development-only workflows.
- `duct_runtime` must not link `duct_asset_manifest_io` in this batch. Runtime code that cannot accept a JSON dependency must call `MountAssetManifest` with an already-parsed manifest or wait for the future `.ductbundle`/Asset DB path. This keeps the v0 JSON manifest as a development/importer bridge, not the final runtime asset format.
- `tools/asset_manifest_io` → `duct_resource` → `duct_core` is a valid dependency chain. No circular dependency.

### 2.3 ManifestMountDesc

```cpp
struct ManifestMountDesc {
    /// VFS root under which manifest-relative paths are registered (e.g. "/assets").
    /// Must be non-empty and valid when passed to MountAssetManifest directly
    /// (starts with '/', no backslashes, no "..", no empty components past "/").
    /// In LoadAndMountManifest, when this field is empty the function auto-derives
    /// it from the manifest's parent VFS directory before calling MountAssetManifest.
    std::string virtualRoot{};
    /// If true, re-registering the same AssetId with the same path and typeHash
    /// is treated as success (counted in alreadyPresentCount).
    /// If false, any existing registration for the same AssetId returns AlreadyExists,
    /// even if path and typeHash match.
    bool allowIdempotent = true;
};
```

- `virtualRoot`: dual semantics depending on which function receives it:
  - **`MountAssetManifest`**: must be non-empty and valid. Empty → `Err(InvalidPath)`.
  - **`LoadAndMountManifest`**: if empty, auto-derived from the manifest's parent VFS directory. If non-empty, passed through to `MountAssetManifest` as-is.
- `allowIdempotent`: controls whether re-registering an already-known AssetId with matching path and typeHash is treated as success (true) or `AlreadyExists` error (false). Default true because idempotent mount is the common case.
- **Idempotency scope**: covers only AssetId, VFS path, and typeHash. Changes to manifest dependencies between mounts with the same AssetIds are NOT conflicts; consumers that care about current dependency shape must read `ManifestMountResult::dependencies` from the latest mount call.

### 2.4 ManifestMountResult

```cpp
struct ManifestMountedAsset {
    duct::core::AssetId assetId{};
    ManifestAssetKind kind = ManifestAssetKind::Unknown;
    std::uint32_t slot = 0;
    std::uint64_t typeHash = 0;
    std::string vfsPath{};
    bool newlyRegistered = false;
};

struct ManifestMountedDependency {
    duct::core::AssetId fromAssetId{};
    duct::core::AssetId toAssetId{};
    ManifestDependencyUsage usage = ManifestDependencyUsage::Unknown;
};

struct ManifestMountResult {
    std::size_t registeredCount = 0;       // Newly registered assets.
    std::size_t alreadyPresentCount = 0;   // Skipped idempotent matches.
    duct::core::AssetId rootMeshAssetId{}; // From manifest, may be null.
    std::vector<ManifestMountedAsset> assets;
    std::vector<ManifestMountedDependency> dependencies;
};
```

This gives consumers structured access to "what was just mounted" without needing to re-scan or re-parse the manifest. `assets` is the bridge to Batch 3 and future async loading: each entry has the AssetId, resolved VFS path, kind, slot, typeHash, and whether it was newly registered. `dependencies` exposes the mounted manifest dependency graph so consumers can build preload order, detect material/texture disagreements, and later feed `QueueLoad(span<ResourceLoadRequest>)` without changing the mount API.

Convenience helpers may be added later if repeated filtering becomes noisy, but the v0 result should keep one canonical list rather than parallel `materialAssetIds` / `textureAssetIds` vectors that would need to grow for every future asset kind.

### 2.5 MountAssetManifest Behavior

```cpp
[[nodiscard]] auto MountAssetManifest(const AssetManifest& manifest,
                                      AssetRegistry& registry,
                                      const ManifestMountDesc& desc)
    -> Result<ManifestMountResult>;
```

Logic:
1. Validate `desc.virtualRoot` is non-empty and valid (starts with `/`, no backslashes, no `..`, no empty components past `/`). The root path `"/"` alone is accepted.
2. Call `ValidateAssetManifest(manifest)` unconditionally and propagate any error.
3. For each asset entry, resolve typeHash via the v0 kind→typeName whitelist (same as `RegisterManifestAssets` uses internally).
4. For each asset entry, join `desc.virtualRoot` + `entry.path` → VFS key.
5. Preflight: check for conflicts against the existing `AssetRegistry` state.
   - If `desc.allowIdempotent` is true and the AssetId is already registered with the **same** path and typeHash, mark it as `alreadyPresentCount` (skip registration).
   - If the AssetId is already registered with a **different** path or typeHash, return `Err(AlreadyExists)` regardless of `allowIdempotent`.
   - If `desc.allowIdempotent` is false, ANY existing registration for the AssetId (even same path/typeHash) returns `Err(AlreadyExists)`.
6. Build a registration plan and `ManifestMountResult` from the same pass. Every asset appears in `result.assets`; `newlyRegistered` is true only for entries that will be inserted. Every manifest dependency appears in `result.dependencies`.
7. Insert only planned new entries into `AssetRegistry`.
8. Return `ManifestMountResult`.

**Implementation note — relationship to `RegisterManifestAssets`**: `MountAssetManifest` must not pass a filtered manifest into `RegisterManifestAssets`. A filtered manifest can break root/dependency validation, while passing the full manifest cannot enforce `allowIdempotent = false`. Instead, keep one shared internal helper in `asset_manifest.cpp` that builds a full registration plan from `(manifest, registry, virtualRoot, allowIdempotent)`. `RegisterManifestAssets` can call this helper with `allowIdempotent = true` and return only the newly registered count; `MountAssetManifest` can call the same helper and return the structured summary. If sharing proves too invasive, `MountAssetManifest` may own its final insert loop, but it must not delegate via a filtered manifest.

### 2.6 VFS-Derived Virtual Root (in LoadAndMountManifest)

When `LoadAndMountManifest` is called without an explicit `virtualRoot` override (either `overrideDesc == nullptr` or `overrideDesc->virtualRoot.empty()`), it derives the virtualRoot from the manifest's VFS parent directory:

```
Step 1: Normalize manifestVfsPath using the same rules as `duct::io::VFS` virtual-path normalization:
        - backslash to '/'
        - ensure leading '/'
        - collapse duplicate slashes
        - strip trailing slashes (unless the path is just "/")
Step 2: Find the last '/' in the normalized path.
Step 3: Take everything before the last '/'. If that result is empty, virtualRoot = "/".
Step 4: Validate the normalized manifest path names a file and ends with `.ductmanifest`. If not,
        return `Err(InvalidPath)`.
```

Examples:
| `manifestVfsPath` | Derived `virtualRoot` |
|---|---|
| `/assets/models/model.ductmanifest` | `/assets/models` |
| `/model.ductmanifest` | `/` |
| `/a/b/c/model.ductmanifest` | `/a/b/c` |

Edge cases:
- `manifestVfsPath == "/"` → rejected as invalid (a manifest cannot be at the VFS root with no filename). The caller must provide a real manifest file path.
- `manifestVfsPath == "model.ductmanifest"` (no leading `/`) → treated as VFS root-relative after normalization to `"/model.ductmanifest"`, deriving `"/"`.
- `manifestVfsPath` containing backslashes → normalized before VFS read, matching VFS path behavior.
- `manifestVfsPath` that normalizes to a non-manifest path (e.g. `"/assets/models/"` → `"/assets/models"`) → rejected because it does not end with `.ductmanifest`.

This derivation logic is in `tools/asset_manifest_io/asset_manifest_json.cpp` because it is VFS-path manipulation that only the full-pipeline convenience function needs. The core `MountAssetManifest` always receives an explicit non-empty `virtualRoot`.

### 2.7 Error Semantics

**`LoadAndMountManifest` error table:**

| Scenario | Error Code | Message |
|----------|-----------|---------|
| manifestPath not found in VFS | `FileNotFound` | "Manifest file not found: /path/to/manifest" |
| Empty manifest file (0 bytes) | `InvalidData` | "Manifest JSON must not be empty" |
| JSON parse error | `InvalidData` | "Manifest is not valid JSON: ..." |
| Valid JSON, invalid manifest structure | `InvalidData` | (from ValidateAssetManifest, e.g. "Unsupported manifest version: 99" or "Manifest must contain at least one asset") |
| VFS read error | propagated from VFS | (VFS error message) |
| manifest path does not name a `.ductmanifest` file | `InvalidPath` | "Manifest path must be a .ductmanifest file: /path/to/model.ductmanifest" |

**`MountAssetManifest` error table:**

| Scenario | Error Code | Message |
|----------|-----------|---------|
| Manifest structure invalid | `InvalidData` | (from ValidateAssetManifest) |
| virtualRoot empty | `InvalidPath` | "Virtual root must not be empty" |
| virtualRoot malformed (no leading `/`, backslash, `..`, empty components) | `InvalidPath` | (from ValidateVirtualRoot, e.g. "Virtual root must start with '/'") |
| AssetId conflict — same AssetId, different path | `AlreadyExists` | "Asset is already registered with different path or type hash" |
| AssetId conflict — same AssetId, different typeHash | `AlreadyExists` | Same as above |
| AssetId conflict — `allowIdempotent=false`, same path/typeHash | `AlreadyExists` | "Asset is already registered" |

**`MountAssetManifest` success table:**

| Scenario | Result |
|----------|--------|
| First mount (all new assets) | Ok — `registeredCount == N`, `alreadyPresentCount == 0` |
| Idempotent re-mount (`allowIdempotent=true`, all same path/typeHash) | Ok — `registeredCount == 0`, `alreadyPresentCount == N` |
| Partial re-mount (some new, some already present) | Ok — `registeredCount > 0`, `alreadyPresentCount > 0` |

**`LoadResourceNow<T>` error table:**

| Scenario | Error Code | Message |
|----------|-----------|---------|
| Null AssetId in request | `InvalidData` | "ResourceLoadRequest has null AssetId" |
| `req.expectedTypeHash` doesn't match `ResourceTraits<T>` | `ResourceTypeMismatch` | "ResourceLoadRequest typeHash does not match ResourceTraits<T>" |
| AssetId not registered in AssetRegistry | `AssetNotFound` | (from AssetRegistry::GetRegisteredTypeHash) |
| Registered typeHash doesn't match `ResourceTraits<T>` | `ResourceTypeMismatch` | "Registered asset typeHash does not match ResourceTraits<T>" |
| File not found at registered VFS path | `ResourceNotFound` | "Resource file not found: /path/to/file" |
| File corrupted / LoadFromBytes fails | propagated | (from ResourceTraits<T>::LoadFromBytes) |

---

## 3. Architecture — Batch 3: Load Request Foundation

### 3.1 Problem Statement

After manifest registration, loading individual resources currently uses `ResourceRegistry::Load<T>(path)` or `ResolveRef<T>(ref, assets, resources)`. Both are typed at compile time. But:

1. The manifest carries type information as `typeName` strings and `kind` enums — there's no runtime dispatch from "I know the AssetId and its typeHash" to "call the right `Load<T>`."
2. Consumers that want to preload all resources from a manifest must know at compile time which types to instantiate.
3. There is no `ResourceLoadRequest` abstraction to collect and batch load intents for future async work.
4. There is no explicit request-level state tracking; the existing `ResourceState` is resource-level only.

### 3.2 Design Decision — Typed Load with Async-Shaped Request

**Decision**: Introduce `ResourceLoadRequest` as a structured load descriptor and `LoadResourceNow<T>` as a typed synchronous load function that operates on it. Keep the existing `ResourceState` enum (already has `NotLoaded`, `Loading`, `Ready`, `Failed`) as the authoritative state vocabulary.

**Rationale**:
- `ResourceBase::ResourceState` already defines the exact state enum the user described (`Loading` is reserved for async). Introducing a parallel enum would create confusion and eventual divergence.
- `ResourceLoadRequest` bundles `AssetId` + `expectedTypeHash` as a self-contained load intent. This is the unit of batching for future `QueueLoad(vector<ResourceLoadRequest>)`.
- `LoadResourceNow<T>` is a thin typed wrapper over the existing `AssetRegistry::GetPath` + `ResourceRegistry::Load<T>` path, plus type validation. Its value is not new mechanism but standardized entry point and request shape.
- Making it a template function `LoadResourceNow<T>` rather than type-erased keeps the implementation simple and the type safety at the call site. The manifest's kind→typeHash mapping is resolved at compile time by the caller choosing `T`.

### 3.3 API Design

New header: `engine/resource/resource_load_request.h`

```cpp
#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace duct::resource {

/// A self-contained load intent.
///
/// Carries enough information for the resource system to resolve, validate,
/// and load a single resource. Designed so that future async loading can
/// batch these requests without changing the struct shape.
struct ResourceLoadRequest {
    duct::core::AssetId assetId{};
    std::uint64_t expectedTypeHash = 0;

    /// Construct a request for a specific resource type T.
    /// The returned request has expectedTypeHash == ResourceTraits<T>::GetTypeHash().
    template <typename T>
    [[nodiscard]] static auto For(duct::core::AssetId id) noexcept -> ResourceLoadRequest {
        return {id, ResourceTraits<T>::GetTypeHash()};
    }

    /// Construct a request from MountAssetManifest's mounted-asset summary.
    [[nodiscard]] static auto FromMountedAsset(const ManifestMountedAsset& asset) noexcept
        -> ResourceLoadRequest {
        return {asset.assetId, asset.typeHash};
    }
};

/// Load a resource synchronously via AssetRegistry resolution.
///
/// 1. Validates req.assetId is non-null and typeHash matches ResourceTraits<T>.
/// 2. Looks up the AssetId in AssetRegistry → validates registered typeHash.
/// 3. Gets the VFS path from AssetRegistry.
/// 4. Calls ResourceRegistry::Load<T>(path).
///
/// The returned handle has one strong reference. The caller owns it.
///
/// This is a synchronous v0 implementation. The request shape and state model
/// are intentionally compatible with future QueueLoad/Poll async extension.
template <typename T>
[[nodiscard]] auto LoadResourceNow(ResourceRegistry& resources,
                                   const AssetRegistry& assets,
                                   const ResourceLoadRequest& req)
    -> Result<ResourceHandle<T>>;

} // namespace duct::resource
```

Implementation (in the same header, since it's a template):

```cpp
template <typename T>
auto LoadResourceNow(ResourceRegistry& resources,
                     const AssetRegistry& assets,
                     const ResourceLoadRequest& req)
    -> Result<ResourceHandle<T>> {
    // 1. Validate request basics
    if (req.assetId.IsNull()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::InvalidData,
                                              "ResourceLoadRequest has null AssetId");
    }
    if (req.expectedTypeHash != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(
            ErrorCode::ResourceTypeMismatch,
            "ResourceLoadRequest typeHash does not match ResourceTraits<T>");
    }

    // 2. Look up in AssetRegistry
    auto typeResult = assets.GetRegisteredTypeHash(req.assetId);
    if (!typeResult) {
        return Result<ResourceHandle<T>>::Err(typeResult.GetError(),
                                              std::string(typeResult.GetMessage()));
    }
    if (typeResult.Unwrap() != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(
            ErrorCode::ResourceTypeMismatch,
            "Registered asset typeHash does not match ResourceTraits<T>");
    }

    // 3. Get VFS path
    auto pathResult = assets.GetPath(req.assetId);
    if (!pathResult) {
        return Result<ResourceHandle<T>>::Err(pathResult.GetError(),
                                              std::string(pathResult.GetMessage()));
    }

    // 4. Synchronous load
    return resources.Load<T>(std::move(pathResult).Unwrap());
}
```

### 3.4 Relationship to ResolveRef<T>

| Aspect | `ResolveRef<T>` | `LoadResourceNow<T>` |
|--------|----------------|---------------------|
| Input | `ResourceRef<T>&` (typed, may have cached handle) | `ResourceLoadRequest` (AssetId + typeHash, no cache) |
| Cache | Checks `cachedHandle` first | No cache; always resolves from AssetRegistry |
| Use case | Component field resolution (has a ref, wants the resource) | Bulk/manifest-driven loading (has an AssetId + type, wants a fresh handle) |
| Mutation | Updates `ref.cachedHandle` | Returns handle; caller manages it |
| Async shape | Tied to `ResourceRef<T>`'s mutable cache | Request struct is naturally batchable |

They don't replace each other. `ResolveRef` is for "I have a component field pointing to an asset, get me the resource." `LoadResourceNow` is for "I have a manifest telling me what exists, load specific entries."

### 3.5 State Model for Future Async

The existing `ResourceState` enum in `resource_base.h` already provides the vocabulary:

```
ResourceState::NotLoaded  →  (LoadResourceNow called)
ResourceState::Loading    →  (Reserved for async — synchronous LoadResourceNow jumps to Ready)
ResourceState::Ready      →  (Load completed successfully)
ResourceState::Failed     →  (Load failed, error returned)
```

For future async extension, `Loading` state becomes meaningful:
- `QueueLoad(request)` → resource enters `Loading` state, returns a `ResourceTicket`
- Worker thread does IO/decode
- `Poll(ticket)` → returns current `ResourceState`
- On `Ready`, `Get<T>(handle)` succeeds

The synchronous `LoadResourceNow` skips `Loading` — the resource goes directly from `NotLoaded` to `Ready` (or `Failed`). This is the correct v0 behavior.

---

## 4. File Changes

### 4.1 Batch 2 Files

#### New / Modified in `engine/resource/`

| File | Change |
|------|--------|
| `asset_manifest.h` | Add `ManifestMountDesc`, `ManifestMountedAsset`, `ManifestMountedDependency`, `ManifestMountResult`; add `MountAssetManifest()` declaration |
| `asset_manifest.cpp` | Implement shared internal registration-plan helper, keep `RegisterManifestAssets()` behavior, and implement `MountAssetManifest()` with virtualRoot validation, conflict preflight, structured result construction, and final insert of only newly registered assets |

#### New / Modified in `tools/asset_manifest_io/`

| File | Change |
|------|--------|
| `asset_manifest_json.h` | Add `duct::asset_manifest_io::LoadAndMountManifest()` declaration with `[[nodiscard]]` |
| `asset_manifest_json.cpp` | Implement `LoadAndMountManifest()` — VFS read + JSON parse + virtualRoot derivation + `MountAssetManifest()`. Includes `engine/core/io/vfs.h` for `duct::io::VFS&` parameter. |

`LoadAndMountManifest` signature:

```cpp
namespace duct::asset_manifest_io {

/// Read a .ductmanifest from VFS, parse JSON, validate, and mount into an AssetRegistry.
///
/// If overrideDesc is nullptr or overrideDesc->virtualRoot is empty, the virtualRoot
/// is derived from the manifest's parent VFS directory (see §2.6).
/// If overrideDesc is provided with a non-empty virtualRoot, it is passed to
/// MountAssetManifest as-is.
///
/// Returns the mount result on success, or an error describing the failure.
[[nodiscard]] auto LoadAndMountManifest(duct::io::VFS& vfs,
                                        duct::resource::AssetRegistry& registry,
                                        std::string_view manifestVfsPath,
                                        const duct::resource::ManifestMountDesc* overrideDesc = nullptr)
    -> duct::Result<duct::resource::ManifestMountResult>;

} // namespace duct::asset_manifest_io
```

Note: `duct::io::VFS` is transitively available through `duct_resource → duct_core`. The `#include "engine/core/io/vfs.h"` in the `.cpp` is valid and does not create any new dependency. No CMake changes needed — `duct_asset_manifest_io` already links `duct_resource` PUBLIC and `nlohmann_json` PRIVATE. `runtime-app` must not be changed to link this target in this batch.

#### New test files

| File | Tag | Purpose |
|------|-----|---------|
| `tests/unit/resource/test_asset_manifest_mount.cpp` | `unit` | Unit tests for `MountAssetManifest`: valid mount, idempotent, virtualRoot validation, conflict rejection, result contents |
| `tests/unit/tools/test_manifest_load_and_mount.cpp` | `unit` | Unit tests for `LoadAndMountManifest`: VFS read + parse + mount pipeline, virtualRoot derivation, VFS-not-found error |

### 4.2 Batch 3 Files

#### New in `engine/resource/`

| File | Change |
|------|--------|
| `resource_load_request.h` | NEW: `ResourceLoadRequest` struct + `LoadResourceNow<T>` template implementation |

This is a header-only addition. No `.cpp` needed. The template implementation is fully defined in the header.

#### Modified

| File | Change |
|------|--------|
| `engine/resource/CMakeLists.txt` | Add `resource_load_request.h` to the target sources (for IDE visibility) |

#### New test files

| File | Tag | Purpose |
|------|-----|---------|
| `tests/unit/resource/test_resource_load_request.cpp` | `unit` | Unit tests for `LoadResourceNow<T>`: valid load, null AssetId rejected, typeHash mismatch rejected, AssetRegistry lookup failures, ResourceRegistry load failures |

### 4.3 E2E Integration Test (Batch 3)

| File | Tag | Purpose |
|------|-----|---------|
| `tests/integration/tools/test_manifest_e2e_load.cpp` | `integration;tools` | E2E: importer → `.ductmanifest` → `LoadAndMountManifest` → `LoadResourceNow<MeshResource>` + `LoadResourceNow<TextureResource>` + `LoadResourceNow<MaterialResource>` → validate loaded data. Plus negative dependency disagreement test, full lifecycle test, and two-manifest test. Links `duct_asset_manifest_io`, `duct_asset_importer_core`, `duct_resource`. Add `add_dependencies(duct_test_manifest_e2e_load duct_asset_importer)` to ensure importer binary is built before test runs. |

### 4.4 NOT Modified

- `engine/resource/resource_registry.*` — `Load<T>` API already sufficient
- `engine/resource/asset_registry.*` — `RegisterAsset` API already sufficient
- `engine/resource/resource_ref_resolve.h` — unchanged; `ResolveRef<T>` serves a different use case
- `engine/resource/resource_base.h` — `ResourceState` already has the needed states
- `engine/core/error/error_code.h` — all needed error codes exist
- `engine/rendering/` — no rendering changes
- `engine/scene/` — no scene changes
- `engine/ecs/` — no ECS changes
- `tools/asset_importer/` — importer already produces manifests; no changes needed
- `runtime-app/` — no runtime changes and no link to `duct_asset_manifest_io` (tests cover the API)
- `editor-app/` — no editor changes

---

## 5. Test Plan

### 5.1 Unit: ManifestMount — `tests/unit/resource/test_asset_manifest_mount.cpp`

Tag: `unit`. Links: `duct_resource`.

| # | Test | Assertions |
|---|------|------------|
| MU1 | **Basic mount** | Valid `AssetManifest` with mesh+texture+material → `MountAssetManifest(manifest, registry, desc)` with valid virtualRoot → returns Ok, `registeredCount == 3`, `rootMeshAssetId` matches |
| MU2 | **Idempotent re-mount** | First mount → N registered. Second mount with same args → returns Ok, `registeredCount == 0`, `alreadyPresentCount == N` |
| MU3 | **Idempotent with allowIdempotent=false** | First mount → N registered. Second mount with `allowIdempotent = false` → returns `Err(AlreadyExists)` |
| MU4 | **Conflict: different path** | Register AssetId with path `/a/model.ductmesh`. Try to mount same AssetId with path `/b/model.ductmesh` → returns `Err(AlreadyExists)` |
| MU5 | **Conflict: different typeHash** | Register AssetId with MeshResource typeHash. Try to mount same AssetId with MaterialResource typeHash → returns `Err(AlreadyExists)` |
| MU6 | **Empty virtualRoot rejected** | `MountAssetManifest` with empty `desc.virtualRoot` → `Err(InvalidPath)` |
| MU7 | **Invalid virtualRoot rejected** | `MountAssetManifest` with virtualRoot `"no-leading-slash"`, `"/has/../traversal"`, `"/has\\backslash"`, `"/has//empty"` → `Err(InvalidPath)` each |
| MU8 | **Result contains mounted asset summary** | Manifest with mesh+texture+material → `result.assets.size() == 3`; entries contain AssetId/kind/slot/typeHash/vfsPath/newlyRegistered for mesh, material, and texture |
| MU9 | **Manifest with only mesh** | Manifest with 1 mesh entry, no deps → mount succeeds, `result.assets.size() == 1`, `result.dependencies.empty()` |
| MU10 | **Invalid manifest propagated** | Manifest with `version = 99` → mount returns the validation error |
| MU11 | **virtualRoot "/" accepted** | `MountAssetManifest` with `desc.virtualRoot = "/"` succeeds, assets registered under `"/model.ductmesh"` |
| MU12 | **virtualRoot with trailing slash rejected** | `MountAssetManifest` with `desc.virtualRoot = "/assets/"` → `Err(InvalidPath)`. Only `"/"` may end with `/`. |
| MU13 | **Two distinct manifests in same registry** | Mount manifest A (mesh+texture, 3 entries) → Ok. Mount manifest B (different mesh, different AssetIds, 3 entries) → Ok. `registry.GetEntryCount() == 6`. `registeredCount` accumulates across mounts. |
| MU14 | **Same AssetId, different virtualRoot rejected** | Mount manifest with virtualRoot `/a` → Ok. Mount same manifest with virtualRoot `/b` → `Err(AlreadyExists)` (same AssetId registered under different path). |
| MU15 | **Max-value AssetId** | Manifest with `AssetId{0xFFFFFFFFFFFFFFFF, 0xFFFFFFFFFFFFFFFF}` mounts correctly and `registry.GetPath(id)` succeeds. |
| MU16 | **Result contains dependency edges** | Manifest with material→texture albedo dependency → `result.dependencies` contains the same from/to AssetIds and `usage == Albedo` |

### 5.2 Unit: LoadAndMountManifest — `tests/unit/tools/test_manifest_load_and_mount.cpp`

Tag: `unit`. Links: `duct_asset_manifest_io`.

| # | Test | Assertions |
|---|------|------------|
| LU1 | **Full pipeline with explicit virtualRoot** | Prepare manifest JSON bytes, write to temp file, mount VFS pointing at temp dir, call `LoadAndMountManifest(vfs, registry, "/assets/manifest.ductmanifest")` with explicit `virtualRoot = "/assets"` → assets registered under `/assets/model.ductmesh` etc. |
| LU2 | **Auto-derived virtualRoot** | Manifest at VFS path `/assets/models/model.ductmanifest` → no override desc → virtualRoot derived as `/assets/models` → assets registered under `/assets/models/model.ductmesh` |
| LU3 | **Manifest at root level** | Manifest at VFS path `/model.ductmanifest` → virtualRoot derived as `/` → assets registered under `/model.ductmesh` |
| LU4 | **VFS FileNotFound** | Manifest path not in VFS → `Err(FileNotFound)` |
| LU5 | **Invalid JSON in VFS** | Manifest file contains `"not json"` → `Err(InvalidData)` with "not valid JSON" |
| LU6 | **Manifest with null rootMeshAssetId** | Mesh manifest with null root → mount succeeds, `result.rootMeshAssetId.IsNull()` |
| LU7 | **Valid JSON, invalid manifest version** | Write a syntactically complete manifest with `manifestVersion:99`, valid `rootMeshAssetId`, and one valid mesh asset → `LoadAndMountManifest` returns `Err(InvalidData)` with "Unsupported manifest version." |
| LU8 | **Empty manifest file (0 bytes)** | Write 0 bytes → `Err(InvalidData)` with "Manifest JSON must not be empty." |
| LU9 | **Override desc with invalid explicit virtualRoot** | `LoadAndMountManifest` with `ManifestMountDesc{virtualRoot="/has\\backslash"}` → `Err(InvalidPath)`. |
| LU10 | **Trailing slash on manifest path rejected** | `"/assets/models/"` → `Err(InvalidPath)` because the argument names a directory, not a `.ductmanifest` file |
| LU11 | **Nested multi-level manifest path** | `"/a/b/c/model.ductmanifest"` → virtualRoot derived as `"/a/b/c"`. |
| LU12 | **Backslash in VFS path argument normalized** | VFS path `"/assets\\model.ductmanifest"` → normalized to `"/assets/model.ductmanifest"` and succeeds |
| LU13 | **Bare manifest filename (no directory)** | `"model.ductmanifest"` → normalized to `"/model.ductmanifest"` → virtualRoot derived as `"/"`. |

### 5.3 Unit: LoadResourceNow — `tests/unit/resource/test_resource_load_request.cpp`

Tag: `unit`. Links: `duct_resource`. Requires VFS + real file bytes.

Test binaries are constructed programmatically using the existing `WriteMeshToBytes()` / `WriteTextureToBytes()` / `WriteMaterialToBytes()` functions in `duct_resource`. No importer dependency needed.

| # | Test | Assertions |
|---|------|------------|
| LR1 | **Valid load via request** | Register AssetId → path in AssetRegistry, write valid `.ductmesh` bytes to temp VFS → `LoadResourceNow<MeshResource>(resources, assets, ResourceLoadRequest::For<MeshResource>(meshId))` → returns Ok handle, `Get<MeshResource>(handle)` returns valid resource |
| LR2 | **Null AssetId rejected** | `LoadResourceNow` with null AssetId → `Err(InvalidData)` with "null AssetId" |
| LR3 | **typeHash mismatch (request vs T)** | `ResourceLoadRequest::For<TextureResource>(meshId)` but call `LoadResourceNow<MeshResource>` → `Err(ResourceTypeMismatch)` |
| LR4 | **AssetId not in AssetRegistry** | Request with AssetId not registered → `Err(AssetNotFound)` |
| LR5 | **Registered typeHash mismatch vs T** | Register AssetId with TextureResource typeHash in AssetRegistry, then `LoadResourceNow<MeshResource>` → `Err(ResourceTypeMismatch)` |
| LR6 | **File not found at VFS path** | Register AssetId → path that doesn't exist in VFS → `Err(ResourceNotFound)` |
| LR7 | **Corrupted file** | Register AssetId → path with garbage bytes → `Err` propagated from `LoadFromBytes` |
| LR8 | **Load all three resource types** | Mesh + Texture + Material all loaded successfully via `LoadResourceNow` with correct types |
| LR9 | **Request with default (zero) typeHash rejected** | `ResourceLoadRequest{meshId, 0}` passed to `LoadResourceNow<MeshResource>` → `Err(ResourceTypeMismatch)` (zero is not equal to any real typeHash) |
| LR10 | **For&lt;T&gt; factory sets correct typeHash** | `ResourceLoadRequest::For<MeshResource>(id).expectedTypeHash == ResourceTraits<MeshResource>::GetTypeHash()`. Repeat for TextureResource and MaterialResource. |
| LR11 | **Already-loaded resource (refcount bump)** | First `LoadResourceNow<MeshResource>` returns handle H1. Second `LoadResourceNow<MeshResource>` with same AssetId returns handle H2. Both handles are valid. Unloading H1 does not destroy the resource. Unloading H2 does. |
| LR12 | **FromMountedAsset factory preserves mount summary** | Given a `ManifestMountedAsset`, `ResourceLoadRequest::FromMountedAsset(asset)` preserves `assetId` and `typeHash`; this is the bridge from mount results to future async queue inputs. |

### 5.4 Integration: E2E Manifest → Load Chain — `tests/integration/tools/test_manifest_e2e_load.cpp`

Tag: `integration;tools`. Links: `duct_asset_importer_core`, `duct_asset_manifest_io`. Receives `$<TARGET_FILE:duct_asset_importer>` as argv[1].

Reuses test helper patterns from `test_importer_manifest.cpp`:
- `CreateTempDir()` / `RemoveTempDir()`
- `WriteMinimalGlbWithTexture()`
- `RunImporter()`
- `ReadBinaryFile()`

| # | Test | Assertions |
|---|------|------------|
| E1 | **Full pipeline: importer → manifest → mount → load** | Run importer on minimal glb with texture → mount VFS of output dir → `LoadAndMountManifest(vfs, assets, "/assets/model.ductmanifest")` → `LoadResourceNow<MeshResource>(...)` + `LoadResourceNow<TextureResource>(...)` + `LoadResourceNow<MaterialResource>(...)` all succeed → loaded mesh has valid vertices, texture has valid pixels, material references correct texture |
| E2 | **Material→texture dependency chain** | Load material via `LoadResourceNow` → `Get<MaterialResource>(handle)` → `mat.GetAlbedoMap().assetId` equals the texture's AssetId from the manifest |
| E3 | **ResolveRef from loaded material** | After loading material and texture via `LoadResourceNow`, use `ResolveRef<TextureResource>(mat.GetAlbedoMap(), assets, resources)` → succeeds (cache hit via FindLoaded) |
| E4 | **No-texture material** | Import glb with material but no texture → mount manifest → `LoadResourceNow<MaterialResource>` succeeds → `mat.GetAlbedoMap().assetId.IsNull()` |
| E5 | **Mount idempotency under load** | First `LoadAndMountManifest` → load all 3 types. Second `LoadAndMountManifest` → returns Ok with `alreadyPresentCount == 3`. Second load of same resources via `LoadResourceNow` → succeeds (already loaded, refcount bumped) |
| E6 | **Dependency disagreement detection** | Import glb with texture → manually modify the manifest JSON by adding a second valid albedo texture asset entry and changing the dependency `toAssetId` to that second texture. The second texture must be a complete asset: unique AssetId, valid typeName/kind/slot/path, no duplicate kind/slot, and a real `.ducttexture` file at the declared VFS path. `LoadAndMountManifest` still succeeds and exposes the corrupted edge in `result.dependencies`. `LoadResourceNow<MaterialResource>` loads the material, and `material.GetAlbedoMap().assetId` does NOT match the corrupted edge. The test asserts the mismatch is detectable through public result data. |
| E7 | **Full lifecycle: mount→load→unload→remount→reload** | Mount manifest, `LoadResourceNow` all 3 types, verify loaded. Unload all handles, verify `registry.GetLoadedCount() == 0`. Re-mount manifest (idempotent, `alreadyPresentCount == 3`). `LoadResourceNow` all 3 types again with fresh handles → all succeed with correct data. |
| E8 | **Two manifests in one registry** | Import two different glbs to two separate output dirs. Mount both manifests to the same registry via two VFS mounts (e.g., `/assets_a/` and `/assets_b/`). Load resources from both manifests. Verify handles are distinct, resource data matches each import. `registry.GetEntryCount()` equals total unique assets. |

---

## 6. E2E Dependency Chain Coverage

The material albedo texture dependency chain is the primary v0 dependency shape:

```
Importer produces:
  model.ductmesh ─────────────────────────────────────┐
  model_0.ducttexture ←──────────────────────────────┐│
  model_0.ductmaterial → albedoMap.assetId → texture  ││
  model.ductmanifest records:                         ││
    assets: [mesh, texture, material]                 ││
    dependencies: [{material → texture, usage:albedo}]││
                                                      ││
Consumption:                                          ││
  1. LoadAndMountManifest → registers all 3 assets ───┘│
  2. LoadResourceNow<MaterialResource> → material      │
  3. material.GetAlbedoMap().assetId == texture AssetId─┘
  4. ResolveRef<TextureResource>(albedoRef, ...) → texture (FindLoaded cache hit)
```

This chain verifies:
- **Manifest correctness**: manifest dependency matches `.ductmaterial` serialized reference
- **AssetRegistry correctness**: AssetId → path → typeHash mapping is consistent
- **ResourceRegistry correctness**: typed load produces correct resource with correct dependency references
- **ResolveRef correctness**: cached handle path works when the dependency was already loaded via LoadResourceNow

---

## 7. Documentation Updates

| File | Change |
|------|--------|
| `docs/architecture/02-systems/06-resource.md` | Update "当前 v0 实现状态" note with `MountAssetManifest` and `LoadResourceNow<T>` as v0 consumption APIs; add `ManifestMountDesc`/`ManifestMountedAsset`/`ManifestMountedDependency`/`ManifestMountResult` to API surface; note async-shaped request/state model; cross-reference `LoadAndMountManifest` as tool/editor/dev convenience and explicitly state runtime does not link JSON manifest IO |
| `docs/architecture/05-infrastructure/module-registry.md` | Document `resource_load_request.h` as new header in `duct_resource`; note `LoadAndMountManifest` in `duct_asset_manifest_io` as tool/editor/dev VFS+JSON convenience; confirm no new dependency edges and no `runtime-app` dependency on `duct_asset_manifest_io`

---

## 8. Out of Scope (Explicitly Not Done)

| Out of Scope | Why | Future Batch |
|-------------|-----|-------------|
| Worker thread / job queue | v0 is synchronous only | Phase 3 async loading |
| Async IO | VFS reads are blocking in v0 | Phase 3 async loading |
| Asset DB persistent index | AssetRegistry is in-memory only | Project Asset Database |
| Hot-reload watcher | No file monitoring in v0 | Editor/development hot-reload |
| Bundle/package format | `.ductbundle` is future format | Cook/Bundle pipeline |
| GPU resident lifecycle | CPU-side only in v0 | GPU residency manager |
| Automatic dependency loading | `LoadResourceNow` loads a single resource; no recursive dependency walking | Async loading with dependency graph |
| Binary manifest format | JSON is the v0 wire format | Future packed bundle |
| Runtime JSON manifest loading | `LoadAndMountManifest` is tool/editor/dev-only in this batch; runtime should consume parsed data or future bundles | Cook/Bundle pipeline |
| Load priority / QoS | All loads are equal priority in v0 | Async loading with priority queues |
| Load cancellation | No cancel support in v0 | Async loading |
| Resource groups / atomic multi-load | Single resource load only | Resource group loading |
| PBR texture slot expansion (normal, metallic, roughness, etc.) | Only albedo dependency in v0 manifest | PBR material pipeline |

---

## 9. Stop Points

### Stop 1 — Mount API (unit-test verifiable)
- `ManifestMountDesc`, `ManifestMountedAsset`, `ManifestMountedDependency`, and `ManifestMountResult` in `asset_manifest.h`
- `MountAssetManifest()` implemented in `asset_manifest.cpp`
- `LoadAndMountManifest()` implemented in `tools/asset_manifest_io/`
- All unit tests pass (`duct_test_asset_manifest_mount`, `duct_test_manifest_load_and_mount`)
- **Stop condition**: builds, all unit tests pass, no new JSON dependency in `duct_resource`

### Stop 2 — Load Request Foundation (unit-test verifiable)
- `resource_load_request.h` with `ResourceLoadRequest` + `LoadResourceNow<T>`
- All unit tests pass (`duct_test_resource_load_request`)
- **Stop condition**: builds, all load-request unit tests pass

### Stop 3 — E2E Integration & Docs
- E2E integration test passes (`duct_test_manifest_e2e_load`)
- Material→texture dependency chain verified end-to-end
- E6 dependency-disagreement fixture includes a second valid texture asset entry and real texture file, not only edited JSON
- `tools/check_include_boundaries.py --root .` passes
- Confirm `<nlohmann/json.hpp>` only appears in tool-side implementation files for manifest/database JSON IO
- Docs updated
- CI: `ctest -L unit` and `ctest -L integration -LE "gpu|window|vulkan"` pass

---

## 10. Stop Conditions (Hard Blocks)

- If `<nlohmann/json.hpp>` appears under `engine/**` → stop, fix include leak
- If `duct_resource` links `duct_asset_manifest_io` or `nlohmann_json::nlohmann_json` → stop, fix dependency direction
- If `runtime-app` links `duct_asset_manifest_io` in this batch → stop, keep JSON manifest IO out of runtime
- If `MountAssetManifest` parses JSON directly → stop, JSON parsing must stay in `duct_asset_manifest_io`
- If `MountAssetManifest` delegates registration through a filtered `AssetManifest` → stop, use a shared registration-plan helper or a single owned insert loop
- If `LoadResourceNow<T>` calls anything not already in `duct_resource` + `duct_core` → stop, fix layer violation
- If virtualRoot derivation from manifest path produces paths without leading `/` → stop, fix path normalization
- If manifest mount idempotency silently accepts wrong path/typeHash conflicts → stop, fix preflight logic
- If E6 corrupts only JSON without adding a real second `.ducttexture` file and valid manifest asset entry → stop, fix the fixture
- If `ResourceLoadRequest` carries a `ResourceHandle` internally → stop, request must be pure data (no handle cache)
- If `LoadResourceNow<T>` mutates a `ResourceRef<T>` → stop, these are separate APIs for separate use cases
- If implementation adds worker threads, job queues, or async IO → stop, that's Phase 3

---

## 11. Verification Commands

```powershell
# Stop 1: Mount API tests
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_asset_manifest_mount duct_test_manifest_load_and_mount
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R "duct_test_(asset_manifest_mount|manifest_load_and_mount)$" --output-on-failure

# Stop 2: Load request tests
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_resource_load_request
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R duct_test_resource_load_request --output-on-failure

# Stop 3: E2E integration
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_manifest_e2e_load
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R duct_test_manifest_e2e_load --output-on-failure

# Full verification
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan" --output-on-failure

# Include boundary check
python tools\check_include_boundaries.py --root .

# Confirm nlohmann-json stays tool-only
rg -n "nlohmann/json\.hpp" engine runtime-app editor-app tests tools
# Expected current code: tools/asset_manifest_io/asset_manifest_json.cpp and tools/asset_database/asset_database.cpp

# Confirm runtime does not link the JSON manifest IO target
rg -n "duct_asset_manifest_io" runtime-app engine CMakeLists.txt
# Expected: no runtime-app match; engine may mention only unrelated target registration if any

# Manual smoke
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --input BoxTextured.gltf --output BoxTextured.ductmesh
# Then in a test or REPL: LoadAndMountManifest → LoadResourceNow for each type
```

---

## 12. Commit Strategy

Three commits, one per batch:

1. `feat(resource): add ManifestMount API for engine-side manifest consumption` — Batch 2: `ManifestMountDesc`, `ManifestMountResult`, `MountAssetManifest`, `LoadAndMountManifest`, mount unit tests
2. `feat(resource): add ResourceLoadRequest and LoadResourceNow for typed sync loading` — Batch 3: `ResourceLoadRequest`, `LoadResourceNow<T>`, load request unit tests
3. `test(resource): add E2E manifest-to-load integration test` — E2E integration test, documentation updates

---

## 13. Change Log

| Date | Change |
|------|--------|
| 2026-05-07 | Initial Batch 12 plan — Manifest Consumption & Loading Foundation v0 |
| 2026-05-07 | Review hardening R1 — removed rambling design-decision narrative in §2.2; clarified `ManifestMountDesc::virtualRoot` dual semantics (empty=auto-derive in `LoadAndMountManifest`, empty=error in `MountAssetManifest`); added explicit `MountAssetManifest` delegation to `RegisterManifestAssets` with implementation note; fixed §2.5 validation language ("unconditionally" instead of "if not already validated"); expanded error tables in §2.7 with `LoadResourceNow<T>` and structured success/error breakdown; added missing `#include` directives to `resource_load_request.h`; added `[[nodiscard]]` to `LoadAndMountManifest`, `ResourceLoadRequest::For<T>()`; fixed anonymous-namespace access note in §4.1; added `duct::asset_manifest_io` namespace to `LoadAndMountManifest`; expanded virtualRoot derivation table with edge cases; added idempotency scope note; added 22 new test cases (MU11-MU15, LU7-LU13, LR9-LR11, E6-E8) covering virtualRoot edge cases, dependency disagreement detection, full lifecycle, two-manifest, zero-typeHash, and factory correctness; documented `Write*ToBytes()` usage for test binary construction |
| 2026-05-07 | Review hardening R2 — clarified `LoadAndMountManifest` is tool/editor/dev-only and runtime must not link JSON manifest IO; replaced filtered-delegation design with a shared internal registration-plan helper; expanded `ManifestMountResult` with mounted asset summaries and dependency edges for async queue compatibility; pinned trailing-slash/backslash path policy; fixed LU7 fixture intent; updated E6 to use public dependency result data; added `ResourceLoadRequest::FromMountedAsset()` bridge |
