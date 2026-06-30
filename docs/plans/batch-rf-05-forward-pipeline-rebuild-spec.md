# Batch RF-05 — Forward Pipeline Rebuild Spec

> Status: implemented historical spec; RF-11 D3D12 status is authoritative in CODEBASE_REALITY and the RF-11 closeout docs
> Depends on: RF-04
> Scope: rebuild current PBR/sky/tonemap scene path on `IRenderPipeline` and `render_runtime`
> Language: Chinese

## 1. 目标

用 RF-01 到 RF-04 的新地基重建当前可运行主线：Forward PBR scene、sky/IBL、tonemap、viewport/swapchain output。RF-05 创建 `render_runtime` composition target 和 `pipelines/forward`，替换 RF-02 migration-only forward composition。

完成后，第一阶段最低闭环成立：product scene rendering 经过 `RenderSetup` / `RenderFrameLifecycle` / `IRenderPipeline` / `RenderItemBatch` / FrameGraph 访问契约。

## 2. 非目标

- 不实现 RF-06 material schema finalization。
- 不实现 RF-08 shader library/pipeline cache。
- 不实现 RF-09 full FrameGraph barrier/aliasing/culling。
- 不实现 RF-11 D3D12 draw parity；本条描述 RF-05 当时边界。RF-11 后 D3D12 Forward/resource/draw 现状以
  `docs/architecture/CODEBASE_REALITY.md` 和 RF-11 closeout docs 为准。
- 不保留旧 app-owned forward implementation as parallel product path.

## 3. 当前 repo 事实

- `engine/application/scene_preview_render_path.*` is the current product scene preview path before migration.
- `engine/rendering/scene_renderer/**` currently owns ECS extraction and GPU caches; RF-04 must already have moved public output to `RenderItemBatch`.
- `engine/rendering/postprocess/tonemap_pass.*` contains current Reinhard tonemap pass.
- `engine/rendering/frame_graph/**` has RF-03 access declaration contract.
- `engine/rendering/rhi_dispatch/**` owns public backend factory/adapter/presentation dispatch.
- `shaders/**` contains current checked-in shader assets.

## 4. Entry path

```text
Application scene adapter
  -> render_runtime::RenderRuntimeInstance
  -> render_core::IRenderPipeline / ForwardRenderPipeline
  -> SceneRenderer::Extract -> RenderItemBatch
  -> TraditionalGeometryBackend migration bridge
  -> FrameGraph declared resources
  -> RHI dispatch submit/present
```

Hard invariants:

- `ForwardRenderPipeline` consumes `RenderItemBatch`, not old public `DrawCommand`.
- Forward public contract does not encode shader path strings, manual bind group layout, fixed `StaticMeshVertex` stride, or Vulkan descriptor-set assumptions.
- Existing shader/manual layout/fixed vertex path may exist only as marked migration bridge until RF-08/RF-07.
- RF-02 migration-only owner is deleted or replaced.

## 5. File targets

Create:

- `engine/rendering/render_runtime/**`
- `engine/rendering/render_runtime/CMakeLists.txt`
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/pipelines/forward/CMakeLists.txt`

Update:

- `engine/rendering/CMakeLists.txt`
- `engine/rendering/scene_renderer/**`
- `engine/rendering/postprocess/**`
- `engine/application/scene_preview_render_path.*`
- `shaders/**`
- `tests/unit/rendering/**`
- `tests/integration/rendering/**`
- `tests/data/rendering/golden/**` if deterministic golden artifacts are introduced
- relevant architecture docs/front-matter

## 6. Implementation order

1. Confirm RF-04 removed product dependency on old public `DrawCommand`.
2. Create `duct_render_runtime` as composition target.
3. Create `duct_render_pipeline_forward` or repo-consistent target name for `pipelines/forward`.
4. Implement `ForwardRenderPipeline` and `ForwardRenderPipelineInstance`.
5. Define forward frame resources:
   - scene color
   - depth
   - viewport texture output
   - swapchain output
   - optional environment/sky resources via current migration bridge
6. Define pipeline slots:
   - scene opaque
   - sky
   - tonemap/post handoff
   - final output
7. Wire `SceneRenderer::Extract` + `RenderItemBatch` consumption.
8. Keep `TraditionalGeometryBackend` as internal bridge only.
9. Move current PBR/sky/tonemap execution from app/migration owner into forward pipeline instance.
10. Delete RF-02 migration-only forward owner.
11. Add diagnostics for unsupported backend, missing required resources, shader mismatch, material/mesh invalid state.
12. Add tests and GPU smoke/golden gates.

## 7. Data and ownership rules

- `render_runtime` owns runtime assembly and selected pipeline instance.
- `render_core` owns contracts and registry descriptors.
- `ForwardRenderPipeline` owns frame composition logic.
- `SceneRenderer` owns scene extraction only.
- `FrameGraph` owns frame resources/pass declarations.
- RHI dispatch remains the only public backend factory/adapter/presentation owner.

## 8. Error handling

Fail visibly for:

- selected backend lacks required forward feature.
- shader bytecode format not supported by backend.
- missing required depth/color output.
- material model unsupported by the forward pipeline.
- environment/IBL required by setup but missing.
- graph compile failure or lifecycle submit failure.

No fallback to clear, default shader, default material, default sky, or alternate backend unless explicitly selected by capability negotiation and reported in diagnostics.

## 9. Tests

Add or update:

- `duct_test_forward_pipeline` for pipeline creation, invalid setup, registry descriptor, required output validation.
- `duct_test_render_runtime` for assembly and shutdown order.
- existing scene renderer tests to ensure render items feed forward pipeline.
- GPU integration scene path smoke through Vulkan.
- required `duct_test_forward_real_model_golden`; deterministic camera, exposure, seed/time/interpolation and asset inputs must be locked inside the test profile.

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_forward_pipeline
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_render_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_scene_renderer
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_postprocess
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_render_runtime$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_postprocess$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_runtime$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_renderer$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_postprocess$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_forward_real_model_golden$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_gpu_real_model_e2e$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_real_model_golden$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- `render_runtime` and forward pipeline targets exist and are architecture-documented.
- Product scene path runs through `ForwardRenderPipeline`.
- RF-02 migration-only forward owner is removed or no longer reachable from product scene path.
- App/editor no longer own renderer technique details.
- Vulkan forward smoke passes; D3D12 draw parity was intentionally left to RF-11 and is no longer
  described by this historical RF-05 acceptance line.
- `duct_test_forward_real_model_golden` is a required RF-05 target, not an optional candidate.
- No shader path string/manual bind layout/fixed vertex stride becomes the forward public contract.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If forward pipeline needs old public `DrawCommand`, return to RF-04.
- If `render_runtime` starts defining new public RHI factory/adapter dispatch, stop and use `duct_rhi_dispatch`.
- If D3D12 failure is hidden as Vulkan fallback, stop and fix capability negotiation.
- If app/editor must include pipeline private headers, stop and repair module boundary.
