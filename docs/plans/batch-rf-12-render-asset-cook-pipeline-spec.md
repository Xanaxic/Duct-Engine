# Batch RF-12 — Render Asset Cook Pipeline Spec

> Status: active executable spec
> Depends on: RF-11
> Scope: shader/material/mesh/environment cook, project asset database, pack/runtime load closure
> Language: Chinese

## 1. 目标

把 RF-06/RF-07/RF-08 的 render asset contracts 接入长期 project cook/pack/runtime load pipeline。RF-12 结束后，rendering 不再依赖 dev-only manifest convenience 或 built-in resource shortcuts 来证明 real-content rendering；project assets must import, cook, pack/mount, load, upload, and render through explicit versioned records.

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
- Cook outputs are deterministic by source hash, tool version, schema version, platform profile, and settings.
- Failed cook cannot overwrite last known good runtime artifact.
- Runtime loads cooked current schema only; migration happens in tool/cook.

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
- `EnvironmentCookRecord`
- `CookProfile`
- `CookCacheKey`
- `CookArtifactManifest`
- `PackManifest`
- `BundleMountRecord`
- `CookFailureRecord`
- `CookProvenance`

Records must include schema versions, tool versions, source hashes, platform profile, dependency asset ids, artifact ids, and output validation hashes.

## 7. Implementation order

1. Reconfirm asset identity split (`AssetId` vs `ArtifactId`).
2. Define render asset cook records and pack manifest schemas.
3. Add deterministic cook cache key computation.
4. Add interrupted run recovery and last-good protection.
5. Integrate shader/material/mesh/environment cook from RF-06/RF-08/RF-07/current environment resources.
6. Add runtime mount path that registers cooked assets directly without tool-only dependencies.
7. Update DamagedHelmet real-content test to use the cook path where feasible.
8. Add docs and validation tools.

## 8. Error handling

Fail visibly for:

- missing `.ductmeta` / invalid source `AssetId`
- stale or incompatible cook artifact
- platform profile mismatch
- schema version mismatch
- partial interrupted cook output
- runtime attempts to load dev/tool-only manifest in shipping path

No mtime-only cook cache, no path hash identities, no failed-cook overwrite.

## 9. Tests

Cover:

- cook key determinism.
- interrupted cook recovery.
- source asset move keeps `AssetId`.
- artifact id changes when schema/profile/source changes.
- runtime mounts cooked manifest without tool dependencies.
- render asset round-trip through cook -> load -> upload -> render.

Suggested targets:

```text
duct_test_asset_database
duct_test_import_manifest_build
duct_test_cook
duct_test_pack_manifest
duct_test_runtime_resource_resolution
duct_test_gpu_real_model_e2e
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "duct_test_(asset_database|import_manifest_build|cook|pack|runtime_resource)"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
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
- Docs no longer imply dev manifests are final shipping path.

## 12. Stop conditions

- If runtime needs to link importer/database/tool JSON code to load cooked render assets, stop and repair boundary.
- If failed cook can overwrite last-good artifact, stop before proceeding.
- If environment/BRDF LUT/skybox still only works through built-in resource path, RF-12/RF-14 must split ownership correctly.

