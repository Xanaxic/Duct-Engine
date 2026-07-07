# Batch RF-04 — Scene Extraction and RenderItemBatch Spec

> Status: active executable spec
> Depends on: RF-03
> Scope: replace scene renderer public draw-command output with backend-neutral render items
> Language: Chinese

## 1. 目标

把 `SceneRenderer` 的 public output 从 RHI/backend-level `DrawCommand` 升级为 backend-neutral `RenderItemBatch` / `VisibilitySet`。RF-04 是 RF-05 Forward pipeline 的前置条件；RF-05 不得基于旧 public `DrawCommand` 建新 pipeline。

## 2. 非目标

- 不实现最终 Forward pipeline。
- 不迁移 material/mesh/shader schema。
- 不新增 scene_renderer-owned GPU residency/cache owner。
- 不实现 GPU-driven culling；CPU frustum culling 可以保留，但 contract 必须允许 GPU visibility 替换。

## 3. 当前 repo 事实

- `engine/rendering/scene_renderer/scene_renderer.*` currently performs ECS draw collection.
- 旧 public draw-command header/API has been removed; backend-local draw payload now belongs to the selected geometry backend or test-private render path.
- `SceneRenderer` currently owns/uses `GpuMeshCache`, `GpuMaterialCache`, `GpuTextureCache`, `GpuEnvironmentCache`, `RenderEnvironmentSystem`, `RenderLightingSystem`, and metrics.
- `docs/architecture/01-core/03c-rendering-scene.md` says current renderer outputs draw data and has CPU culling v0; GPU-driven visibility and mesh shader path are future.

## 4. Entry path

```text
SceneWorld / ECS components / ResourceRegistry
  -> SceneRenderer::Extract(...)
  -> VisibilitySet
  -> RenderItemBatch
  -> RF-05 ForwardRenderPipeline consumes render items
  -> GeometryBackend converts render items to backend draw/dispatch commands
```

Hard invariants:

- `RenderItemBatch` contains scene/pipeline-neutral render intent, not RHI handles as public contract.
- `DrawCommand` is demoted to `TraditionalGeometryBackend` internal data or migration-only implementation detail.
- Render items use stable scene/resource identities where needed; runtime handles cannot become persistent identity.
- `scene_renderer` cannot grow new residency/cache ownership in this batch.

## 5. File targets

Update or create:

- `engine/rendering/scene_renderer/render_item.h`
- `engine/rendering/scene_renderer/render_item_batch.h`
- `engine/rendering/scene_renderer/visibility/**`
- `engine/rendering/scene_renderer/scene_renderer.h`
- `engine/rendering/scene_renderer/scene_renderer.cpp`
- `engine/rendering/scene_renderer/CMakeLists.txt`
- `engine/rendering/pipelines/forward/**` only if a minimal internal traditional geometry backend home is needed
- tests under `tests/unit/rendering/**`
- integration tests under `tests/integration/rendering/**`

## 6. Data model

Define `RenderItem` fields only for scene extraction contract:

- source scene entity identity for diagnostics/debug selection, not persistent replacement.
- mesh/material/resource references or resolved CPU resource identity sufficient for RF-05.
- world transform and previous transform placeholder.
- render queue and sort key.
- submesh/range id.
- visibility classification.
- instance range placeholder.
- motion vector placeholder.
- material model id placeholder but not final RF-06 material schema.

Contributor seams must exist in the `RenderItemBatch` contract, even if the first implementation only populates static mesh items:

- `SkinningProvider` / `DeformerProvider`: skinned render item data, current/previous pose, motion vector input.
- `ParticleRenderSource`: billboard/mesh particle render items, transparent queue and simulation buffer references.
- `TerrainPatchProvider`: terrain patch items, LOD/clipmap identity and material layer indirection.
- `ProceduralRenderSource`: compute-generated geometry buffers and indirect-args ownership.

If any of these contributors is intentionally out of RF-04 implementation scope, it must still be represented as an explicit non-goal with a stable seam. Do not require later batches to change `RenderItemBatch`'s basic shape to add them.

Define `RenderItemBatch`:

- immutable after extraction for a frame.
- owns compact vectors/spans of render items and visibility data.
- carries frame serial and extraction diagnostics.
- does not own GPU resources.

Define `VisibilitySet`:

- CPU frustum culling results for now.
- no serialized state.
- replacement-ready for GPU visibility in RF-15.

## 7. Implementation order

1. Inventory `SceneRenderer::GetDrawCommands()` and all call sites.
2. Add `RenderItem`, `RenderItemBatch`, `VisibilitySet` with tests.
3. Change extraction to produce render items.
4. Keep old `DrawCommand` only behind an internal conversion layer needed by current rendering path.
5. Update metrics to count matched, visible, culled, skipped, invalid resource, generated render items, and conversion errors separately.
6. Add explicit migration comments and TODO ownership only where RF-05/RF-10/RF-14 own cleanup.
7. Update tests from public draw command expectations to render item expectations.
8. Ensure no new GPU residency/cache policy is added to scene renderer.

## 8. Error handling

Invalid resource/material/mesh references must produce extraction diagnostics and `Result` error where current renderer contract requires hard failure. Missing optional texture slots must not be silently reclassified as successful material schema; RF-06 owns final fallback policy.

## 9. Tests

Cover:

- empty world produces empty `RenderItemBatch`.
- visible static mesh produces one render item with stable queue/sort key.
- culled mesh remains represented in visibility/metrics but not draw-ready item list if policy requires.
- missing mesh/material errors are visible and counted.
- previous transform/motion placeholder is populated deterministically.
- `SceneRenderer::GetDrawCommands()` is removed from product public API or marked non-product/internal only.

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_scene_renderer
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_render_item
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_visibility
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_render_item$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_visibility$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_item$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_visibility$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_scene_renderer$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Public scene renderer output is `RenderItemBatch` / `VisibilitySet`, not RHI-level `DrawCommand`.
- Existing scene rendering path still runs via an internal/migration conversion layer until RF-05.
- Metrics distinguish extraction, visibility, resource, and conversion failures.
- No new residency/cache owner is introduced in `scene_renderer`.
- RF-05 can consume render items without reading old public draw commands.
- Skinned, particle, terrain and procedural contributors have either stable `RenderItemBatch` seams or explicit non-goal entries that do not require changing the base contract later.

## 12. Stop conditions

- If RF-04 ends with `SceneRenderer::GetDrawCommands()` still on the product public path, do not start RF-05.
- If `RenderItemBatch` needs backend-specific handles to express normal scene data, stop and fix the geometry backend boundary.
- If residency or descriptor lifetime semantics remain in scene renderer as new policy, stop and split with RF-10.
