# Batch RF-12 — Render Asset Cook Pipeline Spec

> Status: active executable spec
> Depends on: RF-11
> Scope: shader/material/mesh/environment cook, project asset database, pack/runtime load closure
> Language: Chinese

## 1. 目标

把 RF-06/RF-07/RF-08 的 render asset contracts 接入长期 project cook/pack/runtime load pipeline。RF-12 结束后，rendering 不再依赖 dev-only manifest convenience 或 built-in resource shortcuts 来证明 real-content rendering；project assets must import, cook, pack/mount, load, upload, and render through explicit versioned records.

Ordering contract: RF-06/RF-07/RF-08 deliver source schema finalization plus importer/in-tool migration. RF-12 delivers project-level pack manifest, bundle/chunk, runtime mount, and production cooked-load closure. Before RF-12, runtime cannot require cooked-only assets to prove the product path; after RF-12, runtime cannot keep legacy schema dual-read or dev manifest shortcuts as production behavior.

## 2. 非目标

- 不实现完整 Content Browser UI；只补必要 project asset/cook foundation and minimal tool/editor hooks.
- 不让 shipping/runtime target depend on importer/Assimp/JSON/tool-only libraries.
- 不把 `.ductmanifest` dev mounting 当作 shipping bundle contract.
- 不在 runtime 静默迁移旧 resource schema.

## 3. 当前 repo 事实

- `engine/resource/**` has `AssetRegistry`, resource refs, mesh/material/texture/environment resources.
- `tools/asset_importer/**`, `tools/asset_database/**`, `tools/asset_manifest_io/**` exist.
- `docs/architecture/02-systems/06c-cook-pack-pipeline.md` is planned and states no `duct-cook` or pack/bundle target exists.
- Current `/engine` built-ins and dev manifests are not final project cook/pack runtime path.
- Real-content DamagedHelmet GPU E2E exists and is a candidate gate.

## 4. Real entry path

```text
source asset + .ductmeta AssetId
  -> import graph
  -> cook profile
  -> render asset cook records
  -> pack/bundle manifest
  -> runtime mount
  -> AssetRegistry / ResourceRegistry
  -> GPU upload/residency
  -> Forward pipeline render
```

Hard invariants:

- `AssetId` identifies source/project asset; `ArtifactId` identifies import/cook output and is not a project-stable source identity.
- Source path is mutable locator/provenance only, never identity.
- Runtime handle / residency handle is process-local runtime state and must never be serialized as source or artifact identity.
- Cook outputs are deterministic by source hash, tool version, schema version, platform profile, and settings.
- Failed cook cannot overwrite last known good runtime artifact.
- Runtime loads cooked current schema only; migration happens in tool/cook.
- Production environment/sky/IBL assets resolve through cooked `EnvironmentAsset` records in the pack/runtime manifest, not hardcoded `/engine` resource paths or `GpuEnvironmentCache` private built-ins.
- Importer/in-tool migration outputs from RF-06/RF-07/RF-08 are not a substitute for RF-12 pack/runtime mount.

## 5. File targets

- `engine/resource/**`
- `engine/rendering/render_assets/**`
- `tools/asset_database/**`
- `tools/asset_importer/**`
- `tools/asset_manifest_io/**`
- new `tools/cook/**` / `tools/pack/**` under repo-consistent tool target ownership
- `editor-app/**` only for minimal project asset/cook UI hooks if needed
- `resources/engine/**`
- `tests/unit/resource/**`
- `tests/unit/rendering/assets/**` or current rendering tests
- `tests/integration/tools/**`
- `tests/integration/rendering/**`
- `tests/data/**`
- `docs/architecture/02-systems/06a-asset-identity-database.md`
- `docs/architecture/02-systems/06b-import-graph.md` if present
- `docs/architecture/02-systems/06c-cook-pack-pipeline.md`
- `docs/architecture/02-systems/06d-runtime-resource-resolution.md`

## 6. Data contract

Define:

- `RenderCookRecord`
- `ShaderCookRecord`
- `MaterialCookRecord`
- `MeshCookRecord`
- `EnvironmentAsset`
- `EnvironmentCookRecord`
- `CookProfile`
- `CookCacheKey`
- `CookArtifactManifest`
- `PackManifest`
- `BundleMountRecord`
- `CookFailureRecord`
- `CookProvenance`
- `SourceAssetLocator`
- `RuntimeResourceHandleBinding`

Records must include schema versions, tool versions, source hashes, platform profile, dependency asset ids, artifact ids, and output validation hashes.

Identity-domain rules:

- `AssetId`: stable project/source identity from `.ductmeta`.
- `ArtifactId`: deterministic cook/import output identity, changes with schema/profile/source/tool inputs.
- source path: non-identity locator/provenance; moving a source asset must preserve `AssetId`.
- runtime handle/residency handle: non-persistent runtime binding; never appears in pack manifests as identity.
- `EnvironmentAsset`: cooked project asset for environment/sky/IBL payloads, replacing hardcoded engine-resource proof paths for production runtime mode.

## 7. Implementation order

1. Reconfirm asset identity split (`AssetId` vs `ArtifactId`).
2. Define render asset cook records and pack manifest schemas.
3. Add deterministic cook cache key computation.
4. Add interrupted run recovery and last-good protection.
5. Integrate shader/material/mesh/environment cook from RF-06/RF-08/RF-07/current environment resources, consuming their importer/in-tool migration contracts without reintroducing runtime legacy readers.
6. Migrate current `GpuEnvironmentCache` / built-in environment proof path into cooked `EnvironmentAsset` + pack manifest records, with provider residency consumed by RF-14.
7. Add runtime mount path that registers cooked assets directly without tool-only dependencies.
8. Add explicit semantic-domain validation for `AssetId`, `ArtifactId`, source path and runtime/residency handles.
9. Update DamagedHelmet real-content test to use the cook path where feasible.
10. Add docs and validation tools.

## 8. Error handling

Fail visibly for:

- missing `.ductmeta` / invalid source `AssetId`
- stale or incompatible cook artifact
- platform profile mismatch
- schema version mismatch
- partial interrupted cook output
- runtime attempts to load dev/tool-only manifest in shipping path
- source path used as persistent identity
- runtime handle/residency handle serialized into cook/pack identity fields
- production environment asset resolved only through hardcoded engine resource paths

No mtime-only cook cache, no path hash identities, no failed-cook overwrite.

## 9. Tests

Cover:

- cook key determinism.
- interrupted cook recovery.
- source asset move keeps `AssetId`.
- artifact id changes when schema/profile/source changes.
- source path changes do not change identity and are recorded only as locator/provenance.
- runtime handles/residency handles are rejected from persistent cook/pack identity fields.
- cooked `EnvironmentAsset` appears in the pack manifest and loads without hardcoded `/engine` resource shortcuts.
- runtime mounts cooked manifest without tool dependencies.
- render asset round-trip through cook -> load -> upload -> render.
- old schema rejected by production runtime unless a tool/cook migration has produced current cooked records.

Required targets:

```text
duct_test_asset_identity
duct_test_cook_pack
duct_test_render_asset_cook
duct_test_pack_manifest_rejection
duct_test_gpu_real_model_e2e
duct_test_render_asset_pack_runtime
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_asset_identity$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_cook_pack$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_render_asset_cook$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R "^duct_test_pack_manifest_rejection$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_asset_identity$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_cook_pack$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_asset_cook$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_pack_manifest_rejection$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_render_asset_pack_runtime$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_render_asset_pack_runtime$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Render assets have deterministic cook/pack records.
- Runtime can mount/load cooked render assets without importer/tool dependencies.
- DamagedHelmet or equivalent real-content gate proves project asset -> cook -> runtime -> GPU path.
- Asset identity and artifact identity remain separate.
- Source path and runtime/residency handle semantic domains are locked by tests; neither may act as persistent identity.
- Environment/sky/IBL production path uses cooked `EnvironmentAsset` plus pack manifest records and no longer relies on hardcoded resources/engine paths or `GpuEnvironmentCache` private built-ins as proof.
- The RF-06/RF-07/RF-08 migration story is closed through importer/tool/cook, not runtime dual-read compatibility.
- Docs no longer imply dev manifests are final shipping path.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If runtime needs to link importer/database/tool JSON code to load cooked render assets, stop and repair boundary.
- If failed cook can overwrite last-good artifact, stop before proceeding.
- If environment/BRDF LUT/skybox still only works through built-in resource path, RF-12/RF-14 must split ownership correctly.
