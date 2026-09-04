# Batch RF-12 — Render Asset Cook and Render Stack Identity Spec

> **Status**：active executable spec
> **Depends on**：RF-11
> **Architecture authority**：
> [`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md) and
> [`Render Stack Architecture Convergence Plan`](render-stack-architecture-convergence-plan.md)
> **Scope**：shader/material/mesh/environment cook、project asset database、pack/runtime load，
> 以及 Render Stack structural identity / compatibility closure。
> **Language**：Chinese

## 1. 目标

把 RF-06/RF-07/RF-08 的 render asset contracts 接入长期 project cook/pack/runtime load
pipeline，并为后续 Render Stack 建立确定性的 cook identity。

RF-12 结束后：

- rendering 不再依赖 dev-only manifest convenience 或 built-in resource shortcuts 证明
  real-content rendering；
- project render assets 可以经过 import -> cook -> pack -> mount -> load -> residency -> render；
- runtime 只读取当前 cooked schema，不执行 silent migration；
- Render Stack structural inputs、material model、technique/feature versions、semantic contract versions
  与 platform/quality profile 会参与 cook/cache compatibility；
- source identity、cooked artifact identity、resolved stack identity 与 runtime handle 明确分域。

本批次不实现完整 `RenderStackResolver`。它只建立持久/cook 数据合同，使 RF-13～RF-16 后续产生的
真实 stack/technique/material contracts 能够进入同一确定性 pipeline，而不需要重写 RF-12。

## 2. 非目标

- 不实现完整 Content Browser UI。
- 不让 shipping/runtime target 依赖 importer、Assimp、JSON 或 tool-only libraries。
- 不把 `.ductmanifest` dev mounting 当作 shipping bundle contract。
- 不在 runtime 静默迁移旧 resource/schema。
- 不实现通用 plugin runtime、动态加载或 runtime ABI。
- 不把 `LookProfile` 的每个艺术参数都塞进 geometry/material cook key。
- 不用 runtime RHI/residency handles 表示 stack、asset 或 artifact identity。
- 不因本批次只有一个 pipeline/material model 就提前建立大型 extension registry。

## 3. 当前仓库事实

- `engine/resource/**` 已有 `AssetRegistry`、resource refs、mesh/material/texture/environment resources。
- `tools/asset_importer/**`、`tools/asset_database/**`、`tools/asset_manifest_io/**` 已存在。
- 当前 `/engine` built-ins 与 dev manifests 不是最终 project cook/pack runtime path。
- `SceneRenderer` / Forward 已能消费真实 mesh/material/environment residency。
- DamagedHelmet GPU E2E 是 real-content gate 候选。
- 当前正式 material model 只有 StandardPBR；当前正式 pipeline 只有 Forward。
- `RenderStackAsset` / `ResolvedRenderStack` 尚未实现；本批次只能定义 versioned persistence/cook
  identity，不得声称 resolver 已闭合。

## 4. Real entry path

```text
source asset + .ductmeta AssetId
  -> import graph
  -> cook profile
  -> render asset cook records
  -> render-stack structural inputs / compatibility records
  -> pack/bundle manifest
  -> runtime mount
  -> AssetRegistry / ResourceRegistry
  -> GPU upload/residency
  -> selected product RenderPipeline
```

Hard invariants:

- `AssetId` 标识 project/source asset。
- `ArtifactId` 标识 deterministic import/cook output。
- `RenderStackAssetId` 标识持久技术栈资产；它不是 resolved runtime state。
- `ResolvedRenderStackHash` 标识经过验证的 structural composition 与版本集合，不是用户可编辑
  source identity。
- source path 只作为 locator/provenance。
- runtime/resource/residency/RHI handles 只属于 process-local runtime。
- cook output 由 source hash、tool/schema versions、platform profile、settings 与 relevant stack
  structural versions共同决定。
- failed cook 不能覆盖 last-known-good artifact。
- runtime 只加载当前 cooked schema。
- production environment/sky/IBL 必须通过 cooked project assets，不以硬编码 `/engine` 路径作为
  产品证明。
- Look-only 参数不应无条件导致所有 mesh/material/shader artifact 重 cook；只有改变 shader variant、
  resource layout 或 structural compatibility 的输入进入对应 key。

## 5. File targets

- `engine/resource/**`
- `engine/rendering/render_assets/**`
- `engine/rendering/shader_system/**` only where cook/package identity is required
- `tools/asset_database/**`
- `tools/asset_importer/**`
- `tools/asset_manifest_io/**`
- new `tools/cook/**` / `tools/pack/**` under repo-consistent tool ownership
- `editor-app/**` only for minimum project cook/settings hooks
- `resources/engine/**`
- `tests/unit/resource/**`
- `tests/unit/rendering/assets/**`
- `tests/integration/tools/**`
- `tests/integration/rendering/**`
- `tests/data/**`
- relevant architecture docs

## 6. Data contracts

### 6.1 Existing render asset/cook records

Define or finalize:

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

### 6.2 Render Stack identity records

Define persistence/cook-facing records without implementing the runtime resolver:

- `RenderStackAssetId`
- `RenderStackAssetSchemaVersion`
- `RenderStackStructuralRecord`
- `RenderQualityProfileId`
- `MaterialModelVersionRecord`
- `RenderTechniqueVersionRecord`
- `RenderFeatureVersionRecord`
- `RenderSemanticContractVersionRecord`
- `RenderShaderVariantSetRecord`
- `ResolvedRenderStackHash`
- `RenderStackCookCompatibilityReport`

`RenderStackStructuralRecord` must be data-only and may contain:

```text
pipelineFamilyId
enabledStaticModuleIds
allowedTechniqueIds
materialModelIds
postChainStructureId
requiredSemanticContracts
declaredFallbackPolicies
schema/version identities
```

It must not contain:

- runtime object pointers；
- RHI/resource/residency handles；
- mutable active-frame state；
- concrete Forward private class names；
- current Scene sky/environment content；
- editor-only UI state。

### 6.3 Identity-domain rules

| Domain | Meaning | Persistent |
|---|---|---:|
| `AssetId` | stable project/source identity | Yes |
| `ArtifactId` | deterministic cooked/imported output | Yes |
| `RenderStackAssetId` | source identity of stack asset | Yes |
| `ResolvedRenderStackHash` | deterministic resolved structural signature | In cook/pack evidence |
| source path | locator/provenance | No identity |
| runtime resource handle | process-local binding | No |
| residency handle | process-local GPU state | No |
| RHI handle | backend-local live object | No |

### 6.4 Cook-key partitioning

Cook keys must be narrow enough to avoid global rebuilds:

- Mesh geometry artifact depends on mesh source/schema/cook settings and optional meshlet/cluster settings。
- Material artifact depends on material schema/model、shader interface and relevant platform/profile。
- Shader package depends on source、compiler、entry/variant、material/technique contract and backend profile。
- Environment artifact depends on source、bake settings、environment schema。
- Render stack artifact depends on structural ids/versions、platform/quality profile and resolved compatibility。
- Look-only parameter changes should remain runtime/asset data unless they alter compile-time variants。

## 7. Implementation order

1. Reconfirm `AssetId` vs `ArtifactId` ownership and validation。
2. Define render asset cook records and pack manifest schemas。
3. Add deterministic cook cache key computation and last-good protection。
4. Add `RenderStackAssetId` / structural record / resolved hash data contracts。
5. Add version sets for material models、techniques、features and semantics。
6. Partition cook keys to prevent look-only changes from invalidating unrelated artifacts。
7. Integrate shader/material/mesh/environment cook。
8. Migrate current built-in environment proof path into cooked `EnvironmentAsset` records。
9. Add runtime mount path without tool-only dependencies。
10. Add compatibility validation before product pipeline creation。
11. Update real-content GPU E2E to consume cooked current-schema artifacts。
12. Update docs and negative validation tools。

## 8. Error handling

Fail visibly for:

- missing/invalid `.ductmeta` or source `AssetId`；
- stale/incompatible cook artifact；
- platform/profile mismatch；
- schema or extension-version mismatch；
- partial interrupted cook output；
- shipping runtime attempts to load dev/tool-only manifest；
- source path used as identity；
- runtime/residency/RHI handle serialized as persistent identity；
- unresolved material model/technique/semantic version referenced by stack record；
- stack structural hash mismatch with packed shader/material variants；
- production environment resolves only through hardcoded built-in path；
- failed cook would overwrite last-known-good artifact。

No mtime-only cache、path-hash identity、runtime schema migration or hidden compatibility fallback。

## 9. Tests

Cover:

- cook key determinism；
- interrupted cook recovery；
- source asset move preserves `AssetId`；
- artifact id changes when source/schema/profile/tool inputs change；
- source path changes do not change identity；
- runtime/residency/RHI handles rejected from persistent records；
- `RenderStackAssetId` and `ResolvedRenderStackHash` cannot be confused；
- technique/material/semantic version change invalidates only relevant artifacts；
- LookProfile runtime-only change does not invalidate unrelated mesh artifacts；
- cooked `EnvironmentAsset` appears in pack manifest and loads without hardcoded shortcut；
- runtime mounts cooked manifest without tool dependencies；
- render asset round trip through cook -> load -> upload -> render；
- incompatible stack/shader/material variant set fails before frame execution。

Required targets:

```text
duct_test_asset_identity
duct_test_cook_pack
duct_test_render_asset_cook
duct_test_render_stack_cook
duct_test_pack_manifest_rejection
duct_test_gpu_real_model_e2e
duct_test_render_asset_pack_runtime
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_asset_identity
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_cook_pack
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_asset_cook
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_render_stack_cook
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_(asset_identity|cook_pack|render_asset_cook|render_stack_cook|pack_manifest_rejection)$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Render assets have deterministic versioned cook/pack records。
- Runtime loads current cooked assets without importer/tool dependencies。
- Asset、artifact、stack source、resolved stack and runtime handle identities remain separate。
- Render stack structural versions participate in compatibility/cook evidence。
- Cook-key partitioning avoids global rebuilds for look-only changes。
- Real content proves project asset -> cook -> mount -> residency -> pipeline render。
- Environment/sky/IBL production path no longer relies on hardcoded built-in proof paths。
- Old schema upgrade happens in importer/cook, not runtime。
- Missing/incompatible stack variants fail before rendering，without silent replacement。
- GPU gate remains strict and backend labels stay accurate。

## 12. Stop conditions

- Runtime links importer/database/tool JSON code。
- A failed cook can replace last-good output。
- Source path or runtime handle becomes identity。
- `ResolvedRenderStackHash` is manually authored or used as source asset identity。
- Look-only values are indiscriminately added to every cook key。
- Stack records serialize Forward/private RHI implementation details。
- Built-in environment path remains the only production proof。
- Runtime dual-reads old and new schemas。
- A one-implementation extension registry is introduced solely to satisfy future wording。
