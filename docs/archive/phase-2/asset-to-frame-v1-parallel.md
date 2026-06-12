# Phase 2 Asset-to-Frame v1 — Parallel Execution Plan

Status: final planning baseline, reviewed against the repository on 2026-05-08.

This plan continues after Phase 2 Batch 12. Batch 13 is this planning batch. The
implementation batches below start at B14.

> 2026-05-10 update: architecture-boundary closure landed before these batches.
> Treat any older `SceneRenderPath` references below as the app-owned
> `ScenePreviewRenderPath` in `engine/application/scene_preview_render_path.*`.
> Any old `engine/rendering/scene_renderer/scene_render_path.*` task path now maps
> to that application-owned preview path. `duct_camera`,
> `duct_postprocess`, and `duct_rhi_vulkan` are real targets now, and
> `duct_scene_renderer` no longer owns application scene-preview bootstrap.

## Objective

Build the first durable Asset-to-Frame path:

```text
AssetManifest / future bundle metadata
  -> mounted assets + dependency edges
  -> typed load plan
  -> sync now / async later load requests
  -> ResourceRegistry
  -> Scene entities
  -> Camera view contract
  -> SceneRenderer draw commands
  -> Postprocess-ready frame graph output
```

The important constraint is long-term shape, not just landing the next visible
feature. Async loading, cook/bundle runtime consumption, richer materials, and
postprocess must fit this path without requiring API rewrites.

## Current Fact Baseline

Real targets in the repo today:

- `duct_core`
- `duct_platform`
- `duct_rhi`
- `duct_rhi_vulkan`
- `duct_frame_graph`
- `duct_gpu_bridge`
- `duct_gpu_upload`
- `duct_ecs`
- `duct_serialization`
- `duct_resource`
- `duct_scene`
- `duct_scene_renderer`
- `duct_postprocess`
- `duct_camera`
- `duct_application`
- `duct_runtime`
- `duct_editor`
- `duct_asset_manifest_io`
- `duct_asset_importer_core`

Not real targets yet:

- `duct_vfx`
- `duct_weather`
- `duct_physics`
- `duct_animation`
- `duct_save`

Relevant landed Resource state:

- `ManifestMountResult` already exposes mounted assets and dependency edges.
- `ResourceLoadRequest` already provides the typed request shape needed by
  sync and future async loading.
- `LoadResourceNow<T>()` is sync-only but has the right input contract.
- `duct_asset_manifest_io` is tool/editor/dev convenience only. Runtime must
  not link the JSON/nlohmann tool boundary.
- Current manifest kind/usage is albedo-only for texture dependencies:
  `ManifestAssetKind::AlbedoTexture` and `ManifestDependencyUsage::Albedo`.
  Asset-to-Frame v1 must not pretend normal/MR/emissive dependencies are
  represented in manifests until the manifest schema is extended.

Relevant landed rendering state:

- Camera v0 is a real `duct_camera` target; it writes `scene::SceneCameraView`.
- `duct_scene_renderer` still owns renderer-side `RenderViewData` and
  `RenderCameraSystem`, but no longer owns application scene-preview bootstrap.
- `SceneRenderer` consumes `RenderViewData` singleton and emits draw commands.
- Material GPU cache currently binds one albedo sampler and one material UBO.
- `MaterialResource` already has factors and four texture refs in memory, but
  `.ductmaterial` v0 serialization only persists base color + albedo texture.

## Non-Negotiable Guardrails

1. Runtime must not link `duct_asset_manifest_io` or `nlohmann-json`.
2. Lower layers must not include upper-layer headers. In particular,
   `duct_scene_renderer` must not include headers from a new `duct_camera`
   target.
3. Shared cross-module runtime data goes in the lowest legitimate owner. For
   Camera -> Renderer, the shared view data contract belongs in `duct_scene`,
   not `duct_camera`.
4. Async compatibility is mandatory at the API boundary, but the first async
   implementation can be staged later.
5. Public data contracts must have explicit validity states. Do not rely on
   stale singleton absence/presence.
6. Every batch must be independently buildable and have targeted tests.
7. E2E tests land after the APIs they exercise. They are an integration gate,
   not a truly parallel batch.
8. Shared CMake/test files are integration touchpoints. The plan avoids large
   overlap, but it does not pretend there is zero file overlap.

## Initial Draft Corrections

The original five-batch draft was directionally useful but had these factual
holes:

| Issue | Fix in this plan |
|---|---|
| Claimed zero file overlap, but multiple batches touched `tests/unit/resource/CMakeLists.txt`, `tests/unit/rendering/CMakeLists.txt`, and `test_scene_renderer.cpp`. | Treat CMake/test integration as explicit merge touchpoints. Put E2E after API batches. |
| Proposed `CameraViewData` in `duct_camera`, then had `duct_scene_renderer` read it. That creates an L5 -> L6 dependency. | Put shared `SceneCameraView` in `duct_scene`; `duct_camera` writes it and `duct_scene_renderer` reads it. |
| Said "no active camera -> no singleton written", but `World` has no singleton removal API and stale data would survive. | Add an explicit `hasActiveCamera` flag and write deterministic invalid/identity data every frame. |
| LoadPlan had both `Result<LoadPlan>` errors and `hasCycles` in the result. | Remove `hasCycles`; cycles are `Err(InvalidData)` with diagnostics. |
| Topological dependency direction was easy to misread. | Pin semantics: `fromAssetId` waits for `toAssetId`; initial batch is nodes with zero remaining dependencies. |
| Postprocess skeleton was a virtual no-op abstraction. | Make a concrete FrameGraph-facing tonemap placeholder with input/output handles and `Result`, no unnecessary virtual base yet. |
| Material v1 mixed CPU format, GPU descriptor layout, shader layout, and renderer behavior into one large batch. | Split CPU validation/format from GPU renderer binding. |
| E2E expected Camera and Material APIs before they existed. | Make E2E consume B14/B16/B19/B20 and land after them. |

## Parallel Strategy

Use three lanes and merge in waves:

```text
Wave 1: durable interfaces
  B14 Resource LoadPlan
  B15 Async loading contract
  B16 Camera contract/system
  B17 Postprocess target skeleton

Wave 2: renderer/material implementation
  B18 shared test fixture extraction
  B19 MaterialResource validation + ductmaterial v1
  B20 SceneRenderer material GPU v1

Wave 3: integration and scale
  B21 Asset-to-Frame E2E
  B22 SceneRenderPath sample wiring
  B23 scale/perf/regression gate
```

Safe parallel start:

- B14, B15, B16, B17 can be implemented in parallel if each worker owns its
  listed files.
- B18 can start immediately because it is a pure test-fixture extraction, but
  should merge before B20/B21 expand renderer tests.
- B19 and B20 should not be developed by separate workers unless write scopes
  are strictly split: B19 owns `engine/resource/**`; B20 owns
  `engine/rendering/scene_renderer/**`.
- B16 must move the minimal `SceneRenderPath` camera wiring into B16 itself.
  Current rendering integration tests must keep working after B16, before B22
  lands. Do not add old-camera compatibility branches.

## Task Mode Rules

Use the checklists below as the execution contract for subagents and parallel
workers.

- Each worker owns exactly one batch unless explicitly assigned otherwise.
- Each worker must stay inside that batch's Write Scope, except for mechanical
  conflict resolution in shared CMake/test registration files.
- Each worker must read the relevant architecture doc and engineering guideline
  files before editing.
- Each worker must run the targeted acceptance command for its batch when
  feasible and report any skipped validation.
- If a worker discovers a required cross-batch API change, it must stop and
  report the dependency instead of expanding its own write scope.
- B21 and B23 are integration batches. Do not start them until their dependency
  batches have landed or are available in the worker branch.

## Batch B14 — Resource LoadPlan v1

### Purpose

Convert `ManifestMountResult` into deterministic load batches. This is the
bridge between today's sync loading and future async loading.

### Write Scope

- Create `engine/resource/load_plan.h`
- Create `engine/resource/load_plan.cpp`
- Create `tests/unit/resource/test_load_plan.cpp`
- Modify `engine/resource/CMakeLists.txt`
- Modify `tests/unit/resource/CMakeLists.txt`

### Contract

```cpp
struct LoadNode {
    ResourceLoadRequest request;
    ManifestAssetKind kind = ManifestAssetKind::Unknown;
    std::uint32_t slot = 0;
    std::string vfsPath;
    std::vector<std::size_t> dependsOn;
    std::vector<std::size_t> dependedBy;
};

struct LoadBatch {
    std::vector<std::size_t> nodeIndices;
};

struct LoadPlan {
    duct::core::AssetId rootMeshAssetId{};
    std::vector<LoadNode> nodes;
    std::vector<LoadBatch> batches;
};

[[nodiscard]] auto BuildLoadPlan(const ManifestMountResult& mountResult) -> Result<LoadPlan>;
```

### Dependency Semantics

`ManifestMountedDependency{fromAssetId, toAssetId}` means:

```text
fromAssetId depends on toAssetId
fromAssetId must not load before toAssetId is available
```

Implementation detail:

- `dependsOn[fromIndex].push_back(toIndex)`
- `dependedBy[toIndex].push_back(fromIndex)`
- `remainingDependencies[fromIndex] += 1`
- Initial batch is every node with `remainingDependencies == 0`

This ensures an albedo texture loads before the material that references it.

### Required Validation

Return `Err(ErrorCode::InvalidData)` for:

- duplicate mounted `AssetId`
- dependency `fromAssetId` not in mounted assets
- dependency `toAssetId` not in mounted assets
- self-loop dependency
- cycle detected by topological sort

Empty mount result is valid and returns empty `nodes` and `batches`.

### Determinism

- Preserve `mountResult.assets` order in `nodes`.
- Preserve asset order inside each batch.
- Use `unordered_map<AssetId, size_t, AssetIdHash>` only for lookup; never let
  unordered iteration decide output order.

### Task Checklist

- [ ] B14.T1 Read `docs/architecture/02-systems/06-resource.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B14.T2 Add `engine/resource/load_plan.h` with `LoadNode`,
  `LoadBatch`, `LoadPlan`, and `BuildLoadPlan()`.
- [ ] B14.T3 Add `engine/resource/load_plan.cpp` with deterministic
  AssetId-to-index lookup and Kahn topological batching.
- [ ] B14.T4 Validate duplicate mounted assets, dangling dependencies,
  self-loops, and cycles as `ErrorCode::InvalidData`.
- [ ] B14.T5 Preserve `mountResult.assets` order in `nodes` and batch order.
- [ ] B14.T6 Register the source file and test target in the resource CMake
  files.
- [ ] B14.T7 Add `tests/unit/resource/test_load_plan.cpp` covering every case
  listed below.
- [ ] B14.T8 Run the targeted build and `ctest` commands in this batch.
- [ ] B14.T9 Report changed files and any skipped validation.

### Tests

Cover:

- empty result
- single asset
- two independent assets in same batch
- material -> texture linear dependency
- diamond dependency from synthetic mounted data
- dangling `fromAssetId`
- dangling `toAssetId`
- duplicate mounted asset
- self-loop
- synthetic cycle

Cycle tests may construct `ManifestMountResult` directly because current public
manifest validation intentionally rejects most cyclic shapes before mount.

### Acceptance

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_load_plan
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -R duct_test_load_plan
```

## Batch B15 — Resource Async Loading Contract v0

### Purpose

Define the future async boundary now, without implementing a full worker
thread scheduler yet. Later async work should replace internals, not public
API shape.

### Write Scope

- Create `engine/resource/resource_load_status.h`
- Create `engine/resource/resource_load_queue.h`
- Create `engine/resource/resource_load_queue.cpp`
- Create `tests/unit/resource/test_resource_load_queue.cpp`
- Modify `engine/resource/CMakeLists.txt`
- Modify `tests/unit/resource/CMakeLists.txt`

### Contract Shape

```cpp
enum class ResourceLoadState : std::uint8_t {
    Pending,
    LoadingCpu,
    WaitingForGpuUpload,
    Ready,
    Failed,
    Cancelled,
};

struct ResourceLoadTicket {
    std::uint64_t id = 0;
};

struct ResourceLoadProgress {
    ResourceLoadState state = ResourceLoadState::Pending;
    duct::core::AssetId assetId{};
    float progress01 = 0.0f;
    std::optional<ErrorCode> error;
    std::string message;
};

class ResourceLoadQueue {
public:
    explicit ResourceLoadQueue(ResourceRegistry& resources, const AssetRegistry& assets);

    [[nodiscard]] auto Submit(ResourceLoadRequest request) -> Result<ResourceLoadTicket>;
    [[nodiscard]] auto GetProgress(ResourceLoadTicket ticket) const
        -> Result<ResourceLoadProgress>;
    [[nodiscard]] auto Cancel(ResourceLoadTicket ticket) -> Result<void>;

    template <typename T>
    [[nodiscard]] auto GetReadyHandle(ResourceLoadTicket ticket) const
        -> Result<ResourceHandle<T>>;

    [[nodiscard]] auto DrainReady() -> Result<void>;
};
```

The v0 queue can execute synchronously under the hood. What matters is that the
API and tests establish:

- queue ownership is explicit: `ResourceLoadQueue` borrows `ResourceRegistry`
  and `AssetRegistry`, and does not own resources
- v0 thread model is explicit: `ResourceLoadQueue` is main-thread only and not
  thread-safe. `Submit()`, `GetProgress()`, `Cancel()`, `GetReadyHandle<T>()`,
  and `DrainReady()` must all be called from the owner thread. Future async
  implementation may move CPU I/O internally, but must preserve the public
  main-thread-facing API.
- typed request input is `ResourceLoadRequest`
- tickets are stable handles
- progress has explicit states
- failed progress carries `std::optional<ErrorCode>` because the project has no
  success `ErrorCode`
- ready typed handles are retrievable through `GetReadyHandle<T>()`, with type
  mismatch reported as `ResourceTypeMismatch`
- cancellation is observable
- `DrainReady()` exists as the future main-thread integration point; in v0 it
  may only finalize synchronously completed requests
- dependency-aware callers can submit requests in the order produced by
  `LoadPlan` once B14 is present

### Explicit Non-Goals

- no worker thread pool
- no render-thread GPU handoff yet
- no bundle reader
- no hot reload
- no public cross-thread queue API yet

### Task Checklist

- [ ] B15.T1 Read `docs/architecture/02-systems/06-resource.md`,
  `docs/architecture/05-infrastructure/threading-model.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B15.T2 Add `resource_load_status.h` with `ResourceLoadState`,
  `ResourceLoadTicket`, and `ResourceLoadProgress`.
- [ ] B15.T3 Add `resource_load_queue.h/.cpp` with the exact queue API listed
  above.
- [ ] B15.T4 Implement v0 using synchronous `LoadResourceNow<T>()`-compatible
  behavior while preserving ticket/progress semantics.
- [ ] B15.T5 Capture owner thread identity in debug/development builds and
  assert or return `InvalidData` on cross-thread public API access.
- [ ] B15.T6 Store enough per-ticket type information to make
  `GetReadyHandle<T>()` reject mismatched resource types.
- [ ] B15.T7 Define and test the chosen behavior for cancelling a ready ticket.
- [ ] B15.T8 Register the source file and test target in the resource CMake
  files.
- [ ] B15.T9 Add `tests/unit/resource/test_resource_load_queue.cpp` covering
  every case listed below.
- [ ] B15.T10 Run the targeted build and `ctest` commands for
  `duct_test_resource_load_queue`.
- [ ] B15.T11 Report changed files and any skipped validation.

### Tests

Cover:

- submit valid request returns a non-null ticket
- synchronous v0 request reaches `Ready`
- `GetReadyHandle<T>()` returns the loaded handle for the matching type
- `GetReadyHandle<T>()` rejects a mismatched type
- invalid ticket returns `InvalidData`
- cancelled pending ticket reports `Cancelled`
- cancelling a ready ticket is a no-op or rejected, but the behavior must be
  documented in the test name
- failed load preserves `ErrorCode` and message
- owner-thread-only behavior is documented in the API and covered by a debug
  assertion or explicit negative test when practical

### Acceptance

Targeted build/test for `duct_test_resource_load_queue`.

## Batch B16 — Camera Contract and System v0

### Purpose

Move camera ownership out of `duct_scene_renderer` without creating a reverse
layer dependency.

### Critical Layer Decision

The shared view contract belongs in `duct_scene`, not in `duct_camera`.

```text
duct_camera (L6)
  depends on duct_scene
  writes duct::scene::SceneCameraView singleton

duct_scene_renderer (L5)
  depends on duct_scene
  reads duct::scene::SceneCameraView singleton
  writes existing RenderViewData for renderer internals
```

`duct_scene_renderer` must never include `engine/camera/**`.

### Write Scope

- Create `engine/camera/camera_component.h`
- Create `engine/camera/camera_system.h`
- Create `engine/camera/camera_system.cpp`
- Create `engine/camera/CMakeLists.txt`
- Create `tests/unit/camera/test_camera_system.cpp`
- Create `tests/unit/camera/CMakeLists.txt`
- Modify `engine/CMakeLists.txt`
- Modify `tests/unit/CMakeLists.txt`
- Modify `engine/scene/CMakeLists.txt`
- Create `engine/scene/components/camera_view.h`
- Create `engine/scene/components/viewport.h`
- Modify `engine/rendering/scene_renderer/render_camera_system.cpp`
- Modify `engine/rendering/scene_renderer/render_camera.h`
- Modify `engine/rendering/scene_renderer/scene_renderer.cpp`
- Modify `engine/application/scene_preview_render_path.cpp`
- Modify `tests/unit/rendering/test_render_camera_system.cpp`
- Modify `tests/unit/rendering/test_scene_renderer.cpp`

### Shared Data Contract

`SceneCameraView` lives in `engine/scene/components/camera_view.h`.
`SceneViewport` lives in `engine/scene/components/viewport.h`. They are shown
together here because they form one scene-level camera contract.

```cpp
namespace duct::scene {

struct SceneCameraView {
    bool hasActiveCamera = false;
    duct::math::float4x4 viewMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 projectionMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 viewProjectionMatrix = duct::math::float4x4::Identity();
    duct::math::float3 cameraPosition{};
};

struct SceneViewport {
    float aspectRatio = 16.0f / 9.0f;
};

} // namespace duct::scene
```

### Camera Component

```cpp
namespace duct::camera {

enum class ProjectionType : std::uint8_t {
    Perspective,
    Orthographic,
};

struct CameraComponent {
    ProjectionType projection = ProjectionType::Perspective;
    float fovY = duct::math::kPi / 4.0f;
    float nearPlane = 0.1f;
    float farPlane = 1000.0f;
    float orthoSize = 10.0f;
    std::int32_t priority = 0;
    bool active = true;
};

} // namespace duct::camera
```

### Behavior

- `CameraSystem` queries `CameraComponent + LocalToWorld`.
- `CameraSystem` reads `duct::scene::SceneViewport` singleton for aspect ratio,
  defaulting to 16:9 only when the singleton is absent.
- `SceneRenderPath` or the host viewport owner writes `SceneViewport` before
  `CameraSystem::OnUpdate()`. Do not keep `RenderViewport` as the canonical
  cross-module viewport source.
- Inactive cameras are ignored.
- Highest priority wins.
- Priority ties resolve deterministically by lower `EntityHandle::index`.
- Invalid projection parameters are skipped with a warning.
- If no valid active camera exists, write `SceneCameraView{.hasActiveCamera=false}`.
- If a valid camera exists, write `hasActiveCamera=true` and computed matrices.
- `RenderCameraSystem` reads `duct::scene::SceneCameraView` and writes
  `RenderViewData`.
- `RenderViewData` should gain `bool hasActiveCamera` so `SceneRenderer` can
  skip drawing when no valid camera exists.

### Migration Rule

Keep `render_camera.h` as the renderer internal view-data header for now, but
remove renderer ownership of the public camera component. Do not leave two
camera selection systems active.

### Intermediate Compatibility Rule

B16 must be independently mergeable. Existing `SceneRenderPath` and rendering
integration tests must keep working after B16, before B22 lands. Because
`duct_scene_renderer` must never include `engine/camera/**`, the allowed
strategy is to make `SceneRenderPath` write a renderer-local bootstrap
`SceneCameraView` and `SceneViewport`, then run `RenderCameraSystem` to convert
that shared scene contract into `RenderViewData`. Do not add old-camera
compatibility branches, and do not link `duct_scene_renderer` to `duct_camera`.

### Task Checklist

- [ ] B16.T1 Read `docs/architecture/02-systems/24-camera.md`,
  `docs/architecture/02-systems/05-scene-world.md`,
  `docs/architecture/01-core/03c-rendering-scene.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B16.T2 Add `SceneCameraView` and `SceneViewport` pure-data contracts
  under `engine/scene/components/`.
- [ ] B16.T3 Add the `duct_camera` target with `CameraComponent` and
  `CameraSystem`.
- [ ] B16.T4 Implement camera selection using active flag, priority, deterministic
  tie-breaking, `LocalToWorld`, and `SceneViewport`.
- [ ] B16.T5 Make `CameraSystem` write `SceneCameraView` every update, including
  invalid/no-camera frames.
- [ ] B16.T6 Update `RenderCameraSystem` to consume `SceneCameraView` and write
  `RenderViewData`.
- [ ] B16.T7 Add `RenderViewData.hasActiveCamera` and make `SceneRenderer`
  skip draws when it is false.
- [ ] B16.T8 Remove public camera ownership from scene renderer without leaving
  a second active camera component path.
- [ ] B16.T9 Update `SceneRenderPath` to write a renderer-local bootstrap
  `SceneCameraView` and `SceneViewport` before `RenderCameraSystem` runs.
  `SceneRenderPath` must not own `CameraSystem` or include `engine/camera/**`.
- [ ] B16.T10 Register the new target and tests in CMake.
- [ ] B16.T11 Add camera and affected renderer tests covering every case listed
  below.
- [ ] B16.T12 Run the targeted camera, render-camera, affected scene renderer,
  and existing scene-renderer integration tests when feasible.
- [ ] B16.T13 Report changed files and any skipped validation.

### Tests

Cover:

- default component values
- active perspective camera writes valid scene view
- inactive camera writes invalid scene view
- no camera writes invalid scene view
- invalid FOV is skipped
- highest priority wins
- priority tie is deterministic
- orthographic projection succeeds
- `SceneViewport` aspect changes are reflected in the next camera update
- `RenderCameraSystem` converts `SceneCameraView` to `RenderViewData`
- `SceneRenderer` produces no draw commands when `RenderViewData.hasActiveCamera == false`
- current `SceneRenderPath` still produces valid render view data before B22

### Acceptance

Build and run `duct_test_camera_system`, `duct_test_render_camera_system`, and
affected scene renderer tests.

## Batch B17 — Postprocess FrameGraph Skeleton

### Purpose

Create a real `duct_postprocess` target with a concrete FrameGraph-facing
tonemap placeholder. Avoid a virtual pass hierarchy until there is more than
one real pass.

### Write Scope

- Create `engine/rendering/postprocess/postprocess_types.h`
- Create `engine/rendering/postprocess/tonemap_pass.h`
- Create `engine/rendering/postprocess/tonemap_pass.cpp`
- Create `engine/rendering/postprocess/CMakeLists.txt`
- Create `tests/unit/rendering/test_postprocess.cpp`
- Modify `engine/rendering/CMakeLists.txt`
- Modify `tests/unit/rendering/CMakeLists.txt`

### Contract Shape

```cpp
struct PostProcessImage {
    frame_graph::ResourceHandle resource = frame_graph::kInvalidResourceHandle;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
};

struct TonemapPassDesc {
    PostProcessImage hdrInput;
    PostProcessImage ldrOutput;
    float exposure = 1.0f;
};

[[nodiscard]] auto AddTonemapPass(frame_graph::FrameGraph& graph,
                                  const TonemapPassDesc& desc) -> Result<PostProcessImage>;
```

v0 implementation may add a named FrameGraph pass whose execute callback returns
`Ok`, but it must validate input/output handles and dimensions. This is a
compile-time and graph-contract skeleton, not a visual tonemap implementation.

### Dependencies

`duct_postprocess` links:

- `duct_core`
- `duct_rhi`
- `duct_frame_graph`

It must not depend on ECS, Scene, Resource, Camera, or SceneRenderer.

### Tests

Cover:

- valid desc adds a pass and returns the output image
- invalid input handle returns `InvalidData`
- invalid output handle returns `InvalidData`
- zero dimensions return `InvalidData`
- graph compiles after adding the pass

### Task Checklist

- [ ] B17.T1 Read `docs/architecture/02-systems/16-post-processing.md`,
  `docs/architecture/01-core/03a-rendering-rhi.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B17.T2 Add `engine/rendering/postprocess/postprocess_types.h`.
- [ ] B17.T3 Add `tonemap_pass.h/.cpp` with `AddTonemapPass()`.
- [ ] B17.T4 Validate input/output handles, dimensions, and formats before
  adding the pass.
- [ ] B17.T5 Add the `duct_postprocess` CMake target with only the allowed
  dependencies.
- [ ] B17.T6 Add `tests/unit/rendering/test_postprocess.cpp` covering every
  case listed above.
- [ ] B17.T7 Run the targeted build and `ctest` commands for postprocess.
- [ ] B17.T8 Report changed files and any skipped validation.

## Batch B18 — Shared Rendering Test Fixture Extraction

### Purpose

Reduce duplicated heavy mock setup before adding E2E and material v1 tests.

### Write Scope

- Create `tests/unit/rendering/mock_rhi_device.h`
- Modify `tests/unit/rendering/test_scene_renderer.cpp`
- Modify `tests/unit/rendering/CMakeLists.txt` only if needed

### Rules

- Pure extraction only.
- No behavior changes.
- No new renderer expectations in this batch.
- Keep line movement limited to mock extraction.

### Task Checklist

- [ ] B18.T1 Read `docs/architecture/01-core/03c-rendering-scene.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B18.T2 Identify the existing mock RHI/device fixture in
  `tests/unit/rendering/test_scene_renderer.cpp`.
- [ ] B18.T3 Extract only the reusable fixture into
  `tests/unit/rendering/mock_rhi_device.h`.
- [ ] B18.T4 Update `test_scene_renderer.cpp` to include the shared fixture.
- [ ] B18.T5 Avoid changing assertions, test scenarios, or renderer behavior.
- [ ] B18.T6 Run existing scene renderer tests before and after extraction when
  feasible.
- [ ] B18.T7 Report changed files and any skipped validation.

### Acceptance

Run existing scene renderer tests before and after extraction.

## Batch B19 — MaterialResource Validation and `.ductmaterial` v1

### Purpose

Make CPU material data durable before renderer GPU binding grows. Without this,
normal/MR/emissive texture refs exist in memory but cannot survive file
roundtrip, which would make later asset-to-frame tests misleading.

### Write Scope

- Modify `engine/resource/resource_types/material_resource.h`
- Modify `engine/resource/resource_types/material_resource.cpp`
- Modify `tests/unit/resource/test_material_resource.cpp`
- Modify `tests/unit/resource/test_material_resource_format.cpp`
- Modify `docs/architecture/02-systems/06-resource.md`

### Required Changes

- Add `ValidateMaterial(const MaterialResource&) -> Result<void>`.
- Validate finite factors.
- Validate `metallicFactor` in `[0, 1]`.
- Validate `roughnessFactor` in `[0, 1]`.
- Validate `normalScale` in `[0, 2]`.
- Validate emissive components are finite and non-negative.
- Introduce `.ductmaterial` v1 format that persists:
  - base color factor
  - metallic factor
  - roughness factor
  - normal scale
  - emissive factor
  - albedo texture `AssetId`
  - normal texture `AssetId`
  - metallic-roughness texture `AssetId`
  - emissive texture `AssetId`
- Loader must keep backward compatibility with current v0 files.
- Writer should produce v1 by default.

### Versioning Rule

Do not silently reinterpret v0 as v1. Parse by version and file size. Return
`InvalidData` for unsupported versions or malformed sizes.

### Tests

Cover:

- defaults validate
- invalid metallic rejected
- invalid roughness rejected
- invalid normal scale rejected
- invalid emissive rejected
- v0 file still loads
- v1 file roundtrips all factors and all four texture refs
- unsupported version rejected
- malformed size rejected

### Task Checklist

- [ ] B19.T1 Read `docs/architecture/02-systems/06-resource.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B19.T2 Add `ValidateMaterial(const MaterialResource&) -> Result<void>`.
- [ ] B19.T3 Implement factor validation for finite base color, metallic,
  roughness, normal scale, and emissive.
- [ ] B19.T4 Define `.ductmaterial` v1 binary layout with all factors and four
  texture `AssetId` values.
- [ ] B19.T5 Update `WriteMaterialToBytes()` to emit v1 by default.
- [ ] B19.T6 Update `ResourceTraits<MaterialResource>::LoadFromBytes()` to load
  both current v0 and new v1 formats.
- [ ] B19.T7 Reject unsupported versions and malformed sizes with
  `ErrorCode::InvalidData`.
- [ ] B19.T8 Update resource material tests and format tests covering every case
  listed above.
- [ ] B19.T9 Update `docs/architecture/02-systems/06-resource.md` for the new
  material format state.
- [ ] B19.T10 Run targeted material resource tests.
- [ ] B19.T11 Report changed files and any skipped validation.

## Batch B20 — SceneRenderer Material GPU v1

### Purpose

Make renderer GPU material binding match the richer CPU material contract.

### Write Scope

- Modify `engine/rendering/scene_renderer/gpu_material_cache.h`
- Modify `engine/rendering/scene_renderer/gpu_material_cache.cpp`
- Modify `engine/rendering/scene_renderer/gpu_texture_cache.h`
- Modify `engine/rendering/scene_renderer/gpu_texture_cache.cpp`
- Modify `engine/rendering/scene_renderer/draw_command.h`
- Modify `engine/rendering/scene_renderer/scene_renderer.cpp`
- Modify `engine/application/scene_preview_render_path.cpp`
- Modify `tests/unit/rendering/test_scene_renderer.cpp`
- Modify `docs/architecture/01-core/03c-rendering-scene.md`

### Required Changes

- Add a material UBO struct with explicit layout:
  - `float4 baseColorFactor`
  - `float4 emissiveAndNormalScale`
  - `float4 metallicRoughnessPadding`
- Update material descriptor layout in `SceneRenderPath` from:
  - binding 0 UBO
  - binding 1 albedo sampler
  to:
  - binding 0 UBO
  - binding 1 albedo sampler
  - binding 2 normal sampler
  - binding 3 metallic-roughness sampler
  - binding 4 emissive sampler
- Keep shader compatibility explicit:
  - existing shader may continue reading only binding 1 and the first UBO fields
  - B20 must not claim visual PBR correctness
  - full shader use belongs to a later PBR shader batch
- Extend `GpuMaterialEntry` and `DrawCommand` with PBR factors.
- Extend material cache key to include all selected texture handles.
- Use fallback textures:
  - albedo: white `{255, 255, 255, 255}`
  - normal: flat tangent-space normal `{128, 128, 255, 255}`
  - metallic-roughness: occlusion 1, roughness 1, metallic 0
    `{255, 255, 0, 255}`
  - emissive: black `{0, 0, 0, 255}`
- Optional missing texture refs use fallback.
- Type mismatch, corrupted resource, or GPU/descriptor failures return errors.
- Call `ValidateMaterial()` before GPU upload.

### Important Implementation Note

`GpuTextureCache::GetFallbackEntry()` currently returns one white texture. B20
must either support named fallback entries or create private fallback texture
entries for normal/MR/emissive. Do not reuse white fallback for normal or
emissive because that bakes incorrect future visuals into the cache contract.

### Tests

Cover:

- PBR factors reach `DrawCommand`
- four texture handles participate in material cache key
- missing optional normal/MR/emissive refs use correct fallback entries
- invalid material validation failure propagates
- albedo-only v0 material still renders
- `SceneRenderPath` descriptor layout creation uses five bindings
- existing scene shader modules continue to load and render using the old
  albedo path; B20 must not require shader source or SPIR-V changes

### Task Checklist

- [ ] B20.T1 Confirm B19 is present in the branch because B20 depends on
  `ValidateMaterial()` and `.ductmaterial` v1 behavior.
- [ ] B20.T2 Read `docs/architecture/01-core/03c-rendering-scene.md`,
  `docs/architecture/02-systems/06-resource.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B20.T3 Add an explicit material UBO CPU struct with the layout listed
  above.
- [ ] B20.T4 Extend `GpuMaterialEntry`, `DrawCommand`, and material cache keys
  for PBR factors and all selected texture handles.
- [ ] B20.T5 Extend `GpuTextureCache` fallback handling so albedo, normal,
  metallic-roughness, and emissive use distinct fallback entries.
- [ ] B20.T6 Update `GpuMaterialCache::GetOrUpload()` and descriptor writes for
  five material bindings.
- [ ] B20.T7 Update `SceneRenderer::OnUpdate()` to resolve optional material
  texture refs, use correct fallbacks, call `ValidateMaterial()`, and propagate
  hard errors.
- [ ] B20.T8 Update `SceneRenderPath` descriptor layout to five bindings while
  keeping existing shader/SPIR-V compatibility.
- [ ] B20.T9 Add renderer tests covering every case listed above.
- [ ] B20.T10 Update `docs/architecture/01-core/03c-rendering-scene.md`.
- [ ] B20.T11 Run targeted scene renderer tests and any relevant integration
  smoke that uses existing shaders.
- [ ] B20.T12 Report changed files and any skipped validation.

## Batch B21 — Asset-to-Frame E2E

### Purpose

Add one integration-style unit test that exercises the complete CPU-side path
from mounted manifest to draw command. This lands after B14, B16, B18, B19, and
B20.

### Write Scope

- Create `tests/shared/temp_dir.h` if no shared temp-directory helper exists
- Create `tests/unit/resource/test_asset_to_frame_e2e.cpp`
- Modify `tests/unit/resource/CMakeLists.txt`

### Test Flow

```text
Create unique temp directory under std::filesystem::temp_directory_path()
  -> Mount that directory into VFS at /asset_to_frame
  -> Write .ductmesh/.ducttexture/.ductmaterial files under the temp directory
  -> Build AssetManifest in code
  -> ValidateAssetManifest
  -> MountAssetManifest
  -> BuildLoadPlan
  -> LoadResourceNow in load-plan batch order
  -> Create SceneWorld entity with MeshRenderer ResourceRef values
  -> ComputeWorldTransforms
  -> CameraSystem writes SceneCameraView
  -> RenderCameraSystem writes RenderViewData
  -> SceneRenderer::OnUpdate emits draw commands
  -> Assert mesh/material/camera facts
```

### Rules

- Do not parse JSON in runtime path.
- Reuse a shared test temp-directory helper if one exists by the time B21
  starts. If none exists, create `tests/shared/temp_dir.h` in B21 and use it for
  this test instead of adding another local `CreateTempDir()` / `RemoveTempDir()`
  pair.
- Use a unique temp directory name containing process/thread-safe entropy, and
  remove it at test end with RAII cleanup.
- Mount the temp directory through `duct::io::VFS::Mount()` and reference files
  only through virtual paths rooted at `/asset_to_frame`.
- Do not rely on the current working directory, repo-relative paths, or
  pre-existing checked-in binary fixtures.
- Use mounted manifest data, not hand-registered registry shortcuts.
- Use `BuildLoadPlan` ordering, even though v0 executes synchronously.
- Keep this test CPU/mock-device based; no real GPU/window dependency.

### Task Checklist

- [ ] B21.T1 Confirm B14, B16, B18, B19, and B20 are present in the branch.
- [ ] B21.T2 Read `docs/architecture/02-systems/06-resource.md`,
  `docs/architecture/02-systems/05-scene-world.md`,
  `docs/architecture/01-core/03c-rendering-scene.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B21.T3 Reuse an existing shared temp-directory helper, or create
  `tests/shared/temp_dir.h` with RAII cleanup if no shared helper exists.
- [ ] B21.T4 Use the shared helper to create a unique temp directory under
  `std::filesystem::temp_directory_path()`.
- [ ] B21.T5 Write `.ductmesh`, `.ducttexture`, and `.ductmaterial` files under
  the temp directory.
- [ ] B21.T6 Mount the temp directory into VFS at `/asset_to_frame`.
- [ ] B21.T7 Build an in-code `AssetManifest`, mount it, and build a `LoadPlan`.
- [ ] B21.T8 Load resources in load-plan batch order using `LoadResourceNow`.
- [ ] B21.T9 Create the scene entity, transform data, mesh renderer, camera, and
  viewport data through the real ECS path.
- [ ] B21.T10 Run transform, camera, render-camera, and scene renderer systems.
- [ ] B21.T11 Assert every fact listed below.
- [ ] B21.T12 Register the test in resource CMake and run the targeted E2E test.
- [ ] B21.T13 Report changed files and any skipped validation.

### Assertions

- all mounted assets appear in the load plan
- texture batch precedes material batch
- all resources load with expected type hashes
- scene entity references root mesh and material
- camera view is valid
- one draw command is emitted
- draw command index count and PBR factors match loaded resources

## Batch B22 — SceneRenderPath Sample Wiring

### Purpose

Move the runtime sample path closer to the same asset-to-frame route instead of
keeping programmatic scene setup as a separate island.

### Write Scope

- Modify `engine/application/scene_preview_render_path.cpp`
- Modify `engine/application/scene_preview_render_path.h` if needed
- Modify relevant integration rendering tests
- Update architecture docs if public setup changes

### Required Direction

- Keep generated fallback resources for bootstrap safety.
- Prefer manifest/load-plan based sample setup for real test assets.
- Keep runtime JSON boundary clean. If a dev JSON manifest is used for local
  convenience, it must live outside runtime-linked code.
- Keep the B16 `SceneCameraView` contract and `RenderCameraSystem` conversion
  path; B22 is for sample asset wiring, not old-camera compatibility cleanup.

### Task Checklist

- [ ] B22.T1 Confirm B16 and B20 are present in the branch.
- [ ] B22.T2 Read `docs/architecture/01-core/03c-rendering-scene.md`,
  `docs/architecture/02-systems/06-resource.md`,
  `docs/architecture/02-systems/24-camera.md`,
  `.github/copilot-instructions.md`, and
  `docs/engineering/agent-coding-guidelines.md`.
- [ ] B22.T3 Confirm `SceneRenderPath` already writes `duct::scene::SceneCameraView`
  and `duct::scene::SceneViewport` without depending on `duct_camera`.
- [ ] B22.T4 Replace the B16 bootstrap camera write with explicit sample camera
  ownership for `SceneRenderPath`, so real scene camera data cannot be
  overwritten by bootstrap defaults.
- [ ] B22.T5 Move sample asset setup toward manifest/load-plan flow while
  keeping generated fallback resources for bootstrap safety.
- [ ] B22.T6 Keep JSON/dev manifest helpers outside runtime-linked code.
- [ ] B22.T7 Update integration tests or explicit disabled-test expectations as
  needed.
- [ ] B22.T8 Update architecture docs if public setup changes.
- [ ] B22.T9 Run relevant rendering integration tests or document why they stay
  disabled.
- [ ] B22.T10 Report changed files and any skipped validation.

### Acceptance

Existing rendering integration tests still pass or remain explicitly disabled
only under the existing GPU/window policy.

## Batch B23 — Scale, Regression, and Documentation Gate

### Purpose

Prevent the new plan from leaving hidden performance or maintenance debt.

### Write Scope

- Add targeted benchmark or unit scale tests where appropriate.
- Update:
  - `docs/architecture/00-overview.md`
  - `docs/architecture/AGENTS.md`
  - `docs/architecture/05-infrastructure/module-registry.md`
  - `docs/architecture/02-systems/06-resource.md`
  - `docs/architecture/01-core/03c-rendering-scene.md`
  - `docs/architecture/02-systems/16-post-processing.md`
  - `docs/architecture/02-systems/24-camera.md`

### Required Checks

- Large mounted manifest load-plan build is linear in assets + dependencies.
- No unordered iteration leaks into observable load order.
- No runtime target links `duct_asset_manifest_io`.
- No renderer target includes `engine/camera/**`.
- No postprocess target links ECS/Scene/Resource.
- Manifest dependency scope is explicit: v1 only guarantees manifest topology
  for albedo dependencies. Normal/MR/emissive manifest kinds/usages require a
  separate schema-expansion batch touching importer JSON, manifest validation,
  and manifest tests.
- All new public result-returning APIs are `[[nodiscard]]`.
- All public headers are self-contained.
- Full NMake configure/build/CTest pass.

### Task Checklist

- [ ] B23.T1 Confirm B14 through B22 have landed or are included in the branch.
- [ ] B23.T2 Run static text checks for forbidden links/includes:
  `duct_asset_manifest_io` in runtime targets, `engine/camera/**` in renderer,
  and ECS/Scene/Resource links in postprocess.
- [ ] B23.T3 Add or run a scale test proving load-plan construction is linear
  in assets plus dependencies.
- [ ] B23.T4 Check observable order is independent of unordered container
  iteration.
- [ ] B23.T5 Check all new public result-returning APIs are `[[nodiscard]]`.
- [ ] B23.T6 Check new public headers are self-contained.
- [ ] B23.T7 Update every architecture/module-registry doc listed above.
- [ ] B23.T8 Run static text or test checks proving manifest v1 dependency
  semantics remain albedo-only, or explicitly point to a later manifest schema
  expansion plan.
- [ ] B23.T9 Run full NMake configure, build, and CTest.
- [ ] B23.T10 Summarize residual risks, skipped validation, and exact test
  counts.

### Full Gate

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
```

## Dependency Graph

```text
B14 LoadPlan
  └── B21 E2E

B15 Async Contract
  └── future async implementation batches

B16 Camera
  ├── B21 E2E
  └── B22 SceneRenderPath

B17 Postprocess
  └── future visual postprocess batches

B18 Test Fixture
  ├── B20 Material GPU v1
  └── B21 E2E

B19 MaterialResource v1
  └── B20 Material GPU v1
        └── B21 E2E

B21 E2E
  └── B23 Regression Gate

B22 SceneRenderPath
  └── B23 Regression Gate
```

## Merge Policy

1. Merge B14 early if possible; it unlocks B21.
2. B15, B16, and B17 may merge independently.
3. Merge B18 before B20 if renderer tests are being expanded.
4. Merge B19 before B20.
5. Merge B21 only after B14/B16/B18/B19/B20 are in.
6. B22 can start after B16 and B20 but should merge after B21 proves the path.
7. B23 is last.

## Known Deferred Work

These are intentionally not part of Asset-to-Frame v1, but the plan leaves
stable entry points for them:

- real worker-thread async loading
- render-thread GPU upload scheduling
- `.ductbundle` runtime reader
- cook pipeline v1
- hot reload
- shader PBR visual correctness
- bloom/TAA/DOF/SSAO
- bindless material texture tables
- editor asset browser UI
- full scene/prefab instantiation from manifests

## Confidence Boundary

I do not claim the future engine design can be known with mathematical
certainty. I do claim this final plan has no known factual conflict with the
current repository state, current architecture layering, or current coding
guidelines as of 2026-05-08.

The main long-term risk is not the direction; it is merge discipline. If workers
respect the write scopes and dependency order above, the batches can move in
parallel without creating the kind of hidden API debt that would force async,
cook/bundle, Camera, or Postprocess to be rewritten later.
