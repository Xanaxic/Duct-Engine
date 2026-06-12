# Phase 2 Batch 10BC — Texture/Material Asset Pipeline v0 Plan

> **Superseded identity note (2026-05-13):** This historical plan predates the
> project-stable GUID/asset-database route and is retained only as batch history.
> Do **not** execute its deterministic `MakeImportedAssetId(outputPath, kind,
> slot)` / `imported_asset_ids.*` guidance for new work. Current code must use
> `duct::core::Guid`/`AssetId`, `duct_asset_database`, and `.ductmanifest` v2
> canonical UUID strings as documented in
> `docs/architecture/02-systems/06-resource.md`.
>
> Created: 2026-05-05
> Baseline: Batch 10 (Scene Textured Material v0) merged to `main`.
> Goal: Real v0 resource-file pipeline — `.gltf/.glb` → importer extracts external albedo textures + materials → `.ducttexture`/`.ductmaterial` files → VFS → `Load<T>()` → SceneRenderer textured draw. Persistent AssetRegistry serialization remains out of scope and is called out explicitly below.

## 0. Problem

Batch 10 closed the **GPU consumption** gap: SceneRenderer now reads `materialRef`, binds albedo texture + baseColorFactor to the draw pass. But the **asset supply** side is still broken:

- `TextureResource::LoadFromBytes` and `MaterialResource::LoadFromBytes` are stubs — they return `Err("not supported in v0")` for any file load.
- The importer extracts glTF material metadata (`MaterialSlotInfo` with texture URIs, baseColorFactor, etc.) into `MeshImportResult` — but it's **printed to stdout and discarded**. No `.ducttexture` or `.ductmaterial` files are produced.
- There are no `.ducttexture` or `.ductmaterial` binary formats defined at all.

Batch 10BC closes this gap by defining the binary formats, implementing loaders, and hooking the importer to produce them.

## 1. Current Repo Facts

| Area | Current reality |
|------|-----------------|
| **.ductmesh format** | 32-byte header, LE helpers, full validation in `mesh_resource.cpp`. `WriteMeshToBytes()` + `LoadFromBytes()` implemented. |
| **TextureResource::LoadFromBytes** | Stub — returns `Err(InvalidData, "not supported in v0")` |
| **MaterialResource::LoadFromBytes** | Stub — returns `Err(InvalidData, "not supported in v0")` |
| **WriteMeshToBytes** | Free function in `mesh_resource.h/.cpp`, follows validation-then-write pattern |
| **LE helpers** | Anonymous namespace in `mesh_resource.cpp`: `ReadU32LE`, `WriteU32LE`, `ReadFloatLE`, `WriteFloatLE`, float2/3/4 variants |
| **ResourceRef<T>** | Standard-layout, trivially-copyable, `offsetof(assetId) == 0`. Contains `AssetId{uint64 hi, lo}`. |
| **MaterialSlotInfo** | Extracted by Assimp backend: `albedoTextureUri`, `baseColorFactor`, material name, etc. |
| **Importer flow** | `main.cpp` → `ImportMesh()` → `ImportMeshAssimp()` → returns `MeshImportResult` with `materialSlots` populated. Only `.ductmesh` is written; material data is printed and discarded. |
| **stb_image** | Available via vcpkg port `stb`. The local port usage is `find_package(Stb REQUIRED)` + `target_include_directories(<target> PRIVATE ${Stb_INCLUDE_DIR})`; it does **not** expose a `Stb::Stb` CMake target. |
| **Local vcpkg restore** | `debug-vcpkg` and `debug-vcpkg-nmake` set `VCPKG_MANIFEST_INSTALL=OFF`, so adding `stb` to `vcpkg.json` does not guarantee local configure will fetch it. The implementation must include an explicit dependency-restore step before `find_package(Stb REQUIRED)` validation. |
| **glTF texture URIs** | Stored in `MaterialSlotInfo::albedoTextureUri`. Typically relative paths like `"textures/base_color.png"`; need resolution relative to the input glTF file's directory. Embedded textures have URIs like `"*0"`. |
| **ResourceRegistry Load path** | `NormalizeResourcePath` → VFS `ReadBinary` → `ResourceTraits<T>::LoadFromBytes(span)` → slot allocation |
| **AssetId** | `duct::core::AssetId` is only `{uint64 hi, uint64 lo}` plus hash/equality helpers. There is no repo helper that derives IDs from paths yet. |
| **AssetRegistry persistence** | `AssetRegistry` is in-memory only. It has `RegisterAsset`, `GetPath`, and type-hash lookup, but no file format or loader. |
| **Importer tests** | Tool integration tests are registered in `tests/integration/tools/CMakeLists.txt`; CLI tests pass `$<TARGET_FILE:duct_asset_importer>` and add an explicit dependency on the executable. |
| **CI coverage** | `.github/workflows/ci.yml` runs both `ctest --preset ci -L unit` and non-GPU `ctest --preset ci -L integration -LE "gpu|window|vulkan"`, so `integration;tools` importer coverage is expected to run in CI. |

### 1.1 Mandatory Pre-Read for Implementation

Before editing code, read these files in order and treat them as acceptance inputs:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/02-systems/06-resource.md`
5. `docs/architecture/05-infrastructure/29-tools-cli.md`
6. `docs/architecture/01-core/03c-rendering-scene.md`
7. `docs/architecture/05-infrastructure/module-registry.md`
8. Current implementation files touched by this plan: resource types, importer CMake/main/importer tests, and `tools/check_include_boundaries.py`

## 2. Architecture Decisions

### 2.1 Binary Format Design — Follow .ductmesh Pattern

Both new formats use the same design: LE magic constant, version number, flags, width/height/format for textures, baseColorFactor/textureRef for materials. No JSON, no text — pure binary.

Helper functions (`ReadU32LE`, `WriteU32LE`, etc.) are duplicated into each `.cpp` (following the `mesh_resource.cpp` precedent). No shared binary-helpers header is created in this batch; that can be a future cleanup.

### 2.2 stb_image — vcpkg, Importer-Only

- Add `stb` to `vcpkg.json`
- Restore the package explicitly for local presets before configure. For Windows agent validation, use the same installed tree as `debug-vcpkg-nmake`, for example:
  - `.\extern\vcpkg\vcpkg.exe install --triplet x64-windows --x-install-root=build\debug\vcpkg_installed`
  - If this command is unavailable or the triplet differs, stop and diagnose the local vcpkg setup before changing CMake.
- In `tools/asset_importer/CMakeLists.txt`, use:
  - `find_package(Stb REQUIRED)`
  - `target_include_directories(duct_asset_importer_core PRIVATE ${Stb_INCLUDE_DIR})`
- Do **not** write `target_link_libraries(... Stb::Stb)`: the local vcpkg port exposes an include directory variable, not an imported target.
- `#define STB_IMAGE_IMPLEMENTATION` in exactly one new importer-private `.cpp` file, preferably `tools/asset_importer/texture_decode.cpp`
- NEVER include stb_image headers from `engine/resource/` or any runtime target
- Update `tools/check_include_boundaries.py` so any `#include <stb_image.h>` outside `tools/asset_importer/**` fails the boundary check.

### 2.3 Texture URI Resolution

glTF texture URIs are relative to the input file's directory. The importer resolves them by joining the input file's parent path with the URI string. URI-decoding (`%XX`) is applied. Embedded textures (`"*0"`) are out of scope by default; the v0 priority is external PNG/JPG files, which cover the vast majority of real glTF assets.

For v0, URI resolution is deliberately strict:
- Reject URI schemes (`http:`, `file:`, etc.) and `data:` URIs with an explicit warning/error path; do not attempt network or base64 decoding in 10BC.
- Reject absolute paths.
- Decode `%XX` before path construction; invalid or incomplete percent escapes are `InvalidData`.
- Canonicalize the input file directory first, then join the decoded relative path and apply `lexically_normal`.
- Reject absolute/rooted decoded paths and any decoded `..` segment, including encoded traversal such as `%2e%2e/`.
- If the candidate file exists, compare `weakly_canonical(candidate)` against the canonical input directory prefix before decoding pixels.
- Embedded Assimp texture references beginning with `"*"` are skipped with a warning unless the implementation explicitly adds a separate embedded-texture sub-step and tests.

Add an importer-private helper, for example `ResolveTextureUriToFile(inputPath, uri)`, so the CLI and tests share exactly the same scheme/absolute/traversal/percent-decoding behavior.

### 2.4 sRGB Detection

Albedo/baseColor textures in glTF are expected to be sRGB. The importer uses the following rule:
- If the texture is the `albedoTextureUri` (or base color texture): treat as `R8G8B8A8_SRGB`
- For future normal/metallic/roughness: treat as `R8G8B8A8_UNorm`

This is conservative and matches the glTF spec convention.

### 2.5 Scope Boundary: Only baseColor + albedo

The `.ductmaterial` v0 format serializes only `baseColorFactor` and `albedoTextureAssetId`. The other MaterialResource fields (metallic, roughness, normalScale, emissive, normalMap, metallicRoughnessMap, emissiveMap) are left at defaults. They can be added in a future batch.

### 2.6 AssetId and AssetRegistry Boundary

10BC must add a tiny importer-core helper for deterministic IDs, for example:

```cpp
[[nodiscard]] auto MakeImportedAssetId(std::string_view meshOutputPath,
                                       std::string_view kind,
                                       std::uint32_t slot) noexcept -> duct::core::AssetId;
```

Implementation requirements:
- Use a local deterministic 64-bit FNV-1a helper in `tools/asset_importer/` (do not add a new dependency).
- Hash normalized generic path text plus `kind` (`"mesh"`, `"material"`, `"albedo_texture"`) plus slot index.
- Generate non-null IDs; if the computed pair is `{0,0}`, force `lo = 1`.
- Use the same helper in CLI output and tests.

Important boundary: this batch does **not** add persistent `AssetRegistry` serialization. E2E tests must manually register produced `.ductmesh`, `.ducttexture`, and `.ductmaterial` paths into an in-memory `AssetRegistry` using the deterministic IDs, then prove `SceneRenderer` can resolve `MeshRenderer::materialRef` and the material's `albedoMap`. If a persistent registry/manifest becomes required for real tooling, stop and split that into a follow-up batch.

### 2.7 Multi-File CLI Atomicity

After 10BC the importer writes multiple files. It must not leave a half-imported asset set on common failure paths.

Required behavior:
- Precompute all sidecar output paths and reject existing files before writing when `--force` is not set.
- Write each output to a `.tmp` path first.
- Finalize by renaming temp files only after all bytes have been produced and all temp writes succeeded.
- On any failure, remove all temp files created by this invocation.
- `--force` applies consistently to `.ductmesh`, `.ducttexture`, and `.ductmaterial` sidecars.

Platform detail:
- Reuse the existing Windows pattern in `tools/asset_importer/main.cpp`: `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` when replacing existing outputs.
- On non-Windows, do not rely on implementation-defined overwrite behavior from `std::filesystem::rename`; explicitly remove or replace the destination according to the chosen safe path, and keep tests covering both non-force rejection and force replacement.
- Full transactionality across multiple files is not required. Preflight must reject predictable conflicts before any write, write failures must leave no final sidecars, and finalize failures must remove remaining temps while reporting any outputs already finalized by this invocation.

## 3. .ducttexture v0 Format

### 3.1 Layout

```
Offset  Size  Field         Type        Validation
------  ----  -----         ----        ----------
0       4     magic         u32 LE      Must == 0x58455444 ("DTEX")
4       4     version       u32 LE      Must == 1
8       4     flags         u32 LE      Must == 0
12      4     width         u32 LE      Must > 0
16      4     height        u32 LE      Must > 0
20      4     format        u32 LE      0=UNorm, 1=SRGB (others rejected)
24      4     reserved      u32 LE      Must == 0
--- header ends (28 bytes) ---
28      W*H*4 pixel data    raw RGBA8   size must match width*height*4

Total size: 28 + width * height * 4
```

### 3.2 Format enum mapping

| File value | TextureFormat |
|-----------|---------------|
| 0 | `R8G8B8A8_UNorm` |
| 1 | `R8G8B8A8_SRGB` |

### 3.3 Validation in LoadFromBytes

1. `data.size() < 28` → too small
2. magic != `kMagicDTEX` → bad magic
3. version != 1 → unsupported version
4. flags != 0 → unsupported flags
5. `width == 0 || height == 0` → invalid dimensions
6. format value not in {0, 1} → unsupported format
7. reserved != 0 → non-zero reserved
8. `width * height * 4` overflow → `Err(InvalidData)`
9. `data.size() != 28 + width * height * 4` → size mismatch
10. No per-pixel validation needed (all 256^4 values are valid RGBA8)

### 3.4 WriteTextureToBytes

```cpp
[[nodiscard]] auto WriteTextureToBytes(const TextureResource& texture)
    -> Result<std::vector<std::byte>>;
```

Declared in `texture_resource.h`, defined in `texture_resource.cpp`. Validates width/height/format, computes size, writes header + pixel data.

`WriteTextureToBytes()` must reject default/empty textures (`format == Unknown`, zero dimensions, or empty/mismatched pixel data) instead of asserting or writing corrupt output.

## 4. .ductmaterial v0 Format

### 4.1 Layout

```
Offset  Size  Field              Type        Validation
------  ----  -----              ----        ----------
0       4     magic              u32 LE      Must == 0x54414D44 ("DMAT")
4       4     version            u32 LE      Must == 1
8       4     flags              u32 LE      Must == 0
12      4     reserved0          u32 LE      Must == 0
16      4     reserved1          u32 LE      Must == 0
20      4     reserved2          u32 LE      Must == 0
24      4     reserved3          u32 LE      Must == 0
28      4     reserved4          u32 LE      Must == 0
--- header ends (32 bytes) ---
32      16    baseColorFactor    float4 LE   all 4 floats must be finite
48      8     albedoTextureHi    u64 LE      AssetId.hi (0 = no albedo texture)
56      8     albedoTextureLo    u64 LE      AssetId.lo

Total size: 64
```

### 4.2 Validation in LoadFromBytes

1. `data.size() != 64` → size mismatch (exact match required)
2. magic != `kMagicDMAT` → bad magic
3. version != 1 → unsupported version
4. flags != 0 → unsupported flags
5. reserved[0..4] all zero
6. baseColorFactor: all 4 floats must be finite

### 4.3 WriteMaterialToBytes

```cpp
[[nodiscard]] auto WriteMaterialToBytes(const MaterialResource& material)
    -> Result<std::vector<std::byte>>;
```

Declared in `material_resource.h`, defined in `material_resource.cpp`. Always writes exactly 64 bytes.

## 5. Importer Changes

### 5.1 stb_image Usage

Add a private importer helper instead of putting stb directly in `main.cpp`:

| File | Responsibility |
|------|----------------|
| `tools/asset_importer/texture_decode.h` | Declares `DecodeImageFileToRgba8(path)` returning width/height/RGBA8 bytes through `Result<T>` |
| `tools/asset_importer/texture_decode.cpp` | The only file with `STB_IMAGE_IMPLEMENTATION` and `#include <stb_image.h>` |

Implementation sketch:

```cpp
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

// Load a texture file to RGBA8 pixels:
int w, h, comp;
unsigned char* data = stbi_load(path.string().c_str(), &w, &h, &comp, 4); // 4 = force RGBA
if (!data) { /* error: stbi_failure_reason() */ }
// ... construct TextureResource(w, h, format, span(data, w*h*4))
stbi_image_free(data);
```

The helper must copy decoded bytes into `std::vector<std::byte>` before `stbi_image_free()`, validate positive dimensions, and return `Err(InvalidData)` with `stbi_failure_reason()` when decoding fails.

### 5.2 Texture URI Resolution

For each `MaterialSlotInfo` in `importResult.materialSlots`:

1. If `albedoTextureUri` is empty: skip (no albedo texture to import)
2. If `albedoTextureUri` starts with `"*"` or `"data:"`: skip for v0 and add a structured warning/report entry
3. Resolve: `inputFile.parent_path() / albedoTextureUri` (with URI decoding)
4. Load with stb_image → get width, height, RGBA8 pixels
5. Determine format: `R8G8B8A8_SRGB` for albedo textures
6. Construct `TextureResource(w, h, format, pixels)`
7. `WriteTextureToBytes(texture)` → write `.ducttexture` alongside the `.ductmesh` output
8. Record `MakeImportedAssetId(outputMeshPath, "albedo_texture", materialSlot.materialSlot)` for the material step

### 5.3 Material Output

For each material (with potentially multiple per input if multiple material slots exist):

1. Construct `MaterialResource` with:
   - `albedoFactor = materialSlot.baseColorFactor` (converted from `std::array<float,4>` to `float4`)
   - `albedoMap.assetId = textureAssetId` (from step 5.2)
   - Other fields at defaults
2. `WriteMaterialToBytes(material)` → write `.ductmaterial`
3. Use `MakeImportedAssetId(outputMeshPath, "material", materialSlot.materialSlot)` as the material asset identity in tests/reports.

### 5.4 CLI Interface

The CLI currently writes ONLY `.ductmesh` to `--output`. After 10BC:

```
duct_asset_importer --input model.gltf --output model.ductmesh
```

Will output alongside `model.ductmesh`:
- `model_0.ducttexture` (albedo texture for material slot 0)
- `model_1.ducttexture` (if second material slot has albedo, etc.)
- `model_0.ductmaterial` (material for slot 0)
- `model_1.ductmaterial` (etc.)

Historical AssetId generation in this plan used deterministic `MakeImportedAssetId(outputMeshPath, kind, slot)`. Current code uses `duct_asset_database` to assign canonical UUID AssetIds and must not reintroduce `imported_asset_ids.*`.

The CLI report must print each produced sidecar with its kind, slot, output path, and AssetId hi/lo so a user or test can register the outputs in `AssetRegistry` until a persistent registry manifest exists.

## 6. File Changes

### New Files

| File | Purpose |
|------|---------|
| `tests/unit/resource/test_texture_resource_format.cpp` | .ducttexture roundtrip, validation, error cases |
| `tests/unit/resource/test_material_resource_format.cpp` | .ductmaterial roundtrip, validation, error cases |
| `tests/integration/tools/test_importer_textured_material.cpp` | Importer E2E: minimal glTF + external PNG → .ductmesh + .ducttexture + .ductmaterial → Load → validate |
| `tools/asset_importer/texture_decode.h/.cpp` | Importer-private stb_image wrapper |
| `tools/asset_importer/imported_asset_ids.h/.cpp` | Historical only; deleted by the project-stable GUID/asset-database migration |
| `tools/asset_importer/material_asset_output.h/.cpp` | Builds texture/material sidecar bytes and metadata from `MeshImportResult` |

### Modified Files

| File | Change |
|------|--------|
| `engine/resource/resource_types/texture_resource.h` | Add `WriteTextureToBytes()` declaration |
| `engine/resource/resource_types/texture_resource.cpp` | Implement `LoadFromBytes` + `WriteTextureToBytes` |
| `engine/resource/resource_types/material_resource.h` | Add `WriteMaterialToBytes()` declaration |
| `engine/resource/resource_types/material_resource.cpp` | Implement `LoadFromBytes` + `WriteMaterialToBytes` |
| `vcpkg.json` | Add `stb` dependency |
| `tools/asset_importer/CMakeLists.txt` | Add `find_package(Stb REQUIRED)`, private `${Stb_INCLUDE_DIR}`, and new importer helper files |
| `tools/asset_importer/main.cpp` | Consume sidecar-output helper, preflight/finalize all output files, and print produced AssetIds |
| `tests/unit/resource/CMakeLists.txt` | Register `duct_test_texture_resource_format` and `duct_test_material_resource_format` as `unit` |
| `tests/integration/tools/CMakeLists.txt` | Register `duct_test_importer_textured_material`, add dependency on `duct_asset_importer`, and pass `$<TARGET_FILE:duct_asset_importer>` |
| `docs/architecture/02-systems/06-resource.md` | Document .ducttexture and .ductmaterial v0 formats |
| `docs/architecture/05-infrastructure/29-tools-cli.md` | Document new importer sidecar outputs, force semantics, and registry-persistence boundary |
| `docs/architecture/05-infrastructure/module-registry.md` | Update `duct_asset_importer_core` dependency notes for importer-private `stb` |
| `docs/architecture/05-infrastructure/28-testing.md` | Update only if this repo still maintains exact CTest counts there; otherwise do not churn count-only docs |
| `tools/check_include_boundaries.py` | Enforce that `stb_image.h` is importer-only |

### NOT Modified

- `engine/rendering/` — no changes (10A already handles GPU consumption)
- `engine/resource/resource_registry.*` — no changes (Load path works as-is)
- `engine/resource/asset_registry.*` — no changes
- `engine/core/error/error_code.h` — all needed codes exist
- `engine/core/identity/asset_id.h` — no changes; deterministic importer IDs live in tool code for now
- Runtime targets (`duct_runtime`, `duct_editor`) — no importer dependency
- `shaders/` — no changes
- Persistent AssetRegistry/manifest format — no changes in this batch

## 7. Test Plan

### 7.1 Unit: .ducttexture format — `tests/unit/resource/test_texture_resource_format.cpp`

Tag: `unit`. Links: `duct_resource`.

| # | Test | Assertions |
|---|------|------------|
| T1 | Roundtrip UNorm | Write → Load → width/height/format/pixel data match |
| T2 | Roundtrip SRGB | Write → Load → format preserved as SRGB |
| T3 | Bad magic rejected | Corrupt magic byte → Err(InvalidData) |
| T4 | Bad version rejected | version=99 → Err(InvalidData) |
| T5 | Bad flags rejected | flags=1 → Err(InvalidData) |
| T6 | Zero dimensions rejected | width=0 → Err |
| T7 | Bad format rejected | format=99 → Err |
| T8 | Non-zero reserved rejected | reserved=1 → Err |
| T9 | Size mismatch rejected | Truncated data → Err, extra trailing bytes → Err |
| T10 | Load through ResourceRegistry | Write temp file → VFS mount → `registry.Load<TextureResource>()` → valid |

### 7.2 Unit: .ductmaterial format — `tests/unit/resource/test_material_resource_format.cpp`

Tag: `unit`. Links: `duct_resource`.

| # | Test | Assertions |
|---|------|------------|
| M1 | Roundtrip with albedo ref | Write → Load → baseColorFactor matches, albedoMap.assetId matches |
| M2 | Roundtrip without albedo ref (null AssetId) | Write → Load → albedoMap.assetId.IsNull() |
| M3 | Bad magic rejected | Corrupt magic → Err |
| M4 | Bad version rejected | version=99 → Err |
| M5 | Non-zero flags rejected | flags=1 → Err |
| M6 | Non-zero reserved rejected | reserved[0]=1 → Err |
| M7 | Non-finite baseColorFactor rejected | NaN in factor → Err |
| M8 | Size mismatch (too small, too large) | Err(InvalidData) |
| M9 | Load through ResourceRegistry | Write → VFS → `registry.Load<MaterialResource>()` → valid |
| M10 | Defaults for non-serialized fields | Loaded material has metallic=0, roughness=0.5, normalScale=1, emissive={0,0,0} |

### 7.3 Integration: Importer material E2E — `tests/integration/tools/test_importer_textured_material.cpp`

Tag: `integration;tools`. Links: `duct_asset_importer_core` and passes `$<TARGET_FILE:duct_asset_importer>` like `duct_test_asset_importer_cli`.

| # | Test | Assertions |
|---|------|------------|
| I1 | Minimal glTF with external PNG material imports | CLI run → exit 0 → .ductmesh + .ducttexture + .ductmaterial files exist |
| I2 | .ducttexture is valid | LoadFromBytes succeeds, width/height > 0, format = SRGB |
| I3 | .ductmaterial is valid | LoadFromBytes succeeds, baseColorFactor matches source, albedo AssetId is non-null |
| I4 | No texture URI in material | glTF with no textures → .ductmaterial produced, albedo AssetId is null |
| I5 | ResourceRegistry Load chain | VFS mount output dir → Load<MeshResource> + Load<TextureResource> + Load<MaterialResource> all succeed |
| I6 | AssetRegistry + SceneRenderer chain | Register deterministic mesh/material/texture IDs → create MeshRenderer with materialRef → SceneRenderer emits draw command with material descriptor and baseColorFactor |
| I7 | Existing sidecar rejected without force | Pre-create one sidecar → CLI exits non-zero and leaves no new partial temp/output files |
| I8 | `--force` overwrites all outputs | Existing mesh/material/texture sidecars are replaced consistently |
| I9 | Unsupported URI skipped/reported | `data:` or `*0` albedo URI does not crash; material is produced with null albedo ref and warning/report text |

The textured test should generate a tiny PNG fixture from embedded byte data in the test source. Do not add an image writer dependency just for tests.

## 8. Stop Points

### Stop 1 — Format & Loaders (unit-test verifiable)
- `.ducttexture` format + `LoadFromBytes` + `WriteTextureToBytes` implemented
- `.ductmaterial` format + `LoadFromBytes` + `WriteMaterialToBytes` implemented
- All unit tests pass (`test_texture_resource_format`, `test_material_resource_format`)
- **Stop condition**: builds and all unit tests pass; no importer changes yet

### Stop 2 — Importer Output (integration-test verifiable)
- `stb` added to vcpkg + CMake via `Stb_INCLUDE_DIR` (importer only)
- Local vcpkg installed tree restored before configure when using presets with `VCPKG_MANIFEST_INSTALL=OFF`
- Importer-private helpers decode external PNG/JPG and build sidecar bytes
- `main.cpp` writes `.ducttexture` + `.ductmaterial` alongside `.ductmesh` with preflight/temp-file cleanup semantics
- Deterministic imported AssetIds are generated and printed
- Integration tests pass (`test_importer_textured_material`)
- **Stop condition**: real `.gltf/.glb` → importer → valid `.ducttexture/.ductmaterial` files on disk

### Stop 3 — E2E Verification (full chain)
- In-memory AssetRegistry registers deterministic mesh/material/texture IDs and paths
- ResourceRegistry loads produced mesh/texture/material through VFS
- SceneRenderer consumes loaded material and albedo texture and emits textured material draw command
- CTest targeted unit + non-GPU integration passes
- Include boundary check passes
- Manual smoke: real `.gltf` → CLI → `.ductmesh` + `.ducttexture` + `.ductmaterial` → VFS → `Load<T>()` → validate data
- Docs updated

## 9. Stop Conditions

- If stb_image cannot be found via vcpkg `find_package(Stb REQUIRED)`, stop and diagnose the port
- If local `debug-vcpkg` / `debug-vcpkg-nmake` configure cannot find `stb`, verify explicit vcpkg restore first; do not work around it by vendoring `stb_image.h`
- If `.ducttexture` or `.ductmaterial` format needs to change to accommodate data not in scope → stop, that's a separate batch
- If normal/metallic/roughness/emissive fields creep into `.ductmaterial` → stop
- If stb_image headers appear in `engine/resource/` or any runtime CMake target → stop
- If embedded texture (`*0`) support becomes necessary to pass tests → stop and add as sub-step
- If a consumer needs persisted AssetRegistry/manifest loading rather than in-memory test registration → stop and split a registry-manifest batch
- If sidecar overwrite/preflight cannot be made atomic enough to avoid partial outputs on common failures → stop before writing importer output
- If texture URI resolution would need network, absolute paths, path traversal, or `data:` URI decoding → stop; do not silently broaden input access

## 10. Verification Commands

```powershell
# Build (targeted)
.\tools\run_with_watchdog.ps1 -- .\extern\vcpkg\vcpkg.exe install --triplet x64-windows --x-install-root=build\debug\vcpkg_installed
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_texture_resource_format duct_test_material_resource_format duct_test_importer_textured_material

# Stop 1: format unit tests
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R "duct_test_(texture_resource_format|material_resource_format)" --output-on-failure

# Stop 2: importer integration
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R duct_test_importer_textured_material --output-on-failure

# Full unit + non-GPU integration
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan" --output-on-failure

# Boundary check
python tools\check_include_boundaries.py --root .

# Confirm stb stays importer-only
rg -n "stb_image\\.h|STB_IMAGE_IMPLEMENTATION" engine runtime-app editor-app tests tools

# Manual smoke
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --input BoxTextured.gltf --output BoxTextured.ductmesh
# Expect: BoxTextured.ductmesh + BoxTextured_0.ducttexture + BoxTextured_0.ductmaterial
```

## 11. Change Log

| Date | Change |
|------|--------|
| 2026-05-05 | Initial 10BC plan — merged 10B (formats) + 10C (importer output) into single batch |
| 2026-05-05 | Three-round review hardening: added mandatory pre-read list, corrected vcpkg `stb` CMake usage, made AssetId/AssetRegistry boundary explicit, required importer-only stb include enforcement, added strict URI handling, multi-file output preflight/temp cleanup, and stronger SceneRenderer E2E acceptance |
| 2026-05-05 | Verified follow-up review findings: added explicit local vcpkg restore for `VCPKG_MANIFEST_INSTALL=OFF`, tightened URI decoding/canonicalization requirements, specified platform-safe sidecar replacement semantics, and made testing-count doc updates conditional instead of mandatory |
