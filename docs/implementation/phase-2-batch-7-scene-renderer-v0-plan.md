# Phase 2 Batch 7 -- Scene Renderer v0 Implementation Plan

> Created: 2026-05-04
> Reviewed: 2026-05-04
> Baseline: Phase 2 Batch 6 complete. CTest registers 93 total, 89 enabled by default, 4 disabled GPU/window integration tests.
> Goal: first ECS entity -> uploaded mesh -> indexed draw-call path, using a minimal render camera and one hardcoded material.
> Status: reviewed and hardened for secondary-model execution.

---

## Review Round Table

| Round | Focus | Findings | Revisions Applied |
|-------|-------|----------|-------------------|
| R1 | Architecture direction | Direction is correct only as a v0 bridge: L5 Scene Renderer may depend on Scene/ECS/Resource/RHI/GPU upload, but must not back-propagate rendering concepts into `duct_scene`, `duct_resource`, or `duct_gpu_bridge`. | Scope narrowed to a minimal `duct_scene_renderer` target. Added explicit dependency boundaries, non-goals, stop conditions, and module-registry sync rules. |
| R2 | Current-code API calibration | Draft assumed several long-term architecture APIs as if they were already implemented. Current code has no indexed draw, no push constants, no push-constant ranges in `PipelineLayoutDesc`, no full camera target, and Frame Graph is still ordered-pass v1. | Replaced assumptions with current file/API names: `mesh_upload.h`, `GpuMeshBuffers`, `ResourceRef`, `ResourceRegistry::RegisterLoaded`, `World::ForEachEntityWith`, `float4x4::TryLookAt/TryPerspective`, current app render-path pattern, and assert-style tests. |
| R3 | Technical debt and handoff safety | The riskiest debt was calling `ResolveRef()` from the render loop: it can fall back to `ResourceRegistry::Load()`, which is not a renderer-owned residency contract and current mesh `LoadFromBytes()` is not ready. Other debt: move-only cache insertion, VFS lifetime, mock breakage from new pure virtual methods, duplicated camera transform state, and shader/tooling ambiguity. | Added a FindLoaded-only mesh resolver for v0, required programmatic mesh registration, documented VFS/registry ownership order, kept camera transform in Scene `Transform/LocalToWorld`, forbade `operator[]` cache insertion, required updating all RHI command-list mocks, and made shader/SPIR-V validation explicit. |
| R4 | Boundary enforcement | The proposed `engine/rendering/scene_renderer/**` dependency rules are correct, but the current include-boundary checker does not enforce that directory yet. Current app render paths also live under `engine/application`, so `SceneRenderPath` must either stay strictly app-agnostic or move to an application wrapper if it grows app/platform concerns. | Added a required checker rule, made `SceneRenderPath` an app-agnostic render path with a stop condition for app/platform dependencies, and required `RenderCameraSystem` to follow the existing `ecs::System` pattern. |
| R5 | RHI precision | The indexed-draw and push-constant direction is correct, but Vulkan needs explicit stage flags and 4-byte alignment rules. Hardcoding `VK_INDEX_TYPE_UINT32` is valid only because current `MeshResource` indices are `std::uint32_t`; it must be documented as a v0 limit. | Made `PushConstants` take `ShaderStageMask`, added alignment validation for push constants and index buffer offsets, required pipeline-layout range metadata to be forwarded/stored, and documented the uint32-only index contract. |

---

## 0. Verdict

The plan direction is correct: Batch 7 should connect `MeshRenderer + LocalToWorld` ECS data to `GpuMeshBuffers` and emit indexed draw calls through the RHI.

The important correction is scope discipline. This batch is **not** the full Scene Renderer from `03c-rendering-scene.md`. It is a narrow v0 bridge:

```
Scene MeshRenderer ResourceRef
  -> already-registered MeshResource
  -> gpu_upload::UploadMeshBuffers()
  -> DrawCommandList
  -> RHI SetVertexBuffer + SetIndexBuffer + PushConstants + DrawIndexed
```

If implementation expands into material descriptors, asset cooking, resource residency, serialization, culling, depth, or a full camera module, stop and split that work into a later batch.

---

## 1. Repo Reality Snapshot

### 1.1 Instructions and Docs Read First

Required entry and coding rules:

- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md` (currently no overrides)

Architecture docs that define this batch:

- `docs/architecture/00-overview.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03b-gpu-resource-bridge.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/02-systems/05-scene-world.md`
- `docs/architecture/02-systems/06-resource.md`
- `docs/architecture/02-systems/24-camera.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/05-infrastructure/28-testing.md`

### 1.2 Current APIs to Use

| Area | Current repo fact |
|------|-------------------|
| ECS query | `ecs::World::ForEachEntityWith`, `TryGetComponent`, `HasAllComponents`, `SetSingleton`, `GetSingleton` |
| Scene render data | `scene::MeshRenderer` holds `ResourceRef<MeshResource>` / `ResourceRef<MaterialResource>`; `scene::LocalToWorld` holds `float4x4 matrix` |
| Resource lookup | `ResourceRegistry::RegisterLoaded<T>`, `FindLoaded<T>`, `Get<T>`, `IsValid<T>`; `ResourceRegistry` requires a `VFS&` that must outlive it |
| ResourceRef resolve | Existing `ResolveRef<T>()` may call `Load<T>()`; do not use it from the render loop in v0 |
| Mesh upload | Header is `engine/rendering/gpu_upload/mesh_upload.h`; namespace is `duct::gpu_upload`; functions are `ValidateMeshForUpload`, `UploadMeshBuffers`, `DestroyMeshBuffers` |
| GPU mesh data | `GpuMeshBuffers` is move-constructible, non-copyable, and move-assignment is deleted |
| Static mesh vertex | `StaticMeshVertex` is 48 bytes; position is at byte offset 0 |
| RHI command list | Current methods end at non-indexed `Draw`; this batch must add `SetIndexBuffer`, `DrawIndexed`, and `PushConstants` |
| Pipeline layout | Current `PipelineLayoutDesc` only has descriptor layouts; this batch must add push-constant ranges |
| Push constants | Current backend creates `VkPipelineLayout` with zero push-constant ranges; this batch must add ranges and pass explicit shader-stage flags when recording push constants |
| Index type | Current `MeshResource` uses `std::uint32_t` indices; Scene Renderer v0 may hardcode `VK_INDEX_TYPE_UINT32`, but must not imply generic index-format support |
| Frame Graph | Current graph executes passes in insertion order; no DAG/barrier automation yet |
| Application | Render paths live under `engine/application`; app creates one render path from `config.rendering.mode` |
| Test style | Unit tests are standalone `assert()` executables registered from CMake, not doctest |
| Include boundaries | `tools/check_include_boundaries.py` is authoritative and currently has no `engine/rendering/scene_renderer/**` rule; this batch must add it |

---

## 2. Scope

### In Scope

- Add indexed draw and push-constant support to the RHI public API and Vulkan backend.
- Add `duct_scene_renderer` as a new L5 target.
- Add minimal render-camera data for this v0 path.
- Build a CPU `DrawCommandList` from ECS entities with `MeshRenderer + LocalToWorld`.
- Cache uploaded `GpuMeshBuffers` by `ResourceHandle<MeshResource>`.
- Add `SceneRenderPath` and a `config.rendering.mode = "scene"` branch.
- Bootstrap a tiny programmatic scene so the path can render without asset cooking.
- Add focused unit tests and one default-disabled GPU/window integration test.
- Update include-boundary rules and module/testing docs.

### Out of Scope

- No `MaterialResource` GPU descriptor path; fragment shader outputs a hardcoded color.
- No material/texture bindless tables.
- No `SceneSerializer` or reflection changes.
- No full `duct_camera` target or final camera API.
- No asset import/cook/load format.
- No render-loop disk I/O or `ResourceRegistry::Load()` dependency.
- No depth buffer, depth test, frustum culling, visibility components, LOD, draw sorting, or batching.
- No multi-threaded command recording.
- No VFS-based shader loading beyond existing filesystem SPIR-V pattern.

---

## 3. Target Layout

```
engine/rendering/scene_renderer/
  CMakeLists.txt
  gpu_mesh_cache.h
  gpu_mesh_cache.cpp
  render_camera.h
  render_camera_system.h
  render_camera_system.cpp
  draw_command.h
  loaded_mesh_resolver.h
  scene_renderer.h
  scene_renderer.cpp
  scene_render_path.h
  scene_render_path.cpp
```

Target: `duct_scene_renderer`

Direct v0 dependencies:

```
duct_scene_renderer
  -> duct_core
  -> duct_rhi
  -> duct_frame_graph
  -> duct_gpu_bridge
  -> duct_gpu_upload
  -> duct_ecs
  -> duct_resource
  -> duct_scene
```

Do **not** link `duct_serialization` in this batch. Nothing in v0 needs serialization or reflection.

Layer discipline:

- `engine/rendering/scene_renderer/**` must not include `engine/rendering/vulkan/`, `engine/platform/`, `engine/application/`, or `engine/serialization/`.
- `duct_scene` must not include `engine/rendering/**`.
- `duct_resource` must not include rendering headers.
- `duct_gpu_bridge` must remain independent of Resource and Scene; Resource + GPU Bridge meet only in `duct_gpu_upload` or higher-level renderer code.
- `SceneRenderPath` may live in `engine/rendering/scene_renderer/**` only while it remains app-agnostic: it may take plain inputs such as `RHIDevice&` and `shaderDir`, but it must not parse application config, include `engine/application/**`, include `engine/platform/**`, or own window/platform concerns.
- If `SceneRenderPath` needs application/platform behavior, stop and move that wrapper into `engine/application`; keep `duct_scene_renderer` limited to reusable renderer systems and GPU resource caching.

Note: `tools/check_include_boundaries.py` currently does not enforce any rules for
`engine/rendering/scene_renderer/**`. This batch must extend the checker so these boundaries
cannot silently drift (see Task 12).

---

## 4. RHI Work

### 4.1 `RHICommandList` Additions

File: `engine/rendering/rhi/rhi_command_list.h`

Add:

```cpp
virtual auto SetIndexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> = 0;

virtual auto DrawIndexed(std::uint32_t indexCount,
                         std::uint32_t instanceCount = 1,
                         std::uint32_t firstIndex = 0,
                         std::int32_t vertexOffset = 0,
                         std::uint32_t firstInstance = 0) -> Result<void> = 0;

virtual auto PushConstants(PipelineHandle pipelineLayout,
                           ShaderStageMask stages,
                           std::uint32_t offset,
                           std::span<const std::byte> data) -> Result<void> = 0;
```

`rhi_command_list.h` must include or forward the `ShaderStageMask` definition from
`rhi_descriptor.h`; do not duplicate a separate stage enum for push constants.

Also add small validation helpers in the RHI header so unit tests can validate arguments without a Vulkan device:

- `ValidateDrawIndexedArgs(indexCount, instanceCount)`
- `ValidatePushConstantsArgs(pipelineLayout, stages, offset, data, kMaxPushConstantBytes)`
- `ValidateIndexBufferBinding(buffer, offset)`

Minimum validation:

- index buffer handle must be valid.
- index buffer offset must be aligned for v0 index type (`uint32_t`, 4-byte aligned).
- `indexCount > 0`.
- `instanceCount > 0`.
- push constant data must be non-empty.
- push constant `offset` must be 4-byte aligned.
- push constant `data.size()` must be a multiple of 4.
- `offset + data.size() <= 128`.
- overflow in `offset + data.size()` must be rejected.
- pipeline layout handle must be valid.
- push constant stages must not be `ShaderStageMask::None`.

Vulkan command-list implementation must also check recording state and render-pass state, matching existing command-list style.

### 4.2 Push-Constant Ranges

File: `engine/rendering/rhi/rhi_pipeline.h`

Add:

```cpp
struct PushConstantRange {
    ShaderStageMask stages = ShaderStageMask::None;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

struct PipelineLayoutDesc {
    std::span<const DescriptorLayoutHandle> descriptorLayouts{};
    std::span<const PushConstantRange> pushConstantRanges{};
    const char* debugName = nullptr;
};
```

Add `Validate(const PipelineLayoutDesc&)`:

- each range must have non-empty stages.
- each range size must be `> 0`.
- `offset` and `size` must be multiples of 4.
- `offset + size <= 128`.
- ranges must not overlap.
- empty `pushConstantRanges` remains valid for triangle/textured-quad paths.

`VulkanDevice::CreatePipelineLayout()` must call this validation before backend creation.

### 4.3 Vulkan Backend

Files:

- `engine/rendering/vulkan/vk_command_list.h`
- `engine/rendering/vulkan/vk_command_list.cpp`
- `engine/rendering/vulkan/vk_pipeline.h`
- `engine/rendering/vulkan/vk_pipeline.cpp`
- `engine/rendering/vulkan/vk_device.cpp`

Implementation details:

- `SetIndexBuffer()` calls `vkCmdBindIndexBuffer(..., VK_INDEX_TYPE_UINT32)`.
- `DrawIndexed()` calls `vkCmdDrawIndexed(...)`.
- `PushConstants()` calls `vkCmdPushConstants(...)` with stage flags derived from `ShaderStageMask stages`.
- Convert `ShaderStageMask` to `VkShaderStageFlags`.
- `VulkanPipelineLayout::Create()` must accept a `std::span<const VkPushConstantRange>`.
- `VulkanPipelineLayout` should retain the RHI push-constant range metadata, or equivalent
  compact metadata, so command-list validation can reject a `PushConstants()` call whose
  `stages/offset/size` are not covered by the bound pipeline layout.
- Existing callers pass an empty span and continue to work unchanged.

v0 index-format contract:

- The only supported index type is `std::uint32_t`.
- `SetIndexBuffer()` offset must be 4-byte aligned.
- Do not add `uint16_t`/`uint8_t` index-format support in this batch. If an implementation needs
  configurable index formats, stop and split that into a later RHI/API batch.

Mock impact:

- Any `RHICommandList` test mock must implement the three new pure virtual functions.
- At minimum update `tests/unit/rendering/test_frame_graph.cpp`.
- Search for `class .*CommandList final : public duct::rhi::RHICommandList` before claiming compile success.

---

## 5. Minimal Camera for v0

This batch should not create the final L6 camera system. Add only render-path-local camera data under `duct::scene_renderer`.

File: `engine/rendering/scene_renderer/render_camera.h`

```cpp
struct RenderCamera {
    float fovY = duct::math::kPi / 4.0F;
    float nearPlane = 0.1F;
    float farPlane = 1000.0F;
    bool active = true;
};

struct RenderViewport {
    float aspect = 16.0F / 9.0F;
};

struct RenderViewData {
    duct::math::float4x4 viewMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 projectionMatrix = duct::math::float4x4::Identity();
    duct::math::float4x4 viewProjectionMatrix = duct::math::float4x4::Identity();
    duct::math::float3 cameraPosition{};
};
```

Rules:

- No `DUCT_REFLECT()`.
- No serialization.
- No platform dependency.
- `RenderCameraSystem` must follow the existing ECS system convention:
  `class RenderCameraSystem final : public duct::ecs::System`, with `void OnUpdate() override`.
- Camera position/rotation must come from `scene::Transform` / `scene::LocalToWorld`; do not duplicate transform state in `RenderCamera`.
- This component is explicitly v0 renderer-local lens data. Later `duct_camera` may replace it.

`RenderCameraSystem::OnUpdate()`:

1. Read `RenderViewport` singleton; default to 16:9 if missing.
2. Find the first active entity with `RenderCamera + scene::LocalToWorld`.
3. If no active camera exists, write identity `RenderViewData`.
4. Extract world position from `LocalToWorld::matrix.GetTranslation()`.
5. Extract world rotation from `LocalToWorld::matrix.GetRotation()`.
6. Derive forward/up using the convention `forward = rotation.RotateVector({0, 0, -1})` and `up = rotation.RotateVector({0, 1, 0})`.
7. Use `float4x4::TryLookAt()` and `float4x4::TryPerspective()`, not unchecked `LookAt()` / `Perspective()`.
8. On invalid camera values, log a warning and write identity `RenderViewData`.

---

## 6. Mesh Resolution Contract

Do **not** call `ResolveRef<T>()` from the render loop in v0.

Reason:

- `ResolveRef<T>()` may fall back to `ResourceRegistry::Load<T>()`.
- Current `MeshResource::LoadFromBytes()` is not a stable asset path.
- A renderer should not create hidden strong resource ownership without a residency/release contract.

Add a renderer-local helper:

File: `engine/rendering/scene_renderer/loaded_mesh_resolver.h`

Behavior:

1. If `meshRef` is null, return `InvalidData`.
2. If cached handle is valid in `ResourceRegistry`, return it.
3. Query `AssetRegistry::GetRegisteredTypeHash(assetId)` and require `ResourceTraits<MeshResource>::GetTypeHash()`.
4. Query `AssetRegistry::GetPath(assetId)`.
5. Call `ResourceRegistry::FindLoaded<MeshResource>(path)`.
6. Cache the handle on success.
7. Return error on miss; do not call `Load()`.

This makes v0 deterministic: renderable meshes must be registered up front with `RegisterLoaded()`.

---

## 7. GpuMeshCache

Files:

- `engine/rendering/scene_renderer/gpu_mesh_cache.h`
- `engine/rendering/scene_renderer/gpu_mesh_cache.cpp`

Use:

```cpp
std::unordered_map<
    duct::resource::ResourceHandle<duct::resource::MeshResource>,
    duct::gpu_upload::GpuMeshBuffers,
    duct::resource::ResourceHandle<duct::resource::MeshResource>::Hash>
```

Important implementation constraints:

- `GpuMeshBuffers` is move-constructible but not copyable and not move-assignable.
- Do not use `operator[]` or `insert_or_assign`.
- Use `emplace(handle, std::move(buffers))` and return an iterator/reference.
- On upload failure, leave the cache unchanged.
- `DestroyAll()` must call `gpu_upload::DestroyMeshBuffers(device, buffers)` for every entry and then clear the map.
- Destructor may call `DestroyAll()` only if its borrowed `RHIDevice*` is still valid.
- Copy and move operations should be deleted for v0.

Suggested public API:

```cpp
class GpuMeshCache final {
public:
    GpuMeshCache(duct::rhi::RHIDevice& device, duct::gpu::GPUResourceBridge& bridge);
    ~GpuMeshCache();

    GpuMeshCache(const GpuMeshCache&) = delete;
    auto operator=(const GpuMeshCache&) -> GpuMeshCache& = delete;
    GpuMeshCache(GpuMeshCache&&) = delete;
    auto operator=(GpuMeshCache&&) -> GpuMeshCache& = delete;

    [[nodiscard]] auto GetOrUpload(ResourceHandle<MeshResource> handle,
                                   const MeshResource& mesh)
        -> Result<std::reference_wrapper<const GpuMeshBuffers>>;

    void DestroyAll() noexcept;
    [[nodiscard]] auto GetEntryCount() const noexcept -> std::size_t;
    [[nodiscard]] auto HasEntry(ResourceHandle<MeshResource> handle) const noexcept -> bool;
};
```

Lifetime:

- `SceneRenderPath` owns `GPUResourceBridge` before `GpuMeshCache` or uses `unique_ptr` reset ordering so the cache is destroyed first.
- `SceneRenderPath` must be destroyed before `RHIDevice`.
- `Application::~Application()` already waits idle and resets render paths before resetting RHI; add `scenePath_.reset()` there.

---

## 8. SceneRenderer

Files:

- `engine/rendering/scene_renderer/draw_command.h`
- `engine/rendering/scene_renderer/scene_renderer.h`
- `engine/rendering/scene_renderer/scene_renderer.cpp`

Draw command:

```cpp
struct DrawCommand {
    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    duct::math::float4x4 modelViewProjection = duct::math::float4x4::Identity();
    std::uint32_t materialSlot = 0;
};
```

`SceneRenderer::OnUpdate()`:

1. Clear previous draw commands.
2. Read `RenderViewData` singleton; if missing, return an explicit error or produce zero draw commands with a warning.
3. Iterate `World::ForEachEntityWith<scene::MeshRenderer, scene::LocalToWorld>()`.
4. Use a non-const `MeshRenderer&` because `ResourceRef::cachedHandle` may be updated.
5. Skip `visible == false`.
6. Resolve mesh through the FindLoaded-only helper.
7. Call `ResourceRegistry::Get<MeshResource>(handle)`.
8. Call `GpuMeshCache::GetOrUpload(handle, mesh)`.
9. For each `GpuSubMeshRange`, append a `DrawCommand`.
10. `modelViewProjection = viewProjectionMatrix * localToWorld.matrix`.
11. Warnings are acceptable for skipped entities; do not fail the whole frame for one bad entity.

Edge cases to test:

- null `meshRef`
- missing asset registry entry
- wrong asset type hash
- asset registered but mesh not loaded
- stale cached handle
- invisible entity
- no `LocalToWorld`
- upload failure
- empty submesh list synthesized by upload path

---

## 9. SceneRenderPath

Files:

- `engine/rendering/scene_renderer/scene_render_path.h`
- `engine/rendering/scene_renderer/scene_render_path.cpp`

Owns:

- borrowed `RHIDevice*`
- `std::unique_ptr<GPUResourceBridge>`
- `std::unique_ptr<GpuMeshCache>`
- shader module handles
- pipeline layout handle
- graphics pipeline handle
- `io::VFS`
- `AssetRegistry`
- `ResourceRegistry` (constructed after VFS and destroyed before VFS)
- `ecs::World`
- `scene::SceneWorld`
- `scene::ComputeWorldTransforms`
- `RenderCameraSystem`
- `SceneRenderer`

Use member declaration order to enforce lifetime. If using `unique_ptr`, reset in destructor in this order:

1. wait is handled by `Application` before render path reset
2. renderer systems
3. `GpuMeshCache`
4. pipeline
5. pipeline layout
6. shader modules
7. `GPUResourceBridge`
8. resource registry
9. VFS

`Create()`:

1. Store device.
2. Create `GPUResourceBridge`.
3. Create `GpuMeshCache`.
4. Load SPIR-V from `shaderDir + "/scene_renderer/"`.
5. Create pipeline layout with one 64-byte vertex-stage push-constant range.
6. Create graphics pipeline:
   - topology: triangle list
   - color attachment format from swapchain
   - vertex binding: stride `MeshResource::GetVertexStride()` (48)
   - vertex attribute: location 0, `Float32x3`, offset 0
7. Initialize VFS, asset registry, resource registry, ECS world, scene world, and systems.
8. Bootstrap a tiny programmatic scene:
   - create a stable `AssetId`
   - `AssetRegistry::RegisterAsset(assetId, "generated/scene_renderer_v0_triangle.mesh", MeshResource type hash)`
   - `ResourceRegistry::RegisterLoaded<MeshResource>(same path, triangle mesh)`
   - create a mesh entity with `Transform`, `TransformDirty`, and `MeshRenderer`
   - create a camera entity with `Transform{position = {0, 0, 5}}`, `TransformDirty`, and `RenderCamera`
   - renderer uses the first active entity with `RenderCamera + LocalToWorld`

`BuildFrameGraph(graph)`:

1. Query swapchain size and write `RenderViewport` singleton before camera update.
2. Run `ComputeWorldTransforms::OnUpdate()`.
3. Run `RenderCameraSystem::OnUpdate()`.
4. Run `SceneRenderer::OnUpdate()`.
5. Add one `scene_render` pass.
6. Pass callback:
   - `BeginRendering`
   - `SetPipeline`
   - `SetViewport`
   - `SetScissor`
   - for each draw:
     - `SetVertexBuffer`
     - `SetIndexBuffer`
     - `PushConstants(pipelineLayout, ShaderStageMask::Vertex, 0, std::as_bytes(std::span{&mvp, 1}))`
     - `DrawIndexed(indexCount, 1, firstIndex, vertexOffset, 0)`
   - `EndRendering`

For v0, repeated `SetVertexBuffer`/`SetIndexBuffer` per draw is acceptable.

---

## 10. Shaders

Files:

```
shaders/scene_renderer/
  scene.vert.glsl
  scene.vert.spv
  scene.frag.glsl
  scene.frag.spv
  README.md
```

Vertex shader:

```glsl
#version 450

layout(push_constant) uniform PushConstants {
    mat4 modelViewProjection;
} pc;

layout(location = 0) in vec3 inPosition;

void main() {
    gl_Position = pc.modelViewProjection * vec4(inPosition, 1.0);
}
```

Fragment shader:

```glsl
#version 450

layout(location = 0) out vec4 outColor;

void main() {
    outColor = vec4(0.2, 0.6, 0.9, 1.0);
}
```

Rules:

- SPIR-V files are checked in, matching existing `shaders/triangle/` and `shaders/textured_quad/`.
- README must include exact compilation commands.
- If `glslangValidator` is unavailable during implementation, stop and document the missing tool instead of hand-writing SPIR-V.
- `ShaderModuleDesc` validation must pass the SPIR-V magic check.

---

## 11. Application Integration

Files:

- `engine/application/application_internal.h`
- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`
- `engine/application/CMakeLists.txt`
- `config/engine.toml`

Changes:

- Forward declare `SceneRenderPath`.
- Add `std::unique_ptr<SceneRenderPath> scenePath_`.
- Add `bool useScenePath_ = false`.
- Add a `"scene"` branch beside `"triangle"` and `"textured_quad"`.
- Link `duct_application` to `duct_scene_renderer`.
- In destructor, after `WaitIdle()`, reset `scenePath_` before resetting RHI.
- In game loop, follow the existing frame-graph branch pattern. Avoid duplicating the entire branch if a small local helper can reduce copy/paste without touching unrelated behavior.

Acceptance:

- `triangle`, `textured_quad`, and clear fallback still work.
- `scene` mode creates `SceneRenderPath`.
- Unknown mode still falls back to clear path unless current config behavior says otherwise.

---

## 12. Include Boundary Update

File: `tools/check_include_boundaries.py`

Add:

```python
(
    "engine/rendering/scene_renderer/**",
    [
        r"<vulkan/",
        r'"vulkan/',
        r'"engine/rendering/vulkan/',
        r'"engine/platform/',
        r'"engine/application/',
        r'"engine/serialization/',
    ],
    "engine/rendering/scene_renderer must not include Vulkan, platform, application, or serialization headers",
),
```

Tests:

- Existing `tests/unit/rendering/**` rule already forbids platform/Vulkan and should cover scene-renderer unit tests.
- Add a specific integration-test rule only if the new integration file needs a clearer error message; the existing `tests/integration/**` rule already forbids Vulkan backend implementation headers.

Run:

```powershell
python tools\check_include_boundaries.py --root .
```

---

## 13. Tests

### 13.1 Unit Tests

Files:

- `tests/unit/rendering/test_rhi_indexed_draw.cpp`
- `tests/unit/rendering/test_render_camera_system.cpp`
- `tests/unit/rendering/test_gpu_mesh_cache.cpp`
- `tests/unit/rendering/test_scene_renderer.cpp`
- `tests/unit/rendering/CMakeLists.txt`
- update `tests/unit/rendering/test_frame_graph.cpp` mock command list

Expected new CTest entries:

- `duct_test_rhi_indexed_draw`
- `duct_test_render_camera_system`
- `duct_test_gpu_mesh_cache`
- `duct_test_scene_renderer_unit`

Coverage:

| Test | Required coverage |
|------|-------------------|
| RHI indexed draw | validation helpers for index count, instance count, invalid handles, empty/oversized push constants, overlapping push-constant ranges |
| Render camera | active camera with `LocalToWorld` writes view/projection, missing camera writes identity, active camera without `LocalToWorld` is ignored, invalid FOV/aspect/near/far writes identity and does not crash |
| GPU mesh cache | cache miss uploads, cache hit does not upload again, upload failure leaves cache unchanged, `DestroyAll()` destroys buffers, no move-assignment-dependent insertion |
| Scene renderer | visible mesh emits draw commands, invisible skips, missing `LocalToWorld` skips, stale cached handle re-resolves, wrong asset type skips, not-loaded mesh skips, upload failure skips |

Test style:

- Use standalone `assert()` functions and `int main()`.
- Reuse mock patterns from `test_gpu_mesh_upload.cpp`.
- Unit tests must not include platform, Vulkan, or backend headers.

### 13.2 Integration Test

File:

- `tests/integration/rendering/test_scene_renderer.cpp`
- `tests/integration/rendering/CMakeLists.txt`

CTest:

- `duct_test_scene_renderer_integration`
- labels: `integration;vulkan;gpu;window`
- disabled unless `DUCT_ENABLE_GPU_TESTS` is ON

Coverage:

- create platform window + real RHI device
- create `SceneRenderPath`
- render one frame in scene mode
- no crash and no Vulkan validation failure
- skip and return 0 if GPU/window requirements are unavailable, matching existing integration-test style

### 13.3 CTest Count Prediction

Baseline:

```
93 total
89 enabled by default
4 disabled GPU/window integration
```

Expected after this batch:

```
98 total
93 enabled by default
5 disabled GPU/window integration
```

Update the final count after implementation using `ctest -N`.

---

## 14. Documentation Sync

Files:

- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/05-infrastructure/28-testing.md`
- optional: `docs/architecture/01-core/03c-rendering-scene.md` implementation-status note

Required updates:

- Move `duct_scene_renderer` from planned/current-confusing wording to actual current target once implemented.
- Record v0 direct dependencies separately from full planned Scene Renderer dependencies, similar to the existing Resource v0 split.
- Update CTest counts in testing docs.
- Do not create or reference a non-existent `docs/architecture/03-rendering/` directory.

---

## 15. Task Breakdown

### Task 1 -- RHI API

Files:

- `engine/rendering/rhi/rhi_command_list.h`
- `engine/rendering/rhi/rhi_pipeline.h`
- `tests/unit/rendering/test_rhi_indexed_draw.cpp`
- `tests/unit/rendering/test_rhi_shader_pipeline.cpp`
- `tests/unit/rendering/test_frame_graph.cpp`

Acceptance:

- RHI has indexed draw and push constants.
- Pipeline layout supports validated push-constant ranges.
- `PushConstants()` requires explicit `ShaderStageMask` and validates non-empty stages, 4-byte
  offset/size alignment, overflow, and max range.
- `SetIndexBuffer()` validates 4-byte offset alignment because v0 is uint32-index only.
- Existing RHI pipeline tests still pass.
- All command-list mocks compile.

### Task 2 -- Vulkan Backend

Files:

- `engine/rendering/vulkan/vk_command_list.h`
- `engine/rendering/vulkan/vk_command_list.cpp`
- `engine/rendering/vulkan/vk_pipeline.h`
- `engine/rendering/vulkan/vk_pipeline.cpp`
- `engine/rendering/vulkan/vk_device.cpp`

Acceptance:

- Vulkan calls `vkCmdBindIndexBuffer`, `vkCmdDrawIndexed`, and `vkCmdPushConstants`.
- Pipeline layout creation forwards push-constant ranges.
- Pipeline-layout metadata is available for command-list push-constant validation.
- Backend remains explicitly uint32-index-only for v0.
- Existing triangle/textured-quad paths still use empty push-constant ranges.

### Task 3 -- Scene Renderer Target Skeleton

Files:

- `engine/rendering/scene_renderer/CMakeLists.txt`
- `engine/rendering/CMakeLists.txt`

Acceptance:

- `duct_scene_renderer` builds as a static library.
- Direct dependencies match the v0 list in this plan.
- `SceneRenderPath` remains application-agnostic if it stays under `engine/rendering/scene_renderer/**`.
- Include-boundary checker passes.

### Task 4 -- Render Camera

Files:

- `engine/rendering/scene_renderer/render_camera.h`
- `engine/rendering/scene_renderer/render_camera_system.h`
- `engine/rendering/scene_renderer/render_camera_system.cpp`
- `tests/unit/rendering/test_render_camera_system.cpp`

Acceptance:

- Valid camera writes `RenderViewData`.
- Missing/invalid camera writes identity view data.
- Uses `TryLookAt()` and `TryPerspective()`.
- `RenderCameraSystem` inherits `duct::ecs::System` and follows the existing `OnUpdate()` override pattern.

### Task 5 -- Loaded Mesh Resolver

Files:

- `engine/rendering/scene_renderer/loaded_mesh_resolver.h`
- `tests/unit/rendering/test_scene_renderer.cpp`

Acceptance:

- Resolver uses cached handle -> type check -> path -> `FindLoaded`.
- Resolver never calls `ResourceRegistry::Load`.
- Stale cached handle invalidates and re-resolves.

### Task 6 -- GPU Mesh Cache

Files:

- `engine/rendering/scene_renderer/gpu_mesh_cache.h`
- `engine/rendering/scene_renderer/gpu_mesh_cache.cpp`
- `tests/unit/rendering/test_gpu_mesh_cache.cpp`

Acceptance:

- Cache miss uploads exactly once.
- Cache hit returns existing buffers.
- Upload failure leaves no entry.
- `DestroyAll()` destroys and clears.
- Implementation does not require move assignment for `GpuMeshBuffers`.

### Task 7 -- SceneRenderer

Files:

- `engine/rendering/scene_renderer/draw_command.h`
- `engine/rendering/scene_renderer/scene_renderer.h`
- `engine/rendering/scene_renderer/scene_renderer.cpp`
- `tests/unit/rendering/test_scene_renderer.cpp`

Acceptance:

- Draw commands generated from `MeshRenderer + LocalToWorld`.
- Skips bad entities without failing whole frame.
- MVP computation matches current math convention.
- Material is ignored except `materialSlot` copied from submesh.

### Task 8 -- Shaders

Files:

- `shaders/scene_renderer/scene.vert.glsl`
- `shaders/scene_renderer/scene.vert.spv`
- `shaders/scene_renderer/scene.frag.glsl`
- `shaders/scene_renderer/scene.frag.spv`
- `shaders/scene_renderer/README.md`

Acceptance:

- SPIR-V generated from checked-in GLSL.
- Vertex input uses only location 0 with stride 48 in pipeline state.
- Shader module validation passes.

### Task 9 -- SceneRenderPath

Files:

- `engine/rendering/scene_renderer/scene_render_path.h`
- `engine/rendering/scene_renderer/scene_render_path.cpp`

Acceptance:

- Owns and destroys resources in GPU-safe order.
- Bootstraps a programmatic scene with a registered mesh and active camera.
- Builds one frame-graph pass that records indexed draws.

### Task 10 -- Application Integration

Files:

- `engine/application/application_internal.h`
- `engine/application/application.cpp`
- `engine/application/game_loop.cpp`
- `engine/application/CMakeLists.txt`
- `config/engine.toml`

Acceptance:

- `rendering.mode = "scene"` selects scene render path.
- Existing render modes still work.
- Scene path is destroyed before RHI device.

### Task 11 -- Integration Test

Files:

- `tests/integration/rendering/test_scene_renderer.cpp`
- `tests/integration/rendering/CMakeLists.txt`

Acceptance:

- Registered as disabled GPU/window integration test by default.
- Runs or skips cleanly under GPU-enabled preset.

### Task 12 -- Boundaries and Docs

Files:

- `tools/check_include_boundaries.py`
- `docs/architecture/05-infrastructure/module-registry.md`
- `docs/architecture/05-infrastructure/28-testing.md`
- optional `docs/architecture/01-core/03c-rendering-scene.md`

Acceptance:

- Include checker passes.
- The checker has a dedicated `engine/rendering/scene_renderer/**` rule.
- Module registry reflects actual implemented target/dependencies.
- Testing doc count matches `ctest -N`.

---

## 16. Recommended Execution Order

1. RHI API + tests
2. Vulkan backend
3. `duct_scene_renderer` CMake skeleton
4. Render camera + tests
5. Loaded mesh resolver + scene renderer unit-test scaffolding
6. GPU mesh cache + tests
7. SceneRenderer draw-command generation
8. Shaders
9. SceneRenderPath
10. Application integration
11. Integration test
12. Include-boundary and docs sync
13. Full verification

Do not start application integration before RHI indexed draw and push constants compile.

---

## 17. Verification Commands

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

Optional GPU validation:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg -DDUCT_ENABLE_GPU_TESTS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -L gpu
```

After implementation, also run:

```powershell
.\tools\with_msvc_env.ps1 ctest --preset debug -N
```

Update expected CTest counts from actual output.

---

## 18. Stop Conditions

- If `engine/rendering/scene_renderer/**` needs a Vulkan backend include, stop and add the missing RHI abstraction instead.
- If `SceneRenderPath` needs application config parsing, platform/window APIs, or `engine/application/**`
  includes while it lives under `engine/rendering/scene_renderer/**`, stop and move that wrapper to
  `engine/application` instead of weakening renderer boundaries.
- If `duct_scene` or `duct_resource` needs to include rendering headers, stop.
- If render-loop mesh resolution requires `ResourceRegistry::Load()`, stop and keep v0 to pre-registered meshes.
- If a `GpuMeshBuffers` cache implementation needs move assignment, stop and change insertion strategy.
- If `SceneRenderPath` cannot guarantee `GpuMeshCache` destruction before `RHIDevice`, stop and fix ownership order.
- If `PushConstants()` cannot validate stage coverage and 4-byte alignment through RHI/backend metadata,
  stop before relying on Vulkan validation messages as the only safety net.
- If implementation needs non-uint32 index buffers, stop and split generic index-format support into a
  separate RHI/API task.
- If shader SPIR-V cannot be generated from checked-in GLSL, stop.
- If unit tests require a real GPU for camera/cache/draw-list behavior, stop and add mocks/fakes.
- If material descriptors become necessary for output, stop; v0 uses hardcoded fragment color.
- If implementation touches `SceneSerializer`, reflection macros, asset cook/load format, or full camera module, stop and split the work.

---

## 19. Milestone Checklist

- [ ] RHI command list has `SetIndexBuffer`, `DrawIndexed`, `PushConstants`
- [ ] Push constants use explicit `ShaderStageMask` and validate 4-byte alignment/stage coverage
- [ ] Indexed draw path is explicitly uint32-index-only for v0
- [ ] Push-constant range support added to `PipelineLayoutDesc`
- [ ] RHI validation helper tests added
- [ ] Vulkan backend implements indexed draw and push constants
- [ ] Vulkan pipeline layout forwards/stores push-constant range metadata
- [ ] Existing command-list mocks updated
- [ ] `duct_scene_renderer` target added
- [ ] `tools/check_include_boundaries.py` has a `scene_renderer` rule
- [ ] Render-camera v0 structs and system implemented
- [ ] `RenderCameraSystem` follows the existing `ecs::System` pattern
- [ ] FindLoaded-only mesh resolver implemented
- [ ] `GpuMeshCache` implemented without move assignment
- [ ] `SceneRenderer` produces draw commands from ECS
- [ ] Scene shaders checked in as GLSL + SPIR-V
- [ ] `SceneRenderPath` bootstraps a programmatic scene
- [ ] App supports `rendering.mode = "scene"`
- [ ] Unit tests registered and passing
- [ ] GPU integration test registered and default-disabled
- [ ] Include-boundary checker passes
- [ ] Module registry and testing docs updated
- [ ] `ctest -N` count reconciled
