# Phase 2 Pre-B14 Architecture Boundary Closure Plan

> Created: 2026-05-10
> Baseline: `main` at `8107390`
> Implementation status: executed in this working tree on 2026-05-10.
> Placement: insert this closure gate before the Asset-to-Frame v1 implementation batches in `docs/implementation/2026-05-08-asset-to-frame-v1-parallel.md`.
> Goal: close the current ownership, render-path, scene-preview, and RHI backend boundaries before continuing visible Phase 2 feature work.

---

## 0. Verdict

This should be done before the next visible Asset-to-Frame milestone.

The current repo already has enough systems to render through `SceneRenderer`, mount and load resources, and generate a camera view, but the wiring is still concentrated in temporary render-path/application code. If the next batch builds imported-asset preview or broader Asset-to-Frame work directly on top of this shape, the codebase will harden around the wrong ownership model:

- `duct_application` should own runtime orchestration and subsystem lifetime.
- `duct_scene_renderer` should remain a renderer module, not an application bootstrap container.
- Render modes should go through one application-level render-path contract instead of path-specific branches in the game loop.
- The Vulkan backend should not be compiled directly into the public `duct_rhi` target forever.

This plan is a boundary-closure batch, not a new feature batch. It should end with the existing triangle, textured quad, scene, and disabled-rendering flows behaving the same, but with clearer ownership and stricter dependency enforcement.

---

## 1. Scope

### 1.1 In Scope

1. Add an application-owned runtime context for Phase 2 systems that currently live in ad-hoc render-path code.
2. Add a unified application render-path interface and remove duplicated path branches from the main game loop.
3. Move the scene preview render-path ownership out of `duct_scene_renderer` and into `duct_application`.
4. Make the scene preview path use the real `duct_camera` flow instead of writing the renderer camera view directly.
5. Split Vulkan backend implementation into a dedicated backend target while keeping the public RHI API stable enough for this batch.
6. Update include-boundary checks and module docs so the new boundaries are enforced by tooling, not only prose.
7. Preserve existing behavior for current app modes unless a behavior change is explicitly called out in this plan.

### 1.2 Out of Scope

Do not include these in this closure batch:

- Imported asset scene preview from `.ductmanifest` output.
- New Asset-to-Frame load plans, async loading, or bundle/cook database work.
- Material v1, PBR, lighting, postprocess, VFX, physics, animation, audio, runtime UI, or editor features.
- General module registry runtime/plugin architecture.
- Rewriting ECS, SceneWorld, ResourceRegistry, or FrameGraph internals.
- Replacing Vulkan or adding a second RHI backend.
- Moving JSON manifest IO into runtime. Runtime resource code must stay JSON-free.

### 1.3 Success Definition

This plan is complete only when all of the following are true:

- `Application::Impl` owns the long-lived runtime systems required by scene preview.
- `game_loop.cpp` no longer has separate triangle/textured-quad/scene frame-graph branches.
- `duct_scene_renderer` no longer owns `VFS`, `AssetRegistry`, `ResourceRegistry`, `ecs::World`, `SceneWorld`, or application sample scene bootstrap.
- Scene preview camera data flows through `duct_camera::CameraSystem` and `scene::SceneCameraView`.
- `duct_rhi` no longer compiles `engine/rendering/vulkan/vk_*` sources directly.
- Backend-specific Vulkan code lives behind a separate backend target and does not leak backend headers into application or scene-renderer code.
- `tools/check_include_boundaries.py` passes and encodes the relevant new boundary rules.
- Existing unit and non-GPU integration tests still pass.
- GPU/window tests remain disabled by default unless a GPU preset is used.

---

## 2. Current Repo Facts

These are the facts this plan was checked against on 2026-05-10.

| Area | Current reality |
| --- | --- |
| Application lifetime | `engine/application/application_internal.h` stores platform/window/input/timer/RHI plus separate `TriangleRenderPath`, `TexturedQuadRenderPath`, and `scene_renderer::SceneRenderPath` pointers. It does not own `VFS`, `AssetRegistry`, `ResourceRegistry`, `World`, `SceneWorld`, or `CameraSystem`. |
| Render mode selection | `Application::Create()` has hardcoded branches for `"triangle"`, `"textured_quad"`, and `"scene"`. |
| Game loop | `engine/application/game_loop.cpp` has path-specific branches for triangle, textured quad, scene, and clear fallback. |
| Scene preview path | `engine/rendering/scene_renderer/scene_render_path.cpp` owns temporary VFS/resource/world/scene/camera/renderer state and programmatically registers fallback resources and a mesh entity. |
| Scene renderer core | `SceneRenderer` already takes external `ecs::World`, `ResourceRegistry`, `AssetRegistry`, and GPU caches. This core can remain in `duct_scene_renderer`. |
| Camera | `duct_camera` exists and provides `CameraComponent` plus `CameraSystem`, which reads `CameraComponent + scene::LocalToWorld` and writes `scene::SceneCameraView`. |
| Render camera adapter | `scene_renderer::RenderCameraSystem` converts `scene::SceneCameraView` into `scene_renderer::RenderViewData`. It no longer selects cameras itself. |
| Resource pipeline | `duct_resource` already has manifest/resource/load foundations. Runtime resource code must remain separate from `duct_asset_manifest_io` JSON tooling. |
| RHI target | `engine/rendering/rhi/CMakeLists.txt` currently compiles `../vulkan/vk_*` files directly into `duct_rhi`. |
| Vulkan factory | `engine/rendering/vulkan/vk_device.cpp` defines `duct::rhi::CreateRHIDevice(config, window)` and returns a Vulkan device. |
| Boundary checker | `tools/check_include_boundaries.py` already forbids Vulkan/platform/application/serialization includes from `engine/rendering/scene_renderer/**`, and forbids direct `engine/rendering/vulkan/` includes from `engine/application/**`. |
| Test registration | `ctest --preset debug-nmake -N` currently reports 114 tests, with 7 GPU/window tests disabled by default. |
| CI | `.github/workflows/ci.yml` runs configure/build, include-boundary checker, `ctest --preset ci -L unit`, and non-GPU integration with `-LE "gpu|window|vulkan"`. |

### 2.1 Mandatory Pre-Read for Implementers

Read these before editing code:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/00-overview.md`
5. `docs/architecture/05-infrastructure/12-application.md`
6. `docs/architecture/01-core/03a-rendering-rhi.md`
7. `docs/architecture/01-core/03b-gpu-resource-bridge.md`
8. `docs/architecture/01-core/03c-rendering-scene.md`
9. `docs/architecture/02-systems/05-scene-world.md`
10. `docs/architecture/02-systems/06-resource.md`
11. `docs/architecture/02-systems/24-camera.md`
12. `docs/architecture/05-infrastructure/module-registry.md`
13. `docs/architecture/05-infrastructure/28-testing.md`
14. `tools/check_include_boundaries.py`

Then inspect these implementation files:

1. `engine/application/application_internal.h`
2. `engine/application/application.cpp`
3. `engine/application/game_loop.cpp`
4. `engine/application/triangle_render_path.*`
5. `engine/application/textured_quad_render_path.*`
6. `engine/application/CMakeLists.txt`
7. `engine/rendering/scene_renderer/scene_render_path.*`
8. `engine/rendering/scene_renderer/scene_renderer.*`
9. `engine/rendering/scene_renderer/render_camera_system.*`
10. `engine/rendering/scene_renderer/gpu_*_cache.*`
11. `engine/rendering/scene_renderer/CMakeLists.txt`
12. `engine/camera/camera_component.h`
13. `engine/camera/camera_system.*`
14. `engine/camera/CMakeLists.txt`
15. `engine/rendering/rhi/CMakeLists.txt`
16. `engine/rendering/vulkan/vk_device.cpp`
17. `engine/rendering/CMakeLists.txt`
18. `.github/workflows/ci.yml`
19. `CMakePresets.json`

---

## 3. Target Architecture

### 3.1 Ownership Direction

The intended ownership after this plan:

```text
duct_runtime / duct_editor
  -> duct_application
       owns Application lifecycle
       owns app-level RenderPath selection
       owns Phase 2 runtime context for preview/runtime wiring
       links the concrete RHI backend target
       depends downward on lower engine modules

duct_scene_renderer
  owns SceneRenderer, draw extraction, RenderCameraSystem, GPU renderer caches
  reads ECS/resource/scene data supplied by callers
  must not own application runtime state
  must not include application/platform/Vulkan/serialization/tool JSON headers

duct_camera
  owns CameraComponent and CameraSystem
  writes scene::SceneCameraView
  must not depend on scene_renderer or application

duct_scene
  owns pure scene components, transforms, SceneWorld, SceneCameraView
  must not depend on rendering/application/platform

duct_resource
  owns runtime asset/resource identity and loading semantics
  must not depend on rendering/application/tool JSON

duct_rhi
  owns backend-neutral public RHI API

duct_rhi_vulkan
  owns Vulkan implementation and factory definition
```

### 3.2 Application Runtime Context

Add an application-owned runtime context that groups long-lived systems currently created inside the scene preview path.

Proposed files:

- `engine/application/engine_context.h`
- `engine/application/engine_context.cpp` if construction/reset helpers need implementation

Suggested shape:

```cpp
namespace duct::app {

struct EngineContext {
    platform::Window* window = nullptr;
    rhi::RHIDevice* rhiDevice = nullptr;

    io::VFS* vfs = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;

    ecs::World* world = nullptr;
    scene::SceneWorld* sceneWorld = nullptr;
    scene::ComputeWorldTransforms* computeWorldTransforms = nullptr;
    camera::CameraSystem* cameraSystem = nullptr;

    gpu::GPUResourceBridge* gpuBridge = nullptr;
};

}
```

`EngineContext` is a non-owning view. Ownership remains in `Application::Impl` or a private `ApplicationRuntimeState` member.

Suggested private owner in `application_internal.h`:

```cpp
struct ApplicationRuntimeState {
    io::VFS vfs;
    resource::AssetRegistry assetRegistry;
    std::unique_ptr<resource::ResourceRegistry> resourceRegistry;

    ecs::World world;
    std::unique_ptr<scene::SceneWorld> sceneWorld;
    std::unique_ptr<scene::ComputeWorldTransforms> computeWorldTransforms;
    std::unique_ptr<camera::CameraSystem> cameraSystem;

    std::unique_ptr<gpu::GPUResourceBridge> gpuBridge;
};
```

Important construction rules:

1. `ResourceRegistry` is constructed after `VFS`.
2. `SceneWorld`, `ComputeWorldTransforms`, and `CameraSystem` are constructed after `World`.
3. `GPUResourceBridge` is constructed only after `RHIDevice` exists.
4. Rendering-disabled app mode may leave RHI/GPU members null, but the context view must make that explicit.
5. Destruction order must destroy render paths and renderer caches before destroying `GPUResourceBridge`, `ResourceRegistry`, `World`, and `RHIDevice`.

### 3.3 Application Render Path Interface

Add a unified render-path interface under `duct_application`. This is an application orchestration concept, not a scene-renderer concept.

Proposed file:

- `engine/application/render_path.h`

Suggested v0 interface:

```cpp
namespace duct::app {

struct RenderPathFrameContext {
    rhi::RHIDevice& rhiDevice;
    frame_graph::FrameGraph& frameGraph;
    EngineContext& engine;
};

class IRenderPath {
public:
    virtual ~IRenderPath() = default;

    virtual std::string_view Name() const noexcept = 0;
    virtual core::Result<void> Tick(EngineContext& engine) = 0;
    virtual core::Result<void> BuildFrameGraph(RenderPathFrameContext& context) = 0;
    virtual void OnFramebufferResized(EngineContext& engine, std::uint32_t width, std::uint32_t height) = 0;
    virtual void Shutdown(EngineContext& engine) = 0;
};

}
```

Notes:

- If `Result<void>` would force excessive churn in the first implementation, it is acceptable to land `BuildFrameGraph(...) -> void` first, but the follow-up must be recorded in the same commit or plan section. The preferred shape is `Result<void>` because path failures should not be logged-only once more paths exist.
- `Tick()` is where a path updates world/camera/renderer state before graph construction.
- `BuildFrameGraph()` should only describe frame work. It should not allocate long-lived subsystem state.
- `Shutdown()` exists so `Application::Destroy()` can explicitly release path GPU objects before app-level runtime state is torn down.
- `OnFramebufferResized()` can be no-op for current paths, but the interface should exist now to avoid adding path-specific resize branches later.

### 3.4 Render Path Factory

Add a small factory inside `duct_application`.

Proposed files:

- `engine/application/render_path_factory.h`
- `engine/application/render_path_factory.cpp`

Suggested behavior:

```text
mode == "triangle"      -> TriangleRenderPath
mode == "textured_quad" -> TexturedQuadRenderPath
mode == "scene"         -> Application-owned ScenePreviewRenderPath
mode == "" or unknown   -> Clear/fallback behavior matching current behavior
```

Implementation choice:

- Option A: keep null render path as the clear fallback.
- Option B: add `ClearRenderPath` implementing `IRenderPath`.

Preferred choice: Option B if it reduces branching in `game_loop.cpp`; Option A is acceptable if the only remaining branch is "render path exists or clear".

Stop condition:

- Do not add a runtime module registry, plugin system, reflection factory, or string-to-type global registry in this batch.

### 3.5 Scene Preview Render Path

Move the application sample scene path out of `duct_scene_renderer`.

Proposed new files:

- `engine/application/scene_preview_render_path.h`
- `engine/application/scene_preview_render_path.cpp`
- Optional helper: `engine/application/scene_preview_bootstrap.h`
- Optional helper: `engine/application/scene_preview_bootstrap.cpp`

Remove or stop building:

- `engine/rendering/scene_renderer/scene_render_path.h`
- `engine/rendering/scene_renderer/scene_render_path.cpp`

Keep in `duct_scene_renderer`:

- `SceneRenderer`
- `RenderCameraSystem`
- `RenderViewData`
- `DrawCommand`
- `GpuMeshCache`
- `GpuTextureCache`
- `GpuMaterialCache`

The scene preview path may own renderer-side resources:

- `scene_renderer::SceneRenderer`
- `scene_renderer::RenderCameraSystem`
- `scene_renderer::GpuMeshCache`
- `scene_renderer::GpuTextureCache`
- `scene_renderer::GpuMaterialCache`
- shader modules, pipeline handles, descriptor layouts, frame uniforms, and other path GPU objects

The scene preview path must not own:

- `io::VFS`
- `resource::AssetRegistry`
- `resource::ResourceRegistry`
- `ecs::World`
- `scene::SceneWorld`
- `scene::ComputeWorldTransforms`
- `camera::CameraSystem`
- `gpu::GPUResourceBridge`, if that bridge is promoted to application runtime state in this plan

### 3.6 Camera Flow

The current scene preview path writes a bootstrap `SceneCameraView` directly. After this plan:

```text
Application scene bootstrap
  creates entity with scene::Transform + camera::CameraComponent
  creates preview mesh/material entities

Per frame:
  scene::ComputeWorldTransforms
  camera::CameraSystem -> scene::SceneCameraView
  scene_renderer::RenderCameraSystem -> scene_renderer::RenderViewData
  scene_renderer::SceneRenderer -> draw commands / frame graph
```

Rules:

1. No direct per-frame `BuildBootstrapSceneCameraView()` replacement in scene renderer.
2. If no active camera exists, `CameraSystem` must write a deterministic invalid camera state and `SceneRenderer` must produce zero draws or an explicit no-camera result without crashing.
3. Scene preview setup should create exactly one active camera unless the test intentionally covers priority selection.
4. Camera priority behavior belongs to `duct_camera` tests, not to scene preview wiring.

### 3.7 RHI Backend Split

The target split should be minimal and mechanical:

```text
duct_rhi
  backend-neutral public API and helpers
  no engine/rendering/vulkan/vk_* sources
  no direct Vulkan SDK link requirement unless a public header truly needs it

duct_rhi_vulkan
  engine/rendering/vulkan/vk_* sources
  links duct_rhi, duct_platform, Vulkan::Vulkan
  defines duct::rhi::CreateRHIDevice(config, window)
```

Recommended approach for this closure batch:

1. Keep the existing public factory declaration `rhi::CreateRHIDevice(config, window)` in the public RHI API.
2. Move only the factory definition and Vulkan implementation sources to `duct_rhi_vulkan`.
3. Link `duct_application` and any GPU/window integration tests that call `CreateRHIDevice()` against `duct_rhi_vulkan`.
4. Keep unit tests that only need API types linked against `duct_rhi`.
5. Do not introduce a backend registration system yet.

Important link-time contract:

- Any executable or library that calls `rhi::CreateRHIDevice()` must link the concrete backend target.
- This is acceptable for this batch because `duct_application` is the application boundary and can choose the backend.

Stop condition:

- If the split requires touching most RHI public headers or introducing multi-backend runtime selection, stop and reduce scope. The goal is target separation, not a full backend architecture rewrite.

---

## 4. Implementation Plan

This should be executed as five small commits or PR slices. Each slice must build independently.

### Slice 1 - Application Runtime Context

#### Objective

Move long-lived engine runtime ownership into `duct_application` without changing visible render behavior yet.

#### Files

Add:

- `engine/application/engine_context.h`
- Optional: `engine/application/engine_context.cpp`

Modify:

- `engine/application/application_internal.h`
- `engine/application/application.cpp`
- `engine/application/CMakeLists.txt`
- `docs/architecture/05-infrastructure/module-registry.md`

#### Tasks

1. Add `EngineContext` as a non-owning reference view.
2. Add a private application-owned runtime state struct in `Application::Impl`.
3. Construct resource/world/scene/camera systems from application setup.
4. Construct `GPUResourceBridge` after RHI creation when rendering is enabled, and make all render paths borrow this app-owned bridge. Do not leave per-path bridge ownership in place.
5. Provide a helper on `Application::Impl`, for example `BuildEngineContext()`, that returns the current non-owning view.
6. Convert `TriangleRenderPath` and `TexturedQuadRenderPath` to borrow `EngineContext`.
7. Do not keep a temporary second bridge inside any render path.

#### Acceptance Criteria

- `Application::Create()` still supports current modes.
- No new include-boundary violation appears.
- `duct_application` CMake dependencies explicitly reflect the app-level ownership of `duct_ecs`, `duct_resource`, `duct_scene`, `duct_camera`, and `duct_gpu_bridge`.
- The code has one obvious owner for the new runtime systems and one obvious non-owning context view for render paths.

#### Edge Cases

- Rendering disabled: context may have no RHI/GPU bridge; code must not dereference null.
- RHI creation failure: runtime systems that do not require RHI must clean up naturally.
- Partial construction failure: no leaked GPU bridge, resource registry, or world-owned system.

#### Stop Conditions

- Stop if lower modules need to include `engine/application/engine_context.h`.
- Stop if the context becomes a global singleton.
- Stop if this slice changes renderer behavior or resource loading semantics.

---

### Slice 2 - Unified Application Render Path Interface

#### Objective

Replace path-specific application/game-loop branches with one render-path contract.

#### Files

Add:

- `engine/application/render_path.h`
- `engine/application/render_path_factory.h`
- `engine/application/render_path_factory.cpp`
- Optional: `engine/application/clear_render_path.h`
- Optional: `engine/application/clear_render_path.cpp`

Modify:

- `engine/application/application_internal.h`
- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`
- `engine/application/triangle_render_path.h`
- `engine/application/triangle_render_path.cpp`
- `engine/application/textured_quad_render_path.h`
- `engine/application/textured_quad_render_path.cpp`
- `engine/application/CMakeLists.txt`

#### Tasks

1. Add `IRenderPath`.
2. Convert `TriangleRenderPath` to implement `IRenderPath`.
3. Convert `TexturedQuadRenderPath` to implement `IRenderPath`.
4. Add a factory for render mode selection.
5. Replace `Application::Impl` path fields with one `std::unique_ptr<IRenderPath> renderPath_`.
6. Collapse `game_loop.cpp` into one frame-graph path flow.
7. Preserve clear fallback behavior for unknown/no render mode.
8. Keep `scene_renderer::SceneRenderPath` temporarily reachable through an adapter or direct wrapper if Slice 3 has not moved it yet.

#### Preferred Game Loop Shape

```text
if rendering disabled:
  tick non-render app state
  continue

begin frame
if renderPath_:
  renderPath_->Tick(context)
  renderPath_->BuildFrameGraph(frameContext)
else:
  build clear fallback
execute frame graph
present
```

The actual code should follow existing error-handling patterns, but the branch structure should converge on this shape.

#### Acceptance Criteria

- `game_loop.cpp` contains no triangle/textured-quad/scene-specific graph-building branches.
- Current render modes still run through the same user-facing config strings.
- Render path shutdown happens before app runtime state teardown.
- Resize handling is either centralized or explicitly delegated through `IRenderPath::OnFramebufferResized()`.

#### Edge Cases

- `BuildFrameGraph()` failure must abort the current frame cleanly.
- `Tick()` failure must not leave a partially submitted frame.
- Unknown mode should preserve current fallback behavior unless this slice intentionally changes config validation.
- A path that fails during creation must release any already-created GPU handles before returning error.

#### Stop Conditions

- Stop if the interface is placed in `duct_scene_renderer`.
- Stop if the factory becomes a global registry or plugin system.
- Stop if the change forces renderer modules to depend on application headers.

---

### Slice 3 - Move Scene Preview Ownership to Application

#### Objective

Turn the current `scene_renderer::SceneRenderPath` into an application-owned scene preview path, leaving `duct_scene_renderer` as reusable renderer code.

#### Files

Add:

- `engine/application/scene_preview_render_path.h`
- `engine/application/scene_preview_render_path.cpp`
- Optional: `engine/application/scene_preview_bootstrap.h`
- Optional: `engine/application/scene_preview_bootstrap.cpp`

Modify:

- `engine/application/render_path_factory.cpp`
- `engine/application/CMakeLists.txt`
- `engine/rendering/scene_renderer/CMakeLists.txt`
- `engine/rendering/scene_renderer/scene_render_path.h`
- `engine/rendering/scene_renderer/scene_render_path.cpp`
- `tools/check_include_boundaries.py`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/05-infrastructure/module-registry.md`

Remove or stop building:

- `engine/rendering/scene_renderer/scene_render_path.h`
- `engine/rendering/scene_renderer/scene_render_path.cpp`

#### Tasks

1. Copy or move the application-specific scene preview path into `engine/application`.
2. Replace owned VFS/resource/world/scene/camera state with references from `EngineContext`.
3. Keep renderer-side GPU caches and `SceneRenderer` owned by the path.
4. Move fallback/sample resource registration into an application helper with a name that makes its temporary preview purpose explicit.
5. Replace direct `SceneCameraView` bootstrap writes with an entity containing `camera::CameraComponent` and scene transform components.
6. Per frame, run:
   - scene transform update
   - `camera::CameraSystem`
   - `scene_renderer::RenderCameraSystem`
   - `scene_renderer::SceneRenderer`
7. Ensure scene preview setup is idempotent. Re-entering the mode should not double-register the same entities/resources unless explicitly reset first.
8. Ensure the path releases GPU caches and renderer-owned GPU resources before app-owned `GPUResourceBridge` and RHI destruction.
9. Update boundary checker rules only if needed to make the new app-owned path legal while keeping `scene_renderer` strict.

#### Acceptance Criteria

- `duct_scene_renderer` does not compile or expose `scene_render_path.*`.
- `duct_scene_renderer` CMake no longer depends on app-only scene preview files.
- `engine/rendering/scene_renderer/**` still has no application/platform/Vulkan/serialization/tool JSON includes.
- `engine/application/**` may include `scene_renderer` public headers, but must not include `engine/rendering/vulkan/**`.
- The `"scene"` render mode still works as a preview path.
- Scene preview uses `CameraComponent` and `CameraSystem` for camera output.

#### Edge Cases

- No active camera: renderer does not crash and emits no scene draw work or a controlled no-camera result.
- Missing preview shader: path creation fails with a structured error.
- Duplicate preview resource registration: idempotent same-data registration is accepted only if existing registry semantics support it; otherwise bootstrap must guard before registering.
- Preview entity duplication: setup must mark or track that the bootstrap scene already exists.
- Window resize before first scene frame: path must not use stale viewport dimensions.
- GPU upload/cache failure: partial GPU resources must be released on failure.

#### Stop Conditions

- Stop if `SceneRenderer` starts owning `ecs::World`, `ResourceRegistry`, or `AssetRegistry`.
- Stop if `duct_scene_renderer` starts depending on `duct_camera`.
- Stop if a quick fix reintroduces direct `SceneCameraView` writes in the scene preview path instead of using `CameraSystem`.
- Stop if app helper code starts parsing `.ductmanifest` JSON; imported asset preview is a later batch.

---

### Slice 4 - RHI Vulkan Backend Target Split

#### Objective

Separate public RHI API from the Vulkan implementation target without redesigning the whole backend architecture.

#### Files

Add:

- `engine/rendering/vulkan/CMakeLists.txt` if it does not exist

Modify:

- `engine/rendering/rhi/CMakeLists.txt`
- `engine/rendering/CMakeLists.txt`
- `engine/application/CMakeLists.txt`
- GPU/window integration test CMake files that call `rhi::CreateRHIDevice`
- `tools/check_include_boundaries.py`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/05-infrastructure/module-registry.md`

#### Tasks

1. Remove `../vulkan/vk_*` source files from `duct_rhi`.
2. Add `duct_rhi_vulkan` with `engine/rendering/vulkan/vk_*` sources.
3. Link `duct_rhi_vulkan` against:
   - `duct_rhi`
   - `duct_platform`
   - `Vulkan::Vulkan`
4. Keep `rhi::CreateRHIDevice(config, window)` declared in the public RHI API for this batch.
5. Keep the current factory definition in the Vulkan backend target.
6. Link `duct_application` to `duct_rhi_vulkan`.
7. Link only GPU/window integration tests that call `CreateRHIDevice()` to `duct_rhi_vulkan`.
8. Keep pure unit tests and backend-neutral code linked against `duct_rhi`.
9. Update checker rules so backend headers do not leak into application or scene renderer.
10. Re-run CMake configure because target graph changes are involved.

#### Acceptance Criteria

- `duct_rhi` can be built without compiling `engine/rendering/vulkan/vk_*`.
- `duct_rhi_vulkan` owns all Vulkan implementation sources.
- `duct_application` still creates a Vulkan RHI device through the existing public factory.
- No public RHI header includes Vulkan backend headers.
- No application file includes `engine/rendering/vulkan/**`.
- Existing Vulkan/GPU integration tests remain opt-in by label/preset.

#### Edge Cases

- Link failures in tests that call `CreateRHIDevice()` mean those targets must link `duct_rhi_vulkan`.
- If `BackendName()` or similar helpers are currently implemented as Vulkan-specific no-arg helpers in `duct_rhi`, either keep them backend-neutral for this batch or move backend-specific behavior to `duct_rhi_vulkan`. Do not let this become broad API churn.
- If CMake exports or aliases assume one RHI target, update only the minimal app/test call sites.

#### Stop Conditions

- Stop if `duct_rhi` needs to depend publicly on `Vulkan::Vulkan` after the split.
- Stop if a lower renderer module directly links `duct_rhi_vulkan` without needing device creation.
- Stop if the split requires a full runtime backend selection system.

---

### Slice 5 - Docs, Checker, and Verification Closure

#### Objective

Lock the new boundaries into docs, CMake, and validation commands.

#### Files

Modify as needed:

- `tools/check_include_boundaries.py`
- `docs/architecture/00-overview.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/05-infrastructure/12-application.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/05-infrastructure/28-testing.md`
- `.github/workflows/ci.yml` only if target labels or CMake target names require it

#### Tasks

1. Update module-registry target list:
   - add `duct_rhi_vulkan`
   - ensure `duct_camera` is reflected as a real current target
   - ensure `duct_application` dependency table reflects runtime context ownership
   - ensure `duct_scene_renderer` no longer lists `scene_render_path.*` as owned code
2. Update Application architecture docs to describe:
   - application-owned runtime context
   - render-path interface
   - backend target selection at the app boundary
3. Update Scene Renderer docs to describe:
   - renderer-only ownership
   - caller-supplied world/resource/scene/camera data
   - no application sample bootstrap inside the module
4. Update RHI docs to describe:
   - public `duct_rhi`
   - concrete `duct_rhi_vulkan`
   - factory link-time contract
5. Update testing docs if test counts or labels changed.
6. Ensure checker rules match the new physical layout.

#### Acceptance Criteria

- Docs no longer claim scene preview ownership lives in `duct_scene_renderer`.
- Docs no longer claim Vulkan implementation is compiled directly into public `duct_rhi`.
- Test counts in docs are not stale if this batch changes registration.
- Checker rules encode the new boundary instead of relying on comments.

#### Stop Conditions

- Stop if docs describe a future architecture that the code did not actually implement.
- Stop if checker rules are relaxed broadly to make the build pass.
- Stop if CI is changed to skip tests instead of fixing target labels/dependencies.

---

## 5. Boundary Rules to Preserve

### 5.1 Allowed Dependencies

| From | May depend on | Reason |
| --- | --- | --- |
| `duct_application` | platform, RHI, concrete RHI backend, frame graph, GPU bridge/upload, ECS, scene, resource, camera, scene renderer | Application is the top-level orchestration owner. |
| `duct_scene_renderer` | core, RHI, frame graph, GPU bridge/upload, ECS, resource, scene | Renderer reads scene/resource state and emits draw work. |
| `duct_camera` | core, ECS, scene | Camera system reads transforms and writes scene camera view. |
| `duct_scene` | core, ECS, serialization if already established | Scene owns pure runtime scene data. |
| `duct_resource` | core | Runtime resource semantics remain backend/tool independent. |
| `duct_rhi_vulkan` | RHI, platform, Vulkan SDK | Concrete backend implementation. |

### 5.2 Forbidden Dependencies

| Module | Must not depend on | Reason |
| --- | --- | --- |
| `duct_scene_renderer` | application | Prevent renderer from becoming app bootstrap. |
| `duct_scene_renderer` | platform | Window/input belongs above renderer. |
| `duct_scene_renderer` | `engine/rendering/vulkan/**` | Renderer talks to RHI only. |
| `duct_scene_renderer` | serialization/tool JSON | Renderer should not parse scene/resource files. |
| `duct_camera` | scene_renderer | Camera writes shared scene data; renderer adapts it. |
| `duct_scene` | rendering/application/platform | Scene must remain pure engine data. |
| `duct_resource` | rendering/application/tool JSON | Runtime resource code must stay backend and JSON-tool independent. |
| `duct_rhi` | Vulkan implementation sources | Public API target must not compile concrete backend code. |
| `duct_application` | `engine/rendering/vulkan/**` includes | Application links backend target but should not include backend internals. |

---

## 6. Failure Handling and Cleanup Rules

### 6.1 Application Create Failure

If any step in `Application::Create()` fails:

1. Return the existing project `Result`/error pattern.
2. Destroy any successfully created render path before destroying runtime context.
3. Destroy GPU caches before `GPUResourceBridge`.
4. Destroy `GPUResourceBridge` before `RHIDevice`.
5. Leave no partially initialized singleton/global state.

### 6.2 Render Path Initialization Failure

If a render path fails to initialize:

1. Release any shader modules, pipelines, descriptor sets, buffers, and uploaded GPU resources it created.
2. Do not leave preview entities half-created unless the whole application is also failing and the world is about to be destroyed.
3. Return a structured error. Do not silently fall back to clear mode unless current user-facing behavior already does so for that exact condition.

### 6.3 Per-Frame Failure

If `Tick()` or `BuildFrameGraph()` fails:

1. Abort the current frame using existing RHI/frame failure handling.
2. Do not submit partially built command work.
3. Log enough context to identify the path name and failing stage.
4. Keep app shutdown safe after the failed frame.

### 6.4 Scene Bootstrap Idempotency

Scene preview bootstrap must be explicit about whether it is:

- one-shot per application lifetime, or
- resettable per render-path recreation.

If one-shot:

- store a private flag or marker entity in application-owned preview state.
- guard duplicate resource and entity registration.

If resettable:

- track created entities/resources and remove or replace them during path shutdown.
- do not assume `World` is empty.

Preferred v0: one-shot per application lifetime, because current preview is a temporary development path and world reset semantics are not the focus of this batch.

### 6.5 GPU Resource Lifetime

Renderer-owned GPU objects must be released before the app destroys:

1. scene preview render path
2. GPU caches
3. `GPUResourceBridge`
4. RHI device

Do not store raw references to destroyed bridge/device objects inside caches after path shutdown.

---

## 7. Tests and Verification

### 7.1 Test Strategy

This closure batch is mostly architecture and ownership refactor, so tests should focus on contract preservation:

| Area | Required coverage |
| --- | --- |
| Render mode parsing/factory | Known modes select correct path type or stable fallback. |
| Game loop compile coverage | All render modes compile through one interface. |
| Camera flow | Existing `duct_camera` tests continue to prove active camera selection and invalid no-camera behavior. |
| Scene renderer | Existing scene renderer unit/integration tests continue to pass with caller-owned world/resource state. |
| RHI split | Backend-neutral tests link only `duct_rhi`; device-creation tests link `duct_rhi_vulkan`. |
| Boundary checker | Enforces app/renderer/backend include rules. |

Do not invent doctest-style tests. The repo uses standalone `assert()` executables registered through CMake/CTest.

### 7.2 Suggested New or Updated Tests

Add or update only where the implementation creates a testable seam:

1. `tests/unit/application/test_render_path_factory.cpp`
   - covers `"triangle"`, `"textured_quad"`, `"scene"`, and unknown mode behavior if the factory can be tested without creating a real window/RHI.
2. `tests/unit/application/test_render_mode.cpp`
   - if mode parsing is separated from path construction.
3. Existing camera tests
   - ensure no-active-camera and priority behavior still pass.
4. Existing scene renderer tests
   - update fixtures if `scene_render_path.*` removal changes include paths.
5. Existing GPU/window integration tests
   - update links to `duct_rhi_vulkan`.

If a proposed test requires real window/RHI setup in a unit target, do not force it. Prefer a smaller pure helper test or rely on existing integration coverage.

### 7.3 Required Local Commands

Use the Windows-local watchdog path for configure/build/test:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan" --output-on-failure
python tools/check_include_boundaries.py --root .
```

After target registration changes:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -N
```

Optional GPU/window verification when a capable local environment is available:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L "gpu|window|vulkan" --output-on-failure
```

### 7.4 CI Expectations

Do not change CI to avoid failures.

CI should continue to run:

- configure
- build
- include-boundary checker
- unit tests
- non-GPU integration tests excluding `gpu|window|vulkan`

If `duct_rhi_vulkan` target creation changes target names or required packages, update CI only to keep equivalent coverage working.

---

## 8. Review Checklist

Use this before merging the closure batch.

### 8.1 Ownership

- [ ] `Application::Impl` owns runtime context systems.
- [ ] Render paths receive non-owning context references.
- [ ] `SceneRenderer` does not own app runtime state.
- [ ] Scene preview path owns only path/renderer-specific GPU resources.
- [ ] Shutdown order is explicit enough to avoid dangling bridge/device references.

### 8.2 Dependency Direction

- [ ] No lower module includes application headers.
- [ ] `duct_scene_renderer` has no application/platform/Vulkan/tool JSON includes.
- [ ] `duct_camera` has no scene-renderer dependency.
- [ ] `duct_resource` stays JSON-tool and rendering independent.
- [ ] `duct_application` links concrete backend target but does not include backend internals.
- [ ] Boundary checker passes.

### 8.3 Render Loop

- [ ] `game_loop.cpp` does not branch by concrete path type.
- [ ] Frame begin/abort/present behavior is preserved.
- [ ] Resize behavior is centralized or delegated through `IRenderPath`.
- [ ] Unknown/no render mode behavior is preserved or intentionally documented.
- [ ] Render disabled mode remains safe.

### 8.4 Scene Preview

- [ ] Preview setup is explicitly temporary/sample app code.
- [ ] Camera entity uses `CameraComponent`.
- [ ] `CameraSystem` writes `SceneCameraView`.
- [ ] `RenderCameraSystem` writes renderer view data.
- [ ] Missing active camera does not crash.
- [ ] Duplicate bootstrap is guarded.

### 8.5 RHI Split

- [ ] `duct_rhi` does not compile `vk_*` sources.
- [ ] `duct_rhi_vulkan` compiles Vulkan implementation.
- [ ] `duct_application` links `duct_rhi_vulkan`.
- [ ] GPU/window tests that create devices link `duct_rhi_vulkan`.
- [ ] Backend-neutral unit tests do not need `duct_rhi_vulkan`.
- [ ] No public RHI header includes Vulkan backend internals.

### 8.6 Docs and Tests

- [ ] Module registry reflects real current targets.
- [ ] Architecture docs match implemented ownership.
- [ ] Test counts/labels are updated only if actually changed.
- [ ] New tests follow standalone `assert()` executable style.
- [ ] Required local commands pass or failures are documented with exact command/output.

---

## 9. Commit Slicing

Preferred commit order:

1. `application: add engine context runtime ownership`
2. `application: unify render path interface`
3. `application: move scene preview path out of scene renderer`
4. `rhi: split vulkan backend target`
5. `docs: sync architecture boundary closure`

Each commit should be buildable. If that becomes impractical, combine adjacent slices only when the combined commit has a clear boundary and passes the same validation commands.

Avoid mixing these into one commit:

- RHI target split and scene preview ownership move.
- Docs-only updates and code changes that alter ownership.
- Test label changes and unrelated implementation refactors.

---

## 10. Relationship to Asset-to-Frame v1

This plan does not replace `docs/implementation/2026-05-08-asset-to-frame-v1-parallel.md`. It should run before the implementation batches in that plan.

After this closure gate, the next useful visible milestone remains:

```text
imported manifest output
  -> MountAssetManifest / LoadResourceNow<T>
  -> app-owned world/resource context
  -> camera-owned SceneCameraView
  -> SceneRenderer draw commands
  -> visible runtime scene preview
```

The reason to close boundaries first is that imported asset preview should be built on the final ownership shape:

- app owns runtime context
- resource owns loading semantics
- camera owns camera selection
- scene renderer owns draw extraction
- RHI backend is selected at app boundary

That prevents the next feature batch from copying temporary preview ownership into long-term engine architecture.

---

## 11. Final Stop/Go Gate

Go to the next visible Asset-to-Frame implementation only if all statements are true:

1. `python tools/check_include_boundaries.py --root .` passes.
2. Unit and non-GPU integration tests pass locally or have an explained environment-only blocker.
3. `duct_scene_renderer` no longer contains the application scene preview path.
4. `game_loop.cpp` no longer dispatches frame graph work by concrete path type.
5. `duct_rhi` and `duct_rhi_vulkan` are separate targets.
6. Docs match the implemented target graph.
7. There is no new runtime dependency from engine resource code to JSON/tool-side manifest IO.

If any item fails, stop and finish the closure before continuing feature work.
