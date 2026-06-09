# Duct Engine Editor UI Foundation — Batch Execution Spec

Repo: `Xanaxic/Duct-Engine`
Reviewed baseline: `ba120f46ca2aef072ea362f1b5e72896f52cc125`
Source plan: `docs/implementation/editor-ui-foundation.md`

---

## 0. 总入口：所有 batch 共用前置条件

每个次级模型开工前必须先读：

1. `AGENTS.md`
2. `docs/architecture/CODEBASE_REALITY.md`
3. `docs/implementation/editor-ui-foundation.md`
4. 当前 batch 涉及的 `docs/architecture/**` 模块文档
5. `docs/engineering/agent-coding-guidelines.md`
6. `docs/engineering/project-coding-overrides.md`

### 全局执行原则

- 只按真实代码实现，不把 planned 文档当成已实现事实。
- 遵守层级依赖，禁止反向依赖。
- 所有可失败操作走 `Result<T>` / `Result<void>`。
- 禁止 silent fallback。
- 禁止 shortcut 架构。
- public API、依赖、workflow、architecture-visible contract 改动，必须同步对应文档和 archmap。
- 构建、测试、include boundary、archmap、shader validation 没跑完，不能宣告完成。
- 无法执行某个验证命令时，必须写成 blocking caveat，不能写“应该没问题”。
- 当源计划中的路径/API 声明与当前代码或本 batch spec 冲突时，以当前代码和本 spec 的 corrected contract 为准，不沿用源计划旧路径。

### 每个 batch 的完成报告格式

```md
## Batch Completion Report

Batch: E?
Base commit:
Head commit / local diff summary:

### Files read before coding
- [x] AGENTS.md
- [x] docs/architecture/CODEBASE_REALITY.md
- [x] docs/implementation/editor-ui-foundation.md
- [x] ...

### Required tasks
- [x] task 1 — evidence: file/function/test
- [x] task 2 — evidence: file/function/test
- [x] task 3 — evidence: file/function/test

### Anti-shortcut gates
- [x] No forbidden include
- [x] No reverse dependency
- [x] No silent fallback
- [x] No runtime handle/path hash/magic ID used as persistent identity
- [x] Docs updated for public API / dependency / workflow changes
- [x] Generated architecture outputs refreshed when needed

### Verification commands run
- [x] command — result
- [x] command — result

### Known caveats
- none / exact blocking caveat with reason
```

禁止使用这些完成话术：

- `should work`
- `not tested but`
- `implemented the idea`
- `left as future work`
- `minor cleanup remaining`

---

## 1. Batch Graph

执行顺序固定：

```text
E0 -> E1 -> E2 -> E3 -> E4 -> E5
```

并行规则：

- E1 和 E2 是强生命周期链路，必须单模型串行执行。
- E3 和 E4 默认串行执行。若要并行，E2 必须先落地稳定 panel registration seam，且 E3/E4 只追加独立 panel 文件，不同时改 panel registry/framework/CMake 聚合点。
- E5 必须等 E3、E4 都完成后收口。
- 多模型不得同时抢改 `imgui_backend`、render path、Application event loop、RHI frame lifecycle、`editor_panels` registry/framework/CMake 聚合点。

---

# E0 — Dependencies, Targets, Application Hooks, Include Boundaries

## Mission

建立 editor foundation 的工程骨架和 public application 接入点。E0 只打地基：依赖、CMake target、Application render-path factory、event-routing public API、include boundary、archmap/docs、Linux shader gate。

E0 不接 ImGui，不画 UI。

## Mandatory Reading

- `docs/implementation/editor-ui-foundation.md`
- `editor-app/CMakeLists.txt`
- `engine/application/application.h`
- `engine/application/application.cpp`
- `engine/application/render_path.h`
- `engine/application/game_loop.cpp`
- `engine/application/internal/application_internal.h`
- `tools/check_include_boundaries.py`
- `tools/run_wsl_linux_verification.ps1`
- `docs/architecture/04-editor/11-editor.md`
- `docs/architecture/05-infrastructure/12-application.md`
- `docs/architecture/05-infrastructure/15-build-system.md`

## Tasks

### Dependency manifest

- [ ] Modify `vcpkg.json`.
- [ ] Add `imgui`.
- [ ] Enable only v0-needed features:
  - [ ] `freetype`
  - [ ] `docking-experimental`
- [ ] Do not add:
  - [ ] `sdl3-binding`
  - [ ] `vulkan-binding`
  - [ ] `imguizmo`
  - [ ] `implot`
  - [ ] `imnodes`

### ImGui CMake package wiring

- [ ] Add `find_package(imgui CONFIG REQUIRED)` in the owning CMake file for `duct_imgui_backend`.
- [ ] Link `duct_imgui_backend` to `imgui::imgui` as a public editor-ui substrate.
- [ ] Keep ImGui SDL/Vulkan binding headers out of public include paths and contracts.

### Target split

- [ ] Keep executable target name `duct_editor`.
- [ ] Add L11 static lib `duct_editor_panels`.
- [ ] Add L12 static lib `duct_editor_app`.
- [ ] Make executable `duct_editor` compile only entry/main/resource files.
- [ ] Link `duct_editor` against `duct_editor_app`.

### New empty/static-lib targets

Create minimal self-contained placeholder `.h/.cpp` for each:

- [ ] `duct_imgui_backend`
- [ ] `duct_editor_widgets`
- [ ] `duct_editor_ui`
- [ ] `duct_editor_framework`
- [ ] `duct_editor_panels`
- [ ] `duct_editor_app`

> 注：`duct_editor_panels` / `duct_editor_app` 已在 Target split 建过，此处只补占位 `.h/.cpp`，不重复建目标。

### Directory and naming anchors

落地路径与命名按源计划 §5，不要各 batch 各放各的：

- [ ] `engine/ui/imgui_backend/` → `duct_imgui_backend`（`imgui_context`、`imgui_font_atlas`、`imgui_rhi_renderer`、`imgui_platform_input`）。
- [ ] `engine/ui/editor_widgets/` → `duct_editor_widgets`。
- [ ] `engine/ui/editor_ui/` → `duct_editor_ui`。
- [ ] `engine/ui/editor_framework/` → `duct_editor_framework`。
- [ ] `engine/ui/editor_panels/` → `duct_editor_panels`（L11，纯面板，不依赖 `duct_application`）。
- [ ] `editor-app/app/` → `duct_editor_app`（L12 app 边界；落 `editor-app/` 树或 `engine/application` 邻域，不进 `engine/ui/`）。
- [ ] Namespaces: `duct::imgui_backend` / `duct::editor_widgets` / `duct::editor_ui` / `duct::editor_framework` / `duct::editor`（panels/app/可执行同属 `duct::editor`）。
- [ ] 文件 `snake_case.h/.cpp`；类型 `PascalCase`；私有状态 `camelCase_`；常量 `kPascalCase`。
- [ ] 具体落点（`engine/ui/` 下还是平铺）以 `module-registry` 与现有 `engine/` 结构为准，确认后写回源计划 §5。

### Application render-path factory

- [ ] Add public `ApplicationDesc::RenderPathFactory`.
- [ ] Empty factory preserves known config-driven runtime modes (`clear`/`triangle`/`textured_quad`/`scene`).
- [ ] Built-in `clear` mode remains an explicit clear-only runtime mode and is not confused with external factory failure.
- [ ] Factory `Err` fails initialization visibly.
- [ ] Factory `Ok(nullptr)` returns explicit error.
- [ ] Unknown mode returns explicit error.
- [ ] No clear-only fallback from editor factory failure.
- [ ] `duct_application` does not include editor headers.
- [ ] `duct_editor_app` injects future `EditorRenderPath` only through public factory.

### Application event routing

- [ ] Add public `IRenderPath::HandleEvent(...) -> Result<EventRouteResult>`.
- [ ] Call `HandleEvent` before `Input.ApplyEvent`.
- [ ] Default implementation returns pass-through.
- [ ] Default runtime behavior stays compatible.
- [ ] Quit / close / framebuffer resize cannot be swallowed.
- [ ] Runtime Esc behavior stays compatible.
- [ ] Consumed input does not enter `Input.ApplyEvent`.

### Linux shader validation gate

- [ ] Update `tools/run_wsl_linux_verification.ps1` and/or Linux presets.
- [ ] Enable `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`.
- [ ] Explicitly build/run `duct_validate_shaders`.
- [ ] Shader tools missing must fail the gate.
- [ ] Update `docs/architecture/05-infrastructure/15-build-system.md`.

### Include boundary rules

Add rules to `tools/check_include_boundaries.py`:

- [ ] `engine/ui/imgui_backend/**` forbids:
  - [ ] `engine/rendering/vulkan/`
  - [ ] `<vulkan/`
  - [ ] `"vulkan/`
  - [ ] SDL headers
- [ ] `editor-app/**` forbids:
  - [ ] `engine/application/internal/application_internal.h`
  - [ ] `engine/application/application_internal.h` as stale legacy path if it appears.
- [ ] `engine/application/**` forbids:
  - [ ] `engine/ui/editor_*`
  - [ ] `editor-app/**`
- [ ] `engine/ui/editor_panels/**` forbids:
  - [ ] `engine/application/`
- [ ] Add equivalent reverse-dependency bans for widgets/editor_ui.

### Archmap and docs

- [ ] `editor` module gets `cmake_targets: [duct_editor_panels]`.
- [ ] New L12 `editor-app` module gets `cmake_targets: [duct_editor_app]`.
- [ ] `editor-app` depends on `[application, editor]`.
- [ ] Move planned `scripting` out of active `depends_on`.
- [ ] Add real `camera` dependency where required.
- [ ] Add front-matter for:
  - [ ] imgui backend
  - [ ] editor widgets
  - [ ] editor UI
  - [ ] editor framework
- [ ] Update `docs/architecture/05-infrastructure/12-application.md`.
- [ ] Update `docs/architecture/05-infrastructure/15-build-system.md`.

## Anti-shortcut Gates

- [ ] `duct_application` does not include editor headers.
- [ ] `duct_editor_app` does not include/copy `engine/application/internal/application_internal.h` or `ApplicationRuntimeState`.
- [ ] `duct_editor_panels` does not depend on `duct_application`.
- [ ] No ImGui API call in E0.
- [ ] No rendering implementation in E0.
- [ ] No generated archmap file hand-edit as source.
- [ ] No silent fallback from failed factory.
- [ ] No planned module declared as active CMake dependency.

## Required Tests

E0 不接 ImGui，但 §1.8 render-path factory 与 §1.9 event-routing 是承重契约，必须新增 application 单元/集成测试落实，不能只跑现有测试就宣告通过。

Render-path factory test:

- [ ] Factory `Err` propagates as visible `Application::Create`/init failure.
- [ ] Factory `Ok(nullptr)` returns explicit `InvalidData`/error, not clear-only fallback.
- [ ] Empty factory preserves known config-driven runtime modes (`clear`/`triangle`/`textured_quad`/`scene`) unchanged.
- [ ] Built-in `clear` mode is tested as explicit clear-only behavior, separate from external factory `Ok(nullptr)`.
- [ ] Unknown mode returns explicit error, no silent fallback to clear-only.

Event-routing test:

- [ ] Consumed input does not enter `Input.ApplyEvent`.
- [ ] `WindowFramebufferResize` still reaches Application/RHI resize path.
- [ ] `Quit` / `WindowClose` still handled by Application (cannot be swallowed).
- [ ] Default runtime Esc behavior unchanged.

## Required Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
.\tools\run_wsl_linux_verification.ps1 -Compiler both
git diff --check
```

---

# E1 — `duct_imgui_backend`: Platform Input + RHI Foundations + Self-Written Renderer

## Mission

实现 ImGui backend，但只走 Duct public abstractions：`platform` + `rhi` + `core`。该 batch 是强生命周期任务，单模型独占。

## Mandatory Reading

- E0 diff
- `engine/platform/event.h`
- `engine/platform/window.h`
- `engine/platform/platform.h`
- `engine/platform/platform.cpp`
- `engine/platform/sdl3/sdl3_event_converter.h`
- `engine/platform/sdl3/sdl3_event_converter.cpp`
- `engine/rendering/rhi/rhi_types.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/vulkan/vk_pipeline.*`
- `engine/rendering/vulkan/vk_descriptor.*`
- `engine/rendering/vulkan/vk_device.cpp`
- `docs/architecture/01-core/01-platform.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03h-frame-resources-sync.md`
- `docs/architecture/01-core/03e-descriptor-bindless.md`

## Tasks

### Platform event foundation

- [ ] Add `platform::EventType::TextInput`.
- [ ] Add `platform::EventType::WindowDisplayScaleChanged`.
- [ ] Add POD `TextInputData`.
- [ ] Add POD `WindowDisplayScaleData`.
- [ ] Define bounded `TextInputData` UTF-8 byte storage and length semantics; no raw pointer/string ownership inside `Event::Data`.
- [ ] Convert SDL event converter from single-output bool to 0..N event output with explicit `Result`.
- [ ] Update `Platform::PollEvents()` or an equivalent event collection API so converter and queue-push failures propagate as explicit errors.
- [ ] Event queue overflow during 0..N conversion is an explicit error, not warn-and-drop.
- [ ] Convert `SDL_EVENT_TEXT_INPUT`.
- [ ] Convert `SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED`.
- [ ] Split long UTF-8 text on code point boundaries.
- [ ] Do not split half a code point.
- [ ] Do not silently truncate text.

### Window text-input lifecycle

- [ ] Add `SetTextInputEnabled(bool) -> Result<void>`.
- [ ] Add `IsTextInputEnabled() -> bool`.
- [ ] Add `SetTextInputArea(...) -> Result<void>`.
- [ ] Add explicit display/content scale query API needed by backend, returning `Result<float>` or equivalent explicit failure.
- [ ] SDL Start/Stop/SetTextInputArea failures map to `Result::Err`.
- [ ] Display/content scale query failure is explicit error, not silent `1.0f`.
- [ ] Backend uses platform API only.
- [ ] Backend does not include SDL headers.

### RHI alpha blending

- [ ] Add `ColorBlendState` or equivalent alpha blend preset.
- [ ] Default remains disabled.
- [ ] Add standard alpha blend preset.
- [ ] Map to Vulkan `VkPipelineColorBlendAttachmentState`.
- [ ] ImGui pipeline explicitly enables standard alpha blend.
- [ ] Existing pipelines preserve old behavior.

### RHI frame-resource contract

- [ ] Add public `FrameResourceContext`.
- [ ] Expose current frame slot.
- [ ] Expose frames-in-flight.
- [ ] Expose frame serial.
- [ ] Valid only after successful `BeginFrame`.
- [ ] Invalid after `SubmitAndPresent` or `AbortFrame`.
- [ ] Backend does not read Vulkan-private frame slot.
- [ ] Backend does not create custom synchronization primitives.

### Shader artifacts

- [ ] Add `shaders/imgui/imgui.vert.glsl`.
- [ ] Add `shaders/imgui/imgui.frag.glsl`.
- [ ] Commit matching `.spv`.
- [ ] Runtime loads committed `.spv`.
- [ ] Runtime does not compile shaders.

### ImGui context

- [ ] Create context.
- [ ] Destroy context.
- [ ] Enable docking.
- [ ] Disable multi-viewport.
- [ ] Provide clear lifecycle owner.

### Font atlas upload

- [ ] Use `ImFontAtlas::GetTexDataAsRGBA32`.
- [ ] Create `R8G8B8A8_UNorm` texture.
- [ ] Texture usage includes `Sampled | TransferDst`.
- [ ] Create staging buffer with `CpuToGpu | TransferSrc`.
- [ ] Use `WriteBuffer`.
- [ ] Use `CopyBufferToTexture`.
- [ ] Create sampler.
- [ ] Create descriptor sets.

### `UiTextureId` registry

- [ ] Add backend-owned `ImGuiTextureRegistry` or equivalent.
- [ ] `ImTextureID` stores backend small ID only.
- [ ] Registry stores texture handle, sampler handle, generation, per-frame descriptor sets.
- [ ] Draw resolves ID for current frame slot.
- [ ] Stale ID returns explicit error.
- [ ] Generation mismatch returns explicit error.
- [ ] Resize/update does not mutate descriptor still used by GPU.

### RHI renderer

- [ ] Repack `ImDrawVert.pos` to `Float32x2`.
- [ ] Repack `ImDrawVert.uv` to `Float32x2`.
- [ ] Convert `ImDrawVert.col` from `ImU32` to `Float32x4`.
- [ ] Convert `ImDrawIdx` to `std::uint32_t`.
- [ ] Use frame-slot vertex buffer.
- [ ] Use frame-slot index buffer.
- [ ] Set viewport.
- [ ] Set scissor.
- [ ] Bind descriptor set.
- [ ] Push constants.
- [ ] Call `DrawIndexed`.
- [ ] Use only supported RHI vertex/index formats.
- [ ] Do not expand RHI VertexFormat/IndexType in E1.

### Platform → ImGui IO

- [ ] Mouse.
- [ ] Keyboard.
- [ ] Wheel.
- [ ] Text input.
- [ ] DPI/content scale.
- [ ] Logical window size.
- [ ] Framebuffer size.
- [ ] `DisplayFramebufferScale`.
- [ ] Expose `WantCaptureMouse()`.
- [ ] Expose `WantCaptureKeyboard()`.

### Docs

- [ ] Update `docs/architecture/01-core/01-platform.md`.
- [ ] Update `docs/architecture/01-core/03a-rendering-rhi.md`.
- [ ] Update `docs/architecture/01-core/03h-frame-resources-sync.md`.
- [ ] Update `docs/architecture/01-core/03e-descriptor-bindless.md`.
- [ ] Run archmap commands if front-matter/status changes.

## Anti-shortcut Gates

- [ ] No `engine/rendering/vulkan/*` include in `duct_imgui_backend`.
- [ ] No SDL/Vulkan binding headers in backend.
- [ ] No `WaitIdle()` for routine frame-resource reuse.
- [ ] No raw `TextureHandle` as stable `ImTextureID`.
- [ ] No runtime shader compilation.
- [ ] No silent fallback for upload, descriptor, shader, draw-data conversion, stale texture ID.
- [ ] No RHI VertexFormat or index-type expansion in E1.
- [ ] No descriptor pool expansion hidden inside E1.
- [ ] Descriptor budget remains fixed: font + viewport only.

## Required Tests

- [ ] Platform converter test: text event.
- [ ] Platform converter test: display-scale event.
- [ ] Platform converter test: long UTF-8 split.
- [ ] Platform converter test: no half-codepoint split.
- [ ] Platform converter/platform polling test: queue overflow or converter failure propagates as explicit error.
- [ ] Platform converter test: no silent truncation of text input.
- [ ] Window text-input lifecycle test: start/stop/area success.
- [ ] Window text-input lifecycle test: SDL failure maps to `Result::Err`.
- [ ] Window text-input lifecycle test: display scale query failure is explicit error, not silent 1.0.
- [ ] Window text-input lifecycle test: IME area high-DPI / window-logical coordinate conversion correct.
- [ ] RHI blend test: default disabled.
- [ ] RHI blend test: alpha blend mapping.
- [ ] Frame resource test: context valid during frame.
- [ ] Frame resource test: context invalid after submit/abort.
- [ ] Texture registry test: stable `UiTextureId`.
- [ ] Texture registry test: resize update.
- [ ] Texture registry test: in-flight resize safety — font/viewport each own per-frame-slot descriptor sets; resize updates only the current safe slot and never update/free a descriptor set still referenced by an in-flight command list.
- [ ] Texture registry test: stale ID/generation mismatch error.
- [ ] Shader validation target passes.

## Required Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_validate_shaders
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
python tools/check_include_boundaries.py
.\tools\run_wsl_linux_verification.ps1 -Compiler both
git diff --check
```

---

# E2 — `ViewportColor` + Editor Render Path

## Mission

实现 editor render path，把场景渲染从 HDR `SceneColor` tonemap 到 LDR `ViewportColor`，再在唯一 swapchain pass 中绘制 DockSpace/ImGui。

该 batch 是强生命周期任务，单模型独占。

## Mandatory Reading

- E0 diff
- E1 diff
- `engine/application/scene_preview_render_path.cpp`
- `engine/application/render_path.h`
- `engine/rendering/postprocess/tonemap_pass.cpp`
- `engine/rendering/postprocess/postprocess_types.h`
- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/vulkan/vk_command_list.cpp`
- `editor-app/app/**`
- `docs/architecture/02-systems/16-post-processing.md`
- `docs/architecture/01-core/03c-rendering-scene.md`

## Tasks

### Tonemap texture target

- [ ] Extend `AddTonemapPass`.
- [ ] When `desc.ldrOutput.texture` is valid, render to texture target.
- [ ] Use `RenderingAttachmentTargetKind::Texture`.
- [ ] Set `target.texture = desc.ldrOutput.texture`.
- [ ] Set `finalState = rhi::ResourceState::ShaderRead`.
- [ ] Preserve existing swapchain path behavior.
- [ ] Add test coverage for both branches.

### `ViewportColor`

- [ ] Create LDR `ViewportColor` texture.
- [ ] Format: `R8G8B8A8_UNorm` or documented equivalent.
- [ ] Usage: `ColorAttachment | Sampled`.
- [ ] `ViewportColor` receives tonemapped scene output.
- [ ] `ViewportColor` is the future UI texture, not `SceneColor`.

### Editor render path

- [ ] Add `EditorRenderPath` in `duct_editor_app`.
- [ ] Implement `IRenderPath`.
- [ ] Inject through `ApplicationDesc::RenderPathFactory`.
- [ ] Do not modify Application internal factory to know editor.
- [ ] Do not include/copy `engine/application/internal/application_internal.h`.

### Frame sequence

Implement fixed sequence:

```text
1. scene pass     -> SceneColor HDR
2. tonemap pass   -> ViewportColor LDR
3. swapchain pass -> DockSpace + panels + ImGui draw
```

- [ ] ImGui is drawn inside the only swapchain rendering scope.
- [ ] Swapchain final state is Present.
- [ ] `ImGui::ShowDemoWindow` appears for smoke validation.

### Resize/lifecycle

- [ ] `OnFramebufferResized` forwards to ImGui display size.
- [ ] Swapchain resize remains valid.
- [ ] RHI frame-resource access uses E1 public `FrameResourceContext`.
- [ ] No Vulkan-private frame slot access.

### Docs

- [ ] Update `docs/architecture/02-systems/16-post-processing.md`.
- [ ] Update `docs/architecture/01-core/03c-rendering-scene.md` if it still says tonemap only outputs swapchain.

## Anti-shortcut Gates

- [ ] No second swapchain pass using Load=Load.
- [ ] No direct HDR `SceneColor` as viewport UI image.
- [ ] No `engine/application/internal/application_internal.h`.
- [ ] No `duct_application` include of editor headers.
- [ ] No clear-only fallback on editor path failure.
- [ ] No bypass of E1 frame-resource contract.

## Required Tests

- [ ] Tonemap texture-output test:
  - [ ] texture target kind is correct
  - [ ] target texture handle is correct
  - [ ] final state is `ShaderRead`
- [ ] Tonemap swapchain path regression test:
  - [ ] old behavior preserved
  - [ ] final state remains `Present`

## Required Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
git diff --check
```

## GPU Smoke

```text
duct_editor opens.
DockSpace appears.
ImGui demo window docks/drags.
Window resize works.
No Vulkan validation errors.
```

---

# E3 — Viewport Panel Texture + Resize

## Mission

把 `ViewportColor` 注册成 backend-owned `UiTextureId`，在 Viewport 面板显示，并让渲染分辨率跟随面板尺寸。

## Mandatory Reading

- E1 diff
- E2 diff
- `engine/ui/imgui_backend/**`
- `engine/ui/editor_panels/**`
- `editor-app/app/**`
- `engine/application/scene_preview_render_path.cpp`
- `ImGuiTextureRegistry` / `UiTextureId` implementation from E1

## Tasks

### Viewport texture registration

- [ ] Register `ViewportColor` into `ImGuiTextureRegistry`.
- [ ] Use stable `UiTextureId`.
- [ ] Pass stable ID as `ImTextureID`.
- [ ] Do not pass raw `TextureHandle`.
- [ ] Do not pass raw descriptor set as public long-term contract.

### Viewport panel

- [ ] Add "Viewport" panel.
- [ ] Draw `ImGui::Image` using registered `ViewportColor`.
- [ ] Track panel content rect.
- [ ] Track panel content size.
- [ ] Track whether mouse is inside viewport area.
- [ ] Do not implement camera controls.
- [ ] Do not implement picking.

### Panel-driven resize

- [ ] Panel size drives `SceneColor` recreation.
- [ ] Panel size drives `ViewportColor` recreation.
- [ ] Render resolution follows panel resolution, not swapchain resolution.
- [ ] Reuse same `UiTextureId` across resize.
- [ ] Update current safe frame-slot descriptor.
- [ ] Lazily update other frame slots when safe.
- [ ] Old texture handle must not be used by new draws.

## Anti-shortcut Gates

- [ ] No raw `TextureHandle` as `ImTextureID`.
- [ ] No swapchain-size viewport render target when panel size differs.
- [ ] No unsafe descriptor free/update while GPU may reference old command lists.
- [ ] No picking/camera feature expansion.
- [ ] No descriptor pool expansion.
- [ ] No forced `WaitIdle()` for routine resize.

## Required Tests

- [ ] Texture registry resize test:
  - [ ] current safe frame slot descriptor points to new texture generation
  - [ ] other frame slots lazily update
  - [ ] stale handle unused in new draw
  - [ ] old command list descriptor remains valid

## Required Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
git diff --check
```

## GPU Smoke

```text
Viewport panel shows tonemapped scene color correctly.
Panel resize changes render resolution.
No validation errors.
```

---

# E4 — Read-only Hierarchy + Inspector

## Mission

实现只读 Scene Hierarchy 和 Inspector。E4 的核心是正规 type-erased 组件访问地基，不能硬编码组件列表糊 UI。

## Mandatory Reading

- E0 diff
- E1 diff
- E2 diff
- E3 已合入的 panel/registry/framework 接口
- `engine/ecs/world.h`
- `engine/core/reflection/type_registry.*`
- `engine/serialization/reflection_registry.h`
- `engine/scene/**`
- `engine/camera/camera_component.h`
- `engine/application/scene_preview_render_path.cpp`
- `engine/ui/editor_ui/**`
- `engine/ui/editor_framework/**`
- `engine/ui/editor_panels/**`
- `docs/architecture/01-core/04-ecs.md`
- `docs/architecture/04-editor/11-editor.md`
- `docs/architecture/02-systems/24-camera.md`

## Tasks

### `ComponentInspectorRegistry`

- [ ] Add `ComponentInspectorRegistry` in `duct_ecs`.
- [ ] Registry is public ECS foundation.
- [ ] Register read-only accessor by type hash.
- [ ] Accessor internally uses existing typed ECS APIs.
- [ ] Do not expose private `registry_`.
- [ ] Do not make editor depend on EnTT internals.

Access semantics:

- [ ] Unregistered type/accessor returns `Result::Err`.
- [ ] Valid entity without component returns empty/null view.
- [ ] Invalid entity returns `EntityNotFound`.
- [ ] No silent skip.

### `EditorReflectionContext`

- [ ] Add editor-side context.
- [ ] Context owns `core::TypeRegistry`.
- [ ] Context owns `ecs::ComponentInspectorRegistry`.
- [ ] Context registers once at startup.
- [ ] No static global registry.
- [ ] No per-frame registry reconstruction.
- [ ] No cross-frame borrowed component pointer storage.

### Camera coverage

- [ ] Add `RegisterCameraReflection(...)` or equivalent helper in `duct_camera`.
- [ ] Register `CameraComponent` metadata.
- [ ] Register `CameraComponent` accessor.
- [ ] Add enum reflection/property metadata foundation for `ProjectionType`, or a documented equivalent read-only enum metadata contract.
- [ ] Do not represent `projection` as an unlabeled integer unless Inspector renders an explicit unsupported enum state.
- [ ] Cover fields:
  - [ ] `projection`
  - [ ] `fovY`
  - [ ] `nearPlane`
  - [ ] `farPlane`
  - [ ] `orthoSize`
  - [ ] `priority`
  - [ ] `active`

### `duct_editor_ui`

- [ ] Implement pure property renderer.
- [ ] Input is `ComponentTypeDesc + const void* instance`.
- [ ] Read-only mode only.
- [ ] Support basic scalar/vector/string and the enum metadata added above; unsupported property types render explicit unsupported state.
- [ ] No ECS include.
- [ ] No Scene include.
- [ ] No `ComponentInspectorRegistry` include.
- [ ] No component-specific special casing.

### `duct_editor_panels`

- [ ] Add Hierarchy panel.
- [ ] Read `SceneWorld`.
- [ ] Render entity tree by `SceneEntityId` and parent chain.
- [ ] Selection is editor UI state only.
- [ ] Add Inspector panel.
- [ ] Framework/panels resolve selected entity component views.
- [ ] Pass frame-local `ComponentInstanceView` to UI renderer.
- [ ] Unknown component displays explicit unsupported state.
- [ ] No property editing in v0.

### Docs

- [ ] Update `docs/architecture/01-core/04-ecs.md`.
- [ ] Update reflection/type registry docs if E4 adds enum metadata.
- [ ] Update `docs/architecture/04-editor/11-editor.md`.
- [ ] Update `docs/architecture/02-systems/24-camera.md`.

## Anti-shortcut Gates

- [ ] No hardcoded special UI path for `CameraComponent`.
- [ ] No direct ECS/Scene dependency in `duct_editor_ui`.
- [ ] No cross-frame storage of `const void*`.
- [ ] No runtime `EntityHandle` stored as editor persistent identity.
- [ ] No silent skip of unknown components.
- [ ] No write/edit property support in v0.
- [ ] No global/static reflection registry.
- [ ] No per-frame registry rebuild.

## Required Tests

- [ ] `ComponentInspectorRegistry` test:
  - [ ] registered component returns pointer
  - [ ] returned pointer fields match expected values
  - [ ] unregistered type returns error
  - [ ] missing component returns empty view
  - [ ] invalid entity returns `EntityNotFound`
- [ ] `EditorReflectionContext` test:
  - [ ] registry has stable owner lifetime
  - [ ] registration happens once
  - [ ] no global/static registry dependency
- [ ] `CameraComponent` reflection test:
  - [ ] metadata registered
  - [ ] accessor works on preview camera entity
  - [ ] fields readable through TypeRegistry, including `projection` enum name/value through enum metadata
- [ ] Unsupported component path:
  - [ ] displays explicit unsupported state
  - [ ] does not silently disappear

## Required Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
git diff --check
```

## GPU Smoke

```text
Hierarchy displays scene entity tree.
Selecting preview camera displays CameraComponent values in Inspector.
Unknown components show explicit unsupported state.
```

---

# E5 — Input Routing Closure

## Mission

完成 editor v0 的输入穿透收口：ImGui 优先，viewport 其次，runtime/global input 最后。E5 使用 E0 的 `IRenderPath::HandleEvent`，不能在 render path tick 里事后补丁。

## Mandatory Reading

- E0 diff
- E1 diff
- E2 diff
- E3 diff
- E4 diff
- `engine/application/game_loop.cpp`
- `engine/application/render_path.h`
- `engine/ui/imgui_backend/**`
- `editor-app/app/**`
- `docs/architecture/04-editor/11-editor.md`

## Tasks

### Routing implementation

- [ ] Implement editor `HandleEvent`.
- [ ] Priority 0: ImGui/backend.
- [ ] Priority 100: viewport route placeholder.
- [ ] Priority 200+: global input/runtime.
- [ ] Mouse/key/wheel/text events go to backend first.
- [ ] If ImGui wants capture, return `Consumed`.
- [ ] Consumed events do not enter `Input.ApplyEvent`.
- [ ] Unconsumed viewport-area input goes to viewport placeholder.
- [ ] Unconsumed non-viewport input passes through.

### System events

- [ ] Quit is always handled by Application.
- [ ] Window close is always handled by Application.
- [ ] Framebuffer resize reaches Application/RHI resize path.
- [ ] Render path may observe system events.
- [ ] Render path may not swallow system events.

### Esc policy

- [ ] Runtime default Esc still exits.
- [ ] Editor captures Esc when ImGui keyboard capture is active.
- [ ] Editor captures Esc when text input focus is active.
- [ ] Editor unfocused Esc follows explicit default editor policy.
- [ ] No silent behavior drift.

### Text input

- [ ] Focused Inspector text input does not trigger global shortcut.
- [ ] IME lifecycle remains owned by backend/platform API.
- [ ] No SDL direct include in routing code.

### Docs

- [ ] Update docs if routing contract changed during implementation.

## Anti-shortcut Gates

- [ ] No event routing lambda/global shared object outside render path owner.
- [ ] No direct `Input.ApplyEvent` bypass in editor.
- [ ] No swallowing close/resize/quit.
- [ ] No SDL direct include in backend/editor routing.
- [ ] No gameplay/camera/picking expansion beyond placeholder viewport route.
- [ ] No render path post-tick “fix” after input already applied.

## Required Tests

- [ ] Consumed mouse event does not enter `Input.ApplyEvent`.
- [ ] Consumed key event does not enter `Input.ApplyEvent`.
- [ ] Consumed text event does not enter `Input.ApplyEvent`.
- [ ] Resize still handled by Application.
- [ ] Close still handled by Application.
- [ ] Runtime default Esc behavior unchanged.
- [ ] Editor-captured Esc does not exit.
- [ ] Focused Inspector text input does not trigger global shortcut.

## Required Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
git diff --check
```

## GPU Smoke

```text
Clicking panels does not pass through to viewport.
Typing in Inspector does not trigger global shortcuts.
Window close works.
Window resize works.
No validation errors.
```

---

# Final v0 Acceptance Gate

全部 batch 完成后，执行最终验收。

## Required Commands

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
.\tools\run_wsl_linux_verification.ps1 -Compiler both
git diff --check
```

## v0 Acceptance Checklist

- [ ] `duct_editor` 启动。
- [ ] DockSpace 可用。
- [ ] Viewport panel 显示 tonemapped `ViewportColor`。
- [ ] Viewport resize 跟随面板尺寸。
- [ ] Hierarchy 显示实体树。
- [ ] Inspector 只读显示组件。
- [ ] `CameraComponent` 可被反射显示。
- [ ] ImGui 输入优先级正确。
- [ ] 关闭窗口稳定。
- [ ] Resize 稳定。
- [ ] 无 Vulkan validation error。
- [ ] 无反向依赖。
- [ ] 无 forbidden include。
- [ ] 无 silent fallback。
- [ ] docs 同步。
- [ ] archmap 同步。
- [ ] Linux shader validation gate 生效。

## Recommended Assignment Order

```text
1. Send E0 to model A.
2. Review and merge E0.
3. Send E1 to one strong model only.
4. Review and merge E1.
5. Send E2 to one strong model only.
6. Review and merge E2.
7. Send E3 after E2 stabilizes.
8. Review and merge E3.
9. Send E4 after E3 stabilizes.
10. Review and merge E4.
11. Send E5 to final integration model.
12. Run final v0 acceptance gate.
```

## Hard Stop Conditions

模型遇到以下情况必须停止并报告，不能继续写：

- Application factory cannot be added without touching internal owner state.
- Built-in `clear` mode cannot be preserved separately from external factory `Ok(nullptr)` failure.
- Event routing cannot run before `Input.ApplyEvent`.
- Text input 0..N conversion cannot propagate converter failures or queue overflow out of platform polling/event collection.
- RHI frame slot cannot be exposed as public contract.
- ImGui backend requires Vulkan or SDL backend headers.
- Tonemap texture output cannot be added while preserving swapchain path.
- Inspector cannot access components without exposing ECS private registry.
- `CameraComponent::projection` cannot be reflected without enum metadata and no explicit unsupported enum display is accepted.
- Linux shader validation cannot be made blocking.
- Any required public API would create reverse dependency.
- Any verification command cannot run and no CI-equivalent gate exists.

遇到 hard stop 的报告格式：

```md
## Blocking Gap Report

Batch:
Gap:
Evidence:
Why current plan cannot proceed safely:
Files inspected:
Required foundation before retry:
Verification not run:
```
