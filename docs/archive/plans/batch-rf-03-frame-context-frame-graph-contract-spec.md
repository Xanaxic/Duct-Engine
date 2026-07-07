# Batch RF-03 — FrameContext and FrameGraph Contract Spec

> Status: active executable spec
> Depends on: RF-02
> Scope: prevent raw/public frame resource state from leaking outside FrameContext and FrameGraph
> Language: Chinese

## 1. 目标

把 RF-01/RF-02 的 lifecycle 接到可执行的 frame resource access contract：pass 必须声明资源读写、阶段、queue intent、imported ownership 和 lifetime，不能通过捕获裸 RHI resource 或 app-owned state 绕过 FrameGraph。

RF-03 是 FrameGraph 工业化前的访问边界批次，不要求完成自动 barrier/aliasing/pass culling。

## 2. 非目标

- 不实现 RF-09 的完整 FrameGraph v1/v2：自动 barrier、aliasing、queue scheduling、pass culling 仍后置。
- 不重建 Forward pipeline。
- 不迁移 material/mesh/shader schema。
- 不把 current v0 FrameGraph 直接宣称为工业完成状态。

## 3. 当前 repo 事实

- `engine/rendering/frame_graph/**` 当前提供 builder-only pass registration、compile plan、basic validation、sequential execution。
- `engine/rendering/rhi/**` exposes public RHI resource handles and command list API。
- `engine/rendering/scene_renderer/**` and `engine/rendering/postprocess/**` currently participate in graph/build paths.
- `tests/unit/rendering/test_frame_graph.cpp` exists and is the current FrameGraph unit coverage anchor.

## 4. Entry path

```text
RenderFrameLifecycle::BeginGraphBuild
  -> FrameContext created for current frame token/slot/serial
  -> FrameGraph builder pass declarations
  -> compile validation
  -> execution plan
  -> submit through lifecycle
```

Hard invariants:

- A pass cannot read/write undeclared resources.
- Imported swapchain/viewport/offscreen resources must carry explicit ownership and extent policy.
- A callback cannot persist raw RHI resource handles across pass/frame boundaries.
- No pass may access stale output resources after resize/out-of-date.

## 5. File targets

Update or create:

- `engine/rendering/frame_graph/**`
- `engine/rendering/render_core/frame_context.h`
- `engine/rendering/render_core/frame_context.cpp`
- `engine/rendering/rhi/**` only if new public frame resource descriptors are needed
- `engine/rendering/scene_renderer/**`
- `engine/rendering/postprocess/**`
- `tests/unit/rendering/test_frame_graph.cpp`
- `tests/unit/rendering/render_core/**` if created in RF-01
- `tests/integration/rendering/**` only for existing path adaptation

## 6. Contracts to add

Define or refine:

- `FrameResourceId`
- `FrameTextureDesc`
- `FrameBufferDesc`
- `FrameAccessIntent`
- `FrameAccessStage`
- `FrameQueueIntent`
- `ImportedResourceOwnership`
- `FrameResourceLifetime`
- `FramePassDeclaration`
- `FrameGraphValidationError`

Accessors:

- frame resources can be resolved only through `FrameContext` / pass execution context.
- public contexts expose views/handles scoped to the active pass, not long-lived owner handles.

## 7. Implementation order

1. Inventory current direct raw RHI resource use in scene renderer, postprocess, application, and integration tests.
2. Extend FrameGraph resource declarations with read/write/stage/queue/ownership fields.
3. Add validation for undeclared access, conflicting declarations, invalid imported ownership, missing extent, and stale output serial.
4. Update `FrameContext` to be the only accessor for per-frame resources.
5. Migrate current `scene_renderer` and `postprocess` usage to declare resources before access.
6. Preserve current sequential execution semantics, but make the contract ready for RF-09 barrier synthesis.
7. Add tests for invalid declarations and valid imported swapchain/viewport texture resources.

## 8. Error handling

FrameGraph compile must return `Result<FrameGraphCompilePlan>` or equivalent explicit error. Invalid resource access must not be ignored or downgraded to no-op.

Required diagnostics include:

- pass name
- resource id
- requested access
- declared access
- frame serial/slot where useful
- imported output owner

## 9. Tests

Cover:

- pass reads undeclared texture: fails.
- pass writes undeclared buffer: fails.
- imported swapchain texture without ownership/extent: fails.
- viewport texture with one-frame-latency policy is accepted only when declared as viewport texture output.
- stale serial/extent resource cannot be consumed after resize.
- valid current scene + tonemap graph still compiles.

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_frame_graph
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_frame_context
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_postprocess
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_frame_context$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_postprocess$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_graph$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_frame_context$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_postprocess$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Frame resource access has explicit declaration and validation.
- Current product scene path still compiles and executes through the constrained context.
- No pass callback needs to persist raw RHI resources outside its scoped execution context.
- RF-09 can add barrier/aliasing/culling without changing the public pass declaration model again.

## 12. Stop conditions

- If a current pass requires hidden global resource state to run, stop and expose the missing resource in FrameContext.
- If imported output lifetime cannot express editor viewport + swapchain composition, stop and revisit RF-02 lifecycle/output policy.
- If validation would require Vulkan-only layout state in public FrameGraph contract, stop and introduce backend-neutral state first.
