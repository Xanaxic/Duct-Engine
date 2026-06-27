# Batch RF-02 — Product Entry Path Migration Spec

> Status: active executable spec
> Depends on: RF-01
> Scope: force real product scene rendering entry through `RenderSetup` / `RenderFrameLifecycle`
> Language: Chinese

## 1. 目标

把真实 scene rendering 产品路径接入 RF-01 的 `render_core` contract。`application` 继续拥有 app loop、window、project path、borrowed services 和 `app::IRenderPath` adapter，但不再直接拥有 renderer 技术决策。

RF-02 允许保留迁移期 engine-layer legacy preview composition，但必须命名为 migration-only，且 RF-05 负责删除/替换。RF-02 不创建最终 `render_runtime` target。

## 2. 非目标

- 不实现 `ForwardRenderPipeline`。
- 不迁移 material/mesh/shader schema。
- 不把 old app-owned forward path 包装成最终 renderer abstraction。
- 不把 ImGui/editor frame sequence 做成第二套 swapchain owner。

## 3. 当前 repo 事实

- `engine/application/render_path.h` defines app-level `IRenderPath`.
- `engine/application/scene_preview_render_path.*` is current scene preview/product scene path.
- `engine/application/game_loop.cpp` drives event polling and rendering order.
- `editor-app/app/editor_render_path.*` and related editor ImGui frame files own editor product rendering glue.
- `labs/ui_lab/**` and `labs/rendering_lab/**` are opt-in leaf apps and may keep lab-specific wrappers, but production code must not depend on labs.

## 4. Real entry path

Target path after RF-02:

```text
Application::Create
  -> create RHI / app services
  -> build RenderSetupDesc for scene product path
  -> RenderSetup validation + capability negotiation
  -> AppSceneRenderPathAdapter
  -> RenderFrameLifecycle frame begin/acquire/build/submit/present/abort
  -> migration-only engine scene preview composition
```

Hard invariants:

- Product scene rendering cannot bypass `RenderSetup`.
- Each swapchain frame has one acquire/submit/present owner: `RenderFrameLifecycle`.
- Editor viewport texture rendering and ImGui final swapchain pass must share one lifecycle frame.
- Clear/triangle/textured_quad remain test/lab/sample paths and do not become alternate scene product paths.

## 5. File targets

Update or create:

- `engine/application/render_path.h`
- `engine/application/create_render_path.h`
- `engine/application/create_render_path.cpp` if extraction is needed
- `engine/application/scene_preview_render_path.h`
- `engine/application/scene_preview_render_path.cpp`
- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`
- `engine/application/CMakeLists.txt`
- `editor-app/app/editor_render_path.*`
- `editor-app/app/project_launcher_render_path.*`
- `editor-app/app/editor_imgui_frame_scope.*`
- `editor-app/app/editor_product_ui_backend.*` if present or needed
- `labs/ui_lab/ui_lab_render_path.cpp`
- `labs/rendering_lab/rendering_lab_render_path.cpp`
- tests under `tests/unit/application/**`
- tests under `tests/unit/rendering/**`

## 6. Implementation order

1. Re-check existing render-path creation in `CreateRenderPath` and `Application::Create`.
2. Add `AppSceneRenderPathAdapter` implementing `duct::app::IRenderPath`.
3. Adapter holds RF-01 `render_core` setup/lifecycle state and borrows app services only through explicit contexts.
4. Move current scene shader/pipeline/sky details out of application into a named engine-layer migration-only owner.
5. Wire `ScenePreviewRenderPath` creation through `RenderSetupDesc`.
6. Ensure resize, output mode changes, device-lost, and shutdown route through `RenderFrameLifecycle`.
7. Convert editor scene viewport flow to one lifecycle frame with explicit phases:
   - `UiLayoutPhase`
   - `SceneViewportPhase`
   - `UiDrawPhase`
8. Keep `clear`, `triangle`, and `textured_quad` as explicit smoke/sample modes; they must not satisfy scene product contract.
9. Add tests for creation failure, lifecycle state errors, editor composite frame ownership, and no silent fallback.

## 7. Error handling

All of these fail visibly:

- missing required render setup field
- unsupported backend feature
- stale swapchain extent
- viewport texture extent policy not declared
- output mode change without resource recreation
- device-lost or out-of-date swapchain during active frame
- missing migration-only scene preview owner

Do not fall back to clear mode when scene setup fails.

## 8. Tests

Add or update tests for:

- `CreateRenderPath("scene")` creates the adapter path and requires `/engine` only when scene/editor path needs it.
- unknown mode still fails, no clear fallback.
- scene product path calls `RenderSetup` validation before frame start.
- lifecycle abort happens when graph build fails.
- editor composite frame has one `RenderFrameLifecycle` owner for viewport texture + final swapchain output.
- labs remain leaf and do not become production dependency.

## 9. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_render_core
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_application_render_path
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_scene_preview_lifecycle
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_application_render_path$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_scene_preview_lifecycle$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_application_render_path$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_scene_preview_lifecycle$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 10. Acceptance criteria

- Scene product path is forced through `RenderSetup` / `RenderFrameLifecycle`.
- Application remains app adapter/lifecycle caller, not renderer domain owner.
- RF-02 transition owner is engine-layer and migration-only, with RF-05 removal responsibility documented.
- No product path uses two independent swapchain frame owners.
- Failure paths return `Result` errors and diagnostics; no silent clear fallback.

## 11. Stop conditions

- If current app/editor path cannot share a single lifecycle frame without product behavior changes, stop and document the exact missing UI phase contract.
- If migration-only owner needs application or editor-app includes, stop and redesign.
- If RF-02 starts depending on future `pipelines/*`, `shader_system`, or `render_assets`, stop and split.
