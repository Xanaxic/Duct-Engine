# Phase 2 Batch 10 — Scene Textured Material v0 Plan

> Created: 2026-05-05
> Baseline: Batch 9B (Mesh E2E) merged to `main`.
> Goal: SceneRenderer consumes `MeshRenderer::materialRef`, binds `baseColor + albedo texture` to the draw pass, and the fragment shader outputs sampled color instead of hardcoded blue.

---

## 0. Problem

Batch 9B proved the mesh pipeline end-to-end:

```
.gltf/.glb → Assimp → .ductmesh → VFS → Load<MeshResource>() → GPU upload → SceneRenderer → DrawCommand[]
```

But `SceneRenderer` completely ignores `MeshRenderer::materialRef`. Every draw command uses the same hardcoded blue fragment color. `MaterialResource` and `TextureResource` exist at the CPU level (v0 material factors/texture refs and pixel data), but nothing connects them to the GPU.

The RHI layer already has `TextureHandle`, `SamplerHandle`, `DescriptorSetHandle`, `CombinedImageSampler`, `UpdateDescriptorSet`, `CopyBufferToTexture`. The GPU Bridge already has `UploadTexture2D()`. The infrastructure exists — it's just not wired.

Batch 10 wires it for the simplest textured material path: opaque baseColor + albedo texture.

---

## 1. Current Repo Facts

| Area | Current reality |
|------|-----------------|
| **MaterialResource** | v0 PBR subset present: `albedoFactor_`, `metallicFactor_`, `roughnessFactor_`, `normalScale_`, `emissiveFactor_`, `textureSlots_` (albedo/normal/metallicRoughness/emissive). It does **not** store importer-only `alphaMode`, `alphaCutoff`, or `doubleSided`. `LoadFromBytes` is a stub. |
| **TextureResource** | `width_`, `height_`, `format_` (UNorm/SRGB), `pixels_`. `LoadFromBytes` is a stub. |
| **RHI handles** | `TextureHandle`, `SamplerHandle`, `DescriptorSetHandle`, `DescriptorLayoutHandle` all exist |
| **RHI descriptors** | `DescriptorType::CombinedImageSampler`, `DescriptorImageInfo`, `DescriptorWrite` all defined |
| **RHI command list** | `RHICommandList::BindDescriptorSet(uint32_t, PipelineHandle, DescriptorSetHandle)` exists and Vulkan backend calls `vkCmdBindDescriptorSets` |
| **RHI device** | `CreateTexture`, `CreateSampler`, `CreateDescriptorLayout`, `AllocateDescriptorSet`, `UpdateDescriptorSet`, `CopyBufferToTexture` all implemented in Vulkan backend |
| **GPU Bridge** | `GPUResourceBridge::UploadTexture2D()` is fully implemented (staging buffer → `CopyBufferToTexture`, RGBA8, single mip/layer) |
| **Pipeline** | Vertex layout: only `position` (location=0, Float32x3). Pipeline layout: push constants only (MVP, 64 bytes, vertex stage). No descriptor set layouts. |
| **Shaders** | `scene.vert`: reads only `inPosition`, outputs `gl_Position = MVP * pos`. `scene.frag`: hardcoded `vec4(0.2, 0.6, 0.9, 1.0)`. |
| **DrawCommand** | Has `materialSlot` field. No material/descriptor data. |
| **SceneRenderer** | `OnUpdate()` reads `meshRef` only; `materialRef` is never accessed. |
| **StaticMeshVertex** | 48 bytes: `position` (offset 0), `normal` (12), `texCoord0` (24), `tangent` (32) |
| **Shader workflow** | `.glsl` + `.spv` both committed; `glslangValidator` manual compile; README documents command |

---

## 2. Architecture Decisions

### 2.1 Descriptor Set ABI — Final Form from the Start

| Set | Stage | Binding 0 | Binding 1 | Purpose |
|-----|-------|-----------|-----------|---------|
| 0 | Vertex \| Fragment | `FrameUniforms { mat4 viewProjection; }` | — | Per-frame camera data |
| 1 | Fragment | `MaterialUniforms { vec4 baseColorFactor; }` | `sampler2D albedoTexture` | Per-material data |
| — | Vertex | push constant: `model` (mat4, 64 bytes) | — | Per-draw transform |

Rationale:
- Splitting frame UBO (set=0) from material (set=1) means adding lighting UBO (set=0 binding=1), shadow maps, or additional material textures later doesn't change the ABI.
- `model` matrix stays push constant because it changes per-draw; `viewProjection` is per-frame and more naturally belongs in a UBO.
- Set=0 available to both vertex and fragment stages lets future frame-level data (light params, time, camera position) be accessed from either shader stage without ABI break.

### 2.2 Shader Compilation — No CMake Integration

Continue the existing pattern:
- `.glsl` source and `.spv` binary both committed to `shaders/scene_renderer/`
- Manual regeneration via `glslangValidator -V <src>.glsl -o <dst>.spv`
- `README.md` documents the exact command
- No new vcpkg dependency, no CMake `add_custom_command` for shaders

### 2.3 GpuTextureCache and GpuMaterialCache — Internal to Scene Renderer

Both caches live inside `engine/rendering/scene_renderer/`, alongside `GpuMeshCache`. No new CMake library targets. No new include-boundary rules.

`GpuMaterialCache` must key cached descriptors by **material handle + selected albedo texture handle**. A missing or null albedo texture uses a null texture handle in the key, meaning "fallback texture". This avoids a stale descriptor bug where a material first rendered with fallback would keep using fallback after the referenced texture is later registered.

### 2.4 ResourceRef Resolution Helper — Generic, Not Mesh-Specific

`loaded_mesh_resolver.h` currently contains a generic template named `FindLoadedMeshResource<T>()`. Batch 10 must either rename it to `FindLoadedResourceRef<T>()` or add that generic helper and keep a mesh wrapper for compatibility. Material and texture resolution must not emit mesh-specific error text such as `"Mesh ref is null"`.

### 2.5 Material/Texture Resources — Programmatic Construction Only

Batch 10 does NOT define `.ducttexture` or `.ductmaterial` file formats. Resources are constructed programmatically and registered via `ResourceRegistry::RegisterLoaded<T>()`. This is the same pattern 9B and the current `SceneRenderPath::Create()` bootstrap code already use.

### 2.6 Opaque-Only Material Path

No alpha blending, alpha cutoff, or double-sided culling. All materials are assumed opaque. `alphaMode`/`alphaCutoff`/`doubleSided` fields are NOT added to `MaterialResource` in this batch.

### 2.7 Agent Coding Guidelines

Implementation must follow `docs/engineering/agent-coding-guidelines.md`:
- Keep the batch scoped to the minimum files listed below; no opportunistic renderer/resource modernization.
- Public/internal headers added in this batch must be self-contained.
- All GPU allocation/upload/descriptor-update failures return `Result<T>::Err(...)`; fallback is only for missing optional material/texture resources.
- GPU byte uploads use `std::as_bytes(std::span{...})`, not hand-rolled pointer casts.
- Any public API, module dependency, test registration, or shader workflow change must be reflected in the architecture/testing docs listed in this plan.

---

## 3. Scope

### In Scope

| # | Item | Description |
|---|------|-------------|
| 1 | Shader rewrite | `scene.vert`: 4 vertex attributes (position/normal/texCoord0/tangent), output `vUV`, compute `gl_Position = viewProjection * model * vec4(position,1)`. `scene.frag`: sample `albedoTexture` at `vUV`, multiply by `baseColorFactor`, output. |
| 2 | Pipeline vertex layout | 4 attributes matching `StaticMeshVertex`: position (loc=0, Float32x3, offset 0), normal (loc=1, Float32x3, offset 12), texCoord0 (loc=2, Float32x2, offset 24), tangent (loc=3, Float32x4, offset 32) |
| 3 | Pipeline layout | set=0 (1 UBO, Vertex\|Fragment), set=1 (1 UBO + 1 CombinedImageSampler, Fragment), push constant range (model mat4, 64 bytes, Vertex) |
| 4 | Frame UBO | `FrameUniforms { mat4 viewProjection; }` — created once, updated per-frame with current `RenderViewData::viewProjectionMatrix` |
| 5 | GpuTextureCache | `TextureResource → (TextureHandle + SamplerHandle)`. Keyed by `ResourceHandle<TextureResource>`. Default sampler: Linear + Repeat. Format mapping: `R8G8B8A8_UNorm → Format::R8G8B8A8_UNorm`, `R8G8B8A8_SRGB → Format::R8G8B8A8_SRGB`. |
| 6 | GpuMaterialCache | `(MaterialResource handle + selected albedo TextureResource handle/fallback) → (UBO + DescriptorSet)`. UBO contains `baseColorFactor` (16 bytes). Descriptor set uses the set=1 descriptor layout created by `SceneRenderPath`; binding 0 = material UBO, binding 1 = albedo texture's `(TextureHandle, SamplerHandle)` via GpuTextureCache. |
| 7 | SceneRenderer material consumption | `OnUpdate()` reads `materialRef`, resolves `MaterialResource` via `FindLoaded` (no fallback to `Load`), resolves `TextureResource` for `albedoMap` via `FindLoaded`, caches material GPU data by material+texture key, populates `DrawCommand` with material descriptor set handle. |
| 8 | DrawCommand extension | Add `DescriptorSetHandle materialDescriptorSet` field and `float4 baseColorFactor` field. `materialDescriptorSet` is the binding used by the draw; `baseColorFactor` is a CPU-side mirror for tests/debugging. |
| 9 | Fallback material/texture | Null `materialRef` → white default material + white 1x1 texture. Resolved material with null/missing albedo texture → preserve that material's `baseColorFactor` and bind the white 1x1 fallback texture. Created lazily by the caches and shared across all fallback draws where the key matches. |
| 10 | Frame graph draw binding | `BuildFrameGraph()` binds set=0 (frame UBO + descriptor set) once per frame, set=1 (material descriptor set from DrawCommand) per draw, pushes `model` matrix per draw. |
| 11 | Tests | Unit tests for GpuTextureCache/GpuMaterialCache with mock `RHIDevice` + real `GPUResourceBridge` (no live GPU required). GPU integration test: programmatic TextureResource + MaterialResource → register → SceneRenderer → verify draw commands carry material descriptor set. |
| 12 | Docs | Update `shaders/scene_renderer/README.md`, `docs/architecture/01-core/03c-rendering-scene.md`, `docs/architecture/05-infrastructure/module-registry.md`, and `docs/architecture/05-infrastructure/28-testing.md` |

### Out of Scope

- `.ducttexture` / `.ductmaterial` file formats → Batch 10B
- Importer material metadata → runtime asset conversion → Batch 10C
- normal/metallic/roughness/emissive texture binding
- `alphaMode` / `alphaCutoff` / `doubleSided` on MaterialResource
- Blending or culling state changes (all draws use same opaque pipeline state)
- CMake shader compilation
- Full PBR lighting / IBL / shadow maps
- Bindless descriptors
- Multi-material draw sorting / state sorting
- New CMake library targets

---

## 4. Runtime Object Design

### 4.1 GpuTextureCache

```cpp
// engine/rendering/scene_renderer/gpu_texture_cache.h

namespace duct::scene_renderer {

struct GpuTextureEntry {
    rhi::TextureHandle texture{};
    rhi::SamplerHandle sampler{};
    resource::ResourceHandle<resource::TextureResource> resourceHandle{}; // null for fallback
};

class GpuTextureCache {
public:
    GpuTextureCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge);
    ~GpuTextureCache();

    GpuTextureCache(const GpuTextureCache&) = delete;
    auto operator=(const GpuTextureCache&) -> GpuTextureCache& = delete;
    GpuTextureCache(GpuTextureCache&&) = delete;
    auto operator=(GpuTextureCache&&) -> GpuTextureCache& = delete;

    // Upload texture if not cached. Returns cached entry on hit.
    auto GetOrUpload(resource::ResourceHandle<resource::TextureResource> handle,
                     const resource::TextureResource& texture)
        -> Result<std::reference_wrapper<const GpuTextureEntry>>;

    // Lazily creates a shared 1x1 RGBA8 white texture and sampler.
    auto GetFallbackEntry() -> Result<std::reference_wrapper<const GpuTextureEntry>>;

    void DestroyAll() noexcept;

private:
    // Keyed by ResourceHandle<TextureResource>, using the same hash pattern as GpuMeshCache:
    //
    // using KeyType = resource::ResourceHandle<resource::TextureResource>;
    // struct KeyHash { std::size_t operator()(const KeyType& k) const noexcept { return typename KeyType::Hash{}(k); } };
    // std::unordered_map<KeyType, GpuTextureEntry, KeyHash> cache_;
    //
    // Also stores a lazy fallback entry (not keyed by ResourceHandle).
};
```

Key behavior:
- Default sampler: min/mag/mip = `FilterMode::Linear`, address U/V/W = `AddressMode::Repeat`, maxAnisotropy=1
- Texture format mapping: `R8G8B8A8_UNorm → R8G8B8A8_UNorm`, `R8G8B8A8_SRGB → R8G8B8A8_SRGB`
- Texture desc usage must include `TextureUsage::Sampled | TextureUsage::TransferDst`
- Uploads via `GPUResourceBridge::UploadTexture2D()` (staging buffer → `CopyBufferToTexture`)
- Non-copyable, non-movable (mirror `GpuMeshCache` style)

### 4.2 GpuMaterialCache

```cpp
// engine/rendering/scene_renderer/gpu_material_cache.h

namespace duct::scene_renderer {

struct GpuMaterialEntry {
    rhi::BufferHandle materialUBO{};         // 16 bytes: vec4 baseColorFactor
    rhi::DescriptorSetHandle descriptorSet{}; // set=1: binding 0 = UBO, binding 1 = texture+sampler
    duct::math::float4 baseColorFactor{1, 1, 1, 1};
};

class GpuMaterialCache {
public:
    GpuMaterialCache(rhi::RHIDevice& device,
                     gpu::GPUResourceBridge& bridge,
                     rhi::DescriptorLayoutHandle materialDescriptorLayout);
    ~GpuMaterialCache();

    GpuMaterialCache(const GpuMaterialCache&) = delete;
    auto operator=(const GpuMaterialCache&) -> GpuMaterialCache& = delete;
    GpuMaterialCache(GpuMaterialCache&&) = delete;
    auto operator=(GpuMaterialCache&&) -> GpuMaterialCache& = delete;

    // Create GPU material data if not cached. Returns cached entry on hit.
    // Caller supplies the chosen albedo texture entry (uploaded or fallback).
    // Cache key is material handle + albedoTexture.resourceHandle.
    auto GetOrUpload(resource::ResourceHandle<resource::MaterialResource> handle,
                     const resource::MaterialResource& material,
                     const GpuTextureEntry& albedoTexture)
        -> Result<std::reference_wrapper<const GpuMaterialEntry>>;

    // Fallback: white material + white texture, used when materialRef is null
    // or material/texture resolution fails.
    auto GetFallbackEntry(const GpuTextureEntry& fallbackTexture)
        -> Result<std::reference_wrapper<const GpuMaterialEntry>>;

    void DestroyAll() noexcept;

private:
    // Keyed by material handle + selected albedo texture handle, using the same hash pattern
    // as GpuMeshCache for each ResourceHandle member.
    // Lazy-initialized fallback entry
};
```

Key behavior:
- `GetOrUpload()`: creates material UBO + descriptor set using `baseColorFactor` and the provided `albedoTexture` handles
- UBO upload uses `bridge.UploadBuffer({.dst = materialUBO, .dstOffset = 0, .data = bytes})` with `bytes = std::as_bytes(std::span{&baseColorFactor, 1})`
- Material UBO layout: `layout(std140, set=1, binding=0) uniform MaterialUniforms { vec4 baseColorFactor; }`
- Material UBO buffer desc must use `BufferUsage::Uniform` and `MemoryUsage::CpuToGpu`. Do not leave the default `GpuOnly` memory usage unless the desc also includes `TransferDst` and tests prove the staging-copy path; v0 should use `CpuToGpu` like the frame UBO.
- Descriptor update must not bind a non-uniform buffer to binding 0
- Descriptor set: binding 0 = material UBO, binding 1 = albedo `(TextureHandle + SamplerHandle)`
- Descriptor set allocation uses the set=1 `DescriptorLayoutHandle` passed by `SceneRenderPath`; `GpuMaterialCache` must not create its own incompatible material layout.
- Destruction order must be: GpuMaterialCache → GpuTextureCache → (bridge/device). Descriptor sets reference textures; textures must outlive descriptor sets that reference them. `GpuMaterialCache::DestroyAll()` must call `FreeDescriptorSet()` for every descriptor set and destroy every material UBO.
- Cache key is `{ResourceHandle<MaterialResource> material, ResourceHandle<TextureResource> albedoTexture}`. `albedoTexture` is null for the fallback white texture. This keeps repeated frames stable while allowing a material that initially used fallback because its texture was not registered to get a new descriptor once the texture becomes registered.
- Batch 10 still assumes material contents are not mutated after registration. If material hot-reload or changing albedo refs at runtime becomes required, stop and add explicit invalidation/versioning.
- Non-copyable, non-movable (mirror `GpuMeshCache` style)

### 4.3 DrawCommand Extension

```cpp
struct DrawCommand {
    rhi::BufferHandle vertexBuffer{};
    rhi::BufferHandle indexBuffer{};
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    math::float4x4 model = math::float4x4::Identity();   // was: modelViewProjection
    std::uint32_t materialSlot = 0;
    rhi::DescriptorSetHandle materialDescriptorSet{};     // NEW: set=1 per-material descriptor
    math::float4 baseColorFactor{1,1,1,1};                // NEW: CPU-side mirror for tests/debug
};
```

`model` replaces `modelViewProjection` because `viewProjection` now comes from frame UBO. The old field is renamed; callers update accordingly.

### 4.4 Destroy Order in SceneRenderPath::DestroyImpl

```
1. sceneRenderer.reset()     // releases DrawCommand references to descriptor sets
2. cameraSystem.reset()
3. materialCache.reset()     // destroys descriptor sets (references textures)
4. meshCache.reset()
5. textureCache.reset()      // destroys textures AFTER descriptor sets
6. device.FreeDescriptorSet(frameDescriptorSet)
7. frameUBO destroy
8. pipeline destroy
9. descriptor layouts destroy (set=0 layout, set=1 layout)
10. shaders destroy
11. bridge reset
```

---

## 5. Shader Design

### 5.1 Vertex Shader (`scene.vert.glsl`)

```glsl
#version 450

// Frame uniform buffer (set=0, binding=0)
layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 viewProjection;
} frame;

// Per-draw push constant
layout(push_constant) uniform ModelPushConstant {
    mat4 model;
} pc;

// Vertex attributes (matching StaticMeshVertex layout)
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord0;
layout(location = 3) in vec4 inTangent;

layout(location = 0) out vec2 vUV;

void main() {
    vUV = inTexCoord0;
    gl_Position = frame.viewProjection * pc.model * vec4(inPosition, 1.0);
}
```

### 5.2 Fragment Shader (`scene.frag.glsl`)

```glsl
#version 450

// Material uniform buffer (set=1, binding=0)
layout(set = 1, binding = 0) uniform MaterialUniforms {
    vec4 baseColorFactor;
} material;

// Albedo texture sampler (set=1, binding=1)
layout(set = 1, binding = 1) uniform sampler2D albedoTexture;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main() {
    vec4 texColor = texture(albedoTexture, vUV);
    outColor = texColor * material.baseColorFactor;
}
```

### 5.3 Regeneration Command

```powershell
cd shaders/scene_renderer
glslangValidator -V scene.vert.glsl -o scene.vert.spv
glslangValidator -V scene.frag.glsl -o scene.frag.spv
```

---

## 6. Pipeline Construction

### 6.1 Descriptor Layouts

```
Set 0 layout:
  binding 0: UniformBuffer, Vertex | Fragment stages

Set 1 layout:
  binding 0: UniformBuffer, Fragment stage
  binding 1: CombinedImageSampler, Fragment stage
```

Created once in `SceneRenderPath::Create()`, stored in `Impl`.

### 6.2 Pipeline Layout

```
descriptorLayouts: [set0Layout, set1Layout]
pushConstantRanges: [{stages: Vertex, offset: 0, size: 64}]  // model mat4
```

### 6.3 Vertex Buffer Layout

```
binding 0, stride 48:
  location 0: Float32x3, offset 0   (position)
  location 1: Float32x3, offset 12  (normal)
  location 2: Float32x2, offset 24  (texCoord0)
  location 3: Float32x4, offset 32  (tangent)
```

### 6.4 Frame UBO Lifecycle

- Created once (use real RHI names):

```cpp
duct::rhi::BufferDesc desc{
    .size = sizeof(FrameUniforms),
    .usage = duct::rhi::BufferUsage::Uniform,
    .memoryUsage = duct::rhi::MemoryUsage::CpuToGpu,
    .debugName = "scene_renderer_frame_ubo",
};
auto frameUboResult = device.CreateBuffer(desc);
```

- Frame descriptor set (set=0): allocated once from set=0 descriptor layout, updated once with `UpdateDescriptorSet`
- Per frame (in `BuildFrameGraph`): upload `FrameUniforms` with `GPUResourceBridge::UploadBuffer()`:

```cpp
auto bytes = std::as_bytes(std::span{&frameUniforms, 1});
auto upload = bridge.UploadBuffer({.dst = frameUbo, .dstOffset = 0, .data = bytes});
```

Do not hand-roll `reinterpret_cast` byte spans.

---

## 7. SceneRenderer Changes

### 7.1 Constructor — New Dependencies

```cpp
SceneRenderer(ecs::World& world,
              resource::ResourceRegistry& resourceRegistry,
              const resource::AssetRegistry& assetRegistry,
              GpuMeshCache& meshCache,
              GpuTextureCache& textureCache,        // NEW
              GpuMaterialCache& materialCache);    // NEW
```

SceneRenderer resolves material + albedo texture resources (FindLoaded only) and uses the two caches to produce GPU handles:
- GpuTextureCache owns the fallback white texture entry and caches uploaded textures.
- GpuMaterialCache owns per-material UBO + set=1 descriptor sets.

### 7.2 OnUpdate — Material Resolution

After resolving mesh (existing logic), add material resolution:

```
Before iterating entities:
  0. Ensure fallback GPU entries are available once per OnUpdate():
     - fallbackTextureEntry = textureCache.GetFallbackEntry()
     - fallbackMaterialEntry = materialCache.GetFallbackEntry(fallbackTextureEntry)
     - If either call returns Err: return Err (do not silently skip rendering)

For each entity with MeshRenderer + LocalToWorld:
  1. Resolve mesh (existing) → meshHandle, GpuMeshBuffers
  2. NEW: Resolve material:
     a. If meshRenderer.materialRef is not null:
        - FindLoadedResourceRef<MaterialResource>(materialRef, assetRegistry, resourceRegistry)
        - If resolved: get MaterialResource from ResourceRegistry
        - If the error is `ResourceNotFound` or `ResourceNotLoaded`: warn and use fallback material (see below)
        - If the error is `ResourceTypeMismatch`, `InvalidData`, `InvalidPath`, or asset registry failure: return `Err`
     b. If meshRenderer.materialRef is null:
        - use fallback material (see below)
  3. NEW: Resolve albedo texture (for the resolved material):
     - If material.GetAlbedoMap() is null: use fallbackTextureEntry
     - Else FindLoadedResourceRef<TextureResource>(albedoRef, assetRegistry, resourceRegistry)
       - If resolved: get TextureResource from ResourceRegistry → textureCache.GetOrUpload(textureHandle, texture)
         - If GetOrUpload returns Err: return Err (do not substitute fallback)
       - If the error is `ResourceNotFound` or `ResourceNotLoaded`: warn and use fallbackTextureEntry
       - If the error is `ResourceTypeMismatch`, `InvalidData`, `InvalidPath`, or asset registry failure: return `Err`
  4. NEW: Build/resolve GPU material entry:
     - If material resolved: materialCache.GetOrUpload(materialHandle, material, albedoEntry)
       - If GetOrUpload returns Err: return Err (do not substitute fallback)
     - Else: use fallbackMaterialEntry
  5. Generate DrawCommand per submesh:
     - model matrix (was MVP)
     - materialDescriptorSet = materialEntry.descriptorSet
     - baseColorFactor = materialEntry.baseColorFactor
     - materialSlot = subMesh.materialSlot
```

### 7.3 Material Resolution Helper

Generalize the existing template in `loaded_mesh_resolver.h` to `FindLoadedResourceRef<T>()` and use it for:
- `T = MaterialResource` (MeshRenderer::materialRef)
- `T = TextureResource` (MaterialResource::GetAlbedoMap)

Do not fall back to `Load()` — only find already-registered resources.

Resolution error policy:
- `ResourceNotFound` / `ResourceNotLoaded` for optional material or albedo texture: warn and use fallback.
- `ResourceTypeMismatch`, `InvalidData`, `InvalidPath`, or missing `AssetRegistry` type/path for a non-null ref: return `Err(...)`. These indicate bad authoring/registry data and must not be hidden by fallback.

---

## 8. Fallback Policy

### 8.1 White Fallback Texture

Created lazily by `GpuTextureCache::GetFallbackEntry()` on first use:

```cpp
// 1x1 RGBA8 white pixel
std::vector<std::byte> whitePixel(4);
whitePixel[0] = static_cast<std::byte>(255); // R
whitePixel[1] = static_cast<std::byte>(255); // G
whitePixel[2] = static_cast<std::byte>(255); // B
whitePixel[3] = static_cast<std::byte>(255); // A
TextureResource fallbackTex(1, 1, TextureFormat::R8G8B8A8_UNorm, std::move(whitePixel));
```

### 8.2 Fallback Material

Created lazily by `GpuMaterialCache`:
- `baseColorFactor = {1, 1, 1, 1}` (white)
- descriptor set binding 0 → fallback material UBO
- descriptor set binding 1 → caller-provided fallback texture entry (from `GpuTextureCache::GetFallbackEntry()`)

### 8.3 When Fallback Is Used

- `MeshRenderer::materialRef` is null (default-constructed component): use fallback material + fallback texture
- `MaterialResource` not found in `ResourceRegistry` (not registered): use fallback material + fallback texture
- `albedoMap` is null (material has no albedo texture): preserve material `baseColorFactor`, bind fallback texture
- `TextureResource` for albedoMap not found in `ResourceRegistry`: preserve material `baseColorFactor`, bind fallback texture

In all cases, draw still proceeds with fallback — no entity is silently skipped due to missing material.

Fallback does not cover corrupted references. A non-null material or texture ref with the wrong registered type, invalid asset path, or inconsistent `AssetRegistry` entry must surface as an error.

Fallback cache entries are GPU-only implementation details. They do not need `AssetRegistry` entries and are not visible through `ResourceRegistry::FindLoaded()`.

Fallback is only for missing optional material/texture resources. It must not hide GPU or descriptor failures:

- `GpuTextureCache::GetOrUpload()` upload failures return `Err(...)`; do not substitute fallback texture.
- `GpuMaterialCache::GetOrUpload()` UBO allocation, descriptor allocation, or descriptor update failures return `Err(...)`; do not substitute fallback material.
- `SceneRenderer::OnUpdate()` must surface cache/upload/descriptor failures as `Result<void>::Err(...)` after logging the failing entity/resource context. Missing `materialRef`, missing registered material, or missing albedo texture may log a warning and use fallback.

---

## 9. Frame Graph Draw Loop Changes

In `SceneRenderPath::BuildFrameGraph()`, the draw loop changes from:

```
// OLD: push MVP, no descriptors
for (draw : drawCommands) {
    SetVertexBuffer(draw.vertexBuffer)
    SetIndexBuffer(draw.indexBuffer)
    PushConstants(layout, Vertex, 0, draw.modelViewProjection)
    DrawIndexed(...)
}
```

To:

```
// NEW: bind set=0 once, bind set=1 per material, push model
BindDescriptorSet(0, pipelineLayout, frameDescriptorSet)   // once per frame
for (draw : drawCommands) {
    SetVertexBuffer(draw.vertexBuffer)
    SetIndexBuffer(draw.indexBuffer)
    BindDescriptorSet(1, pipelineLayout, draw.materialDescriptorSet)  // per draw
    PushConstants(layout, Vertex, 0, draw.model)
    DrawIndexed(...)
}
```

Note: `BindDescriptorSet` already exists on `RHICommandList` with the signature `BindDescriptorSet(uint32_t setIndex, PipelineHandle pipelineLayout, DescriptorSetHandle set)` and is implemented by the Vulkan backend. Batch 10 only needs to consume it from `SceneRenderPath`.

---

## 10. File Changes

### New Files

| File | Purpose |
|------|---------|
| `engine/rendering/scene_renderer/gpu_texture_cache.h` | GpuTextureCache declaration |
| `engine/rendering/scene_renderer/gpu_texture_cache.cpp` | GpuTextureCache implementation |
| `engine/rendering/scene_renderer/gpu_material_cache.h` | GpuMaterialCache declaration |
| `engine/rendering/scene_renderer/gpu_material_cache.cpp` | GpuMaterialCache implementation |
| `tests/unit/rendering/test_gpu_texture_cache.cpp` | Mock-RHI unit coverage for texture cache and fallback texture |
| `tests/unit/rendering/test_gpu_material_cache.cpp` | Mock-RHI unit coverage for material cache, fallback material, and descriptor set construction |
| `tests/integration/rendering/test_textured_material_draw.cpp` | GPU/window integration for programmatic textured material draw path |

### Modified Files

| File | Change |
|------|--------|
| `engine/rendering/scene_renderer/loaded_mesh_resolver.h` | Generalize helper naming/error text to `FindLoadedResourceRef<T>()`; keep wrapper only if needed for existing mesh call sites |
| `engine/rendering/scene_renderer/scene_renderer.h` | Add `GpuTextureCache` + `GpuMaterialCache` dependencies; new constructor signature |
| `engine/rendering/scene_renderer/scene_renderer.cpp` | `OnUpdate()` resolves materialRef, populates material descriptor in DrawCommand |
| `engine/rendering/scene_renderer/scene_render_path.h` | Impl adds GpuTextureCache, GpuMaterialCache, frame UBO, descriptor layouts/sets |
| `engine/rendering/scene_renderer/scene_render_path.cpp` | `Create()` builds new pipeline/descriptors; `BuildFrameGraph()` binds descriptors; `DestroyImpl()` follows destroy order |
| `engine/rendering/scene_renderer/draw_command.h` | Rename `modelViewProjection` → `model`; add `materialDescriptorSet`, `baseColorFactor` |
| `engine/rendering/scene_renderer/CMakeLists.txt` | Add new `.cpp` files (no new targets) |
| `tests/unit/rendering/CMakeLists.txt` | Register `duct_test_gpu_texture_cache` and `duct_test_gpu_material_cache` with label `unit` |
| `tests/integration/rendering/CMakeLists.txt` | Register `duct_test_textured_material_draw` with labels `integration;vulkan;gpu;window`, disabled unless GPU tests are enabled; add `DUCT_SHADER_DIR="${PROJECT_SOURCE_DIR}/shaders"` compile definition (same as other rendering integration tests) |
| `shaders/scene_renderer/scene.vert.glsl` | Rewrite (4 attributes, frame UBO, push model) |
| `shaders/scene_renderer/scene.frag.glsl` | Rewrite (albedo sampler + baseColor) |
| `shaders/scene_renderer/scene.vert.spv` | Recompiled from new GLSL |
| `shaders/scene_renderer/scene.frag.spv` | Recompiled from new GLSL |
| `shaders/scene_renderer/README.md` | Update attribute list, descriptor ABI, regeneration command |
| `docs/architecture/01-core/03c-rendering-scene.md` | Sync current v0 capability: opaque baseColor + albedo texture material path |
| `docs/architecture/05-infrastructure/module-registry.md` | Sync Scene Renderer row/change log from "no material descriptors" to textured material v0 |
| `docs/architecture/05-infrastructure/28-testing.md` | Update CTest counts and new test entries: 103 → 106 total, 97 → 99 default-enabled, 6 → 7 GPU/window disabled; unit/rendering 11 → 13 files; integration/rendering 6 → 7 files |

### NOT Modified

- `engine/resource/resource_types/material_resource.h` — no new fields
- `engine/resource/resource_types/texture_resource.h` — no changes
- `engine/rendering/gpu_upload/` — no changes
- `engine/rendering/gpu_bridge/` — no changes
- `engine/rendering/rhi/` — no changes (descriptor binding API already exists)
- `vcpkg.json` — no new dependencies
- `tools/check_include_boundaries.py` — no new targets/rules expected; still run it to prove new scene_renderer cache files stay within the existing boundary

---

## 11. Test Plan

### 11.1 Unit Tests — `tests/unit/rendering/test_gpu_texture_cache.cpp`

Tag: `unit`. Links: `duct_scene_renderer`. Use the same mock-`RHIDevice` pattern already present in `tests/unit/rendering/test_gpu_mesh_cache.cpp` and construct a real `GPUResourceBridge` on top of the mock device.

Mock device requirements for these tests:
- `CreateTexture`, `DestroyTexture`, `CreateSampler`, `DestroySampler`
- `CreateBuffer`, `DestroyBuffer`, `GetBufferInfo`, `WriteBuffer`, `CopyBufferToTexture`
- Record call counts + last-seen desc/region to assert cache hit/miss behavior.

Required unit coverage:

| # | Test | Assertions |
|---|------|------------|
| U1 | `GpuTextureCache` uploads a valid RGBA8 UNorm texture | `CreateTexture`, `CreateSampler`, `UploadTexture2D`/`CopyBufferToTexture` path observed; returned texture/sampler handles valid |
| U2 | `GpuTextureCache` cache hit | second `GetOrUpload()` for the same `ResourceHandle<TextureResource>` returns the same cached entry and does not create a second texture |
| U3 | `GpuTextureCache::GetFallbackEntry()` | returns valid texture/sampler; second call reuses the same entry |
| U4 | upload failure cleanup | if `UploadTexture2D()` / `CopyBufferToTexture` fails after texture creation, `GpuTextureCache` returns `Err(InvalidData)`, destroys the partial texture, creates no sampler, and does not cache the entry |

### 11.2 Unit Tests — `tests/unit/rendering/test_gpu_material_cache.cpp`

Tag: `unit`. Links: `duct_scene_renderer`. Use mock `RHIDevice`, real `GPUResourceBridge`, and a test-created set=1 descriptor layout handle from the mock. Use `GpuTextureCache` to produce texture entries (fallback or uploaded) for the material cache tests.

Mock device requirements for these tests:
- Buffer + upload path: `CreateBuffer`, `DestroyBuffer`, `GetBufferInfo`, `WriteBuffer`
- Descriptor path: `CreateDescriptorLayout`, `DestroyDescriptorLayout`, `AllocateDescriptorSet`, `FreeDescriptorSet`, `UpdateDescriptorSet`
- Texture/sampler path (for the provided `GpuTextureEntry`): `CreateTexture`, `DestroyTexture`, `CreateSampler`, `DestroySampler`

Required unit coverage:

| # | Test | Assertions |
|---|------|------------|
| U5 | material with null `albedoMap` uses fallback texture entry | `materialCache.GetOrUpload(..., fallbackTextureEntry)` returns valid UBO + descriptor; `baseColorFactor` mirrors the material |
| U6 | material binds uploaded albedo texture entry | `materialCache.GetOrUpload(..., uploadedTextureEntry)` returns valid descriptor set referencing that texture/sampler |
| U7 | material cache hit | repeated `GetOrUpload()` for the same material+albedo key reuses UBO and descriptor set |
| U8 | fallback material entry | `GetFallbackEntry(fallbackTextureEntry)` returns a valid descriptor set and `{1,1,1,1}` base color |
| U9 | material cache key includes albedo identity | same material handle with fallback texture and then uploaded albedo texture creates distinct descriptor sets; repeated calls with the same material+texture key hit the cache |
| U10 | bad non-null refs do not silently fallback | `ResourceTypeMismatch` / invalid asset registration from material or texture resolution is surfaced as `Err(...)`; only not-found/not-loaded optional resources fallback |

### 11.3 GPU Integration Tests — `tests/integration/rendering/test_textured_material_draw.cpp`

Tag: `integration;vulkan;gpu;window` (default disabled). Links: `duct_scene_renderer`.

| # | Test | Steps | Assertions |
|---|------|-------|------------|
| T1 | `TestWhiteFallbackTexture` | Create 2x2 white texture → GpuTextureCache::GetOrUpload() | TextureHandle and SamplerHandle valid |
| T2 | `TestSolidColorTexture` | Create 4x4 red texture → upload → verify entry cached | Second GetOrUpload returns same entry (pointer/reference equality) |
| T3 | `TestMaterialUBOAndDescriptorSet` | Create MaterialResource(baseColor={1,0,0,1}) → GpuMaterialCache → entry | entry.descriptorSet valid, entry.materialUBO valid |
| T4 | `TestFallbackMaterialOnNullRef` | Entity with MeshRenderer (materialRef=null) → SceneRenderer::OnUpdate() | Draw command uses fallback descriptor set, baseColorFactor={1,1,1,1} |
| T5 | `TestAlbedoTextureInDrawCommand` | Programmatic TextureResource + MaterialResource with non-null albedoMap → register both → SceneRenderer | Draw command materialDescriptorSet valid, baseColorFactor matches material |
| T6 | `TestMultiMaterialDraw` | Two entities, different materials → SceneRenderer::OnUpdate() | Two draw commands, different descriptor sets, different baseColorFactor values |

All tests use `WriteMeshToBytes` → VFS mount → `RegisterLoaded` for mesh, `RegisterLoaded` for texture/material. No external asset files. See 9B test patterns for temp dir / VFS setup conventions.

---

## 12. Bootstrap Scene Update

`SceneRenderPath::Create()` currently bootstraps a single triangle with no material. After Batch 10:

```cpp
constexpr const char* kWhiteTexturePath = "/generated/scene_renderer_white.texture";
constexpr const char* kDefaultMaterialPath = "/generated/scene_renderer_default.material";
const duct::core::AssetId whiteTextureAssetId{0xFFFFFFFF00000000ULL, 1};
const duct::core::AssetId defaultMaterialAssetId{0xFFFFFFFF00000000ULL, 2};

auto whiteTex = CreateWhiteTexture();  // helper: 1x1 RGBA8 UNorm white
assetRegistry.RegisterAsset(
    whiteTextureAssetId,
    kWhiteTexturePath,
    ResourceTraits<TextureResource>::GetTypeHash());
resourceRegistry->RegisterLoaded<TextureResource>(kWhiteTexturePath, std::move(whiteTex));

MaterialTextureSlots slots;
slots.albedoMap.assetId = whiteTextureAssetId;
MaterialResource defaultMat({1, 1, 1, 1}, 0, 0.5, 1, {0, 0, 0}, slots);
assetRegistry.RegisterAsset(
    defaultMaterialAssetId,
    kDefaultMaterialPath,
    ResourceTraits<MaterialResource>::GetTypeHash());
resourceRegistry->RegisterLoaded<MaterialResource>(kDefaultMaterialPath, std::move(defaultMat));

meshRenderer.materialRef.assetId = defaultMaterialAssetId;
```

`ResourceRegistry` normalizes paths for both `RegisterLoaded()` and `FindLoaded()`. The requirement is:
- The path stored in `AssetRegistry` must normalize to the same canonical resource path as the one used to `RegisterLoaded()`.
- For human clarity (and fewer bugs), use the same literal path string for both calls (including the leading `/`), but correctness depends on normalization, not raw string equality.

This ensures the built-in triangle renders through the new material pipeline. Its visual color may change from the old hardcoded blue to the default material color; this is acceptable as long as the draw path is textured/material-backed.

---

## 13. Destroy Order

Critical ordering (documented for implementation):

```
1. sceneRenderer.reset()        // releases refs to descriptor sets from DrawCommands
2. cameraSystem.reset()
3. materialCache.reset()        // destroys descriptor sets (references texture handles)
4. meshCache.reset()
5. textureCache.reset()         // destroys textures AFTER descriptor sets that ref them
6. Free frameDescriptorSet      // set=0, via RHIDevice::FreeDescriptorSet
7. Destroy frameUBO
8. Destroy pipeline
9. Destroy pipelineLayout
10. Destroy set0DescriptorLayout
11. Destroy set1DescriptorLayout
12. Destroy shader modules
13. bridge.reset()
14. resourceRegistry.reset()
```

---

## 14. Stop Conditions

- If the active checkout lacks `RHICommandList::BindDescriptorSet(uint32_t, PipelineHandle, DescriptorSetHandle)`, stop and add the RHI abstraction before continuing. Do not include Vulkan backend headers from `engine/rendering/scene_renderer/**`.
- If `SceneRenderer::OnUpdate()` would need to silently swallow GPU upload/descriptor errors to keep the current lambda shape, stop and refactor the traversal to preserve `Result<void>` error reporting.
- If the implementation needs runtime material mutation or hot reload, stop and add cache invalidation/versioning rules. Late albedo texture registration is handled only by the material+texture cache key; mutating an already-cached material object is still out of scope.
- If descriptor set allocation fails with a single set per material (pool fragmentation), stop and add descriptor pool resizing or per-frame pool reset.
- If shader changes require new SPIR-V tooling beyond `glslangValidator`, stop.
- If `MaterialResource` fields change, stop — that's out of scope.
- If `.ducttexture`/`.ductmaterial` format work creeps in, stop.

---

## 15. Verification Commands

```powershell
# Recompile shaders
cd shaders\scene_renderer
glslangValidator -V scene.vert.glsl -o scene.vert.spv
glslangValidator -V scene.frag.glsl -o scene.frag.spv

# Local Windows build (preferred agent path; avoids local Ninja no-output stalls)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_scene_renderer duct_test_gpu_texture_cache duct_test_gpu_material_cache duct_test_textured_material_draw

# Unit tests (CI)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R "duct_test_(gpu_texture_cache|gpu_material_cache)" --output-on-failure

# Non-GPU integration
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L integration -LE "gpu|window|vulkan" --output-on-failure

# GPU integration (local, needs GPU + DUCT_ENABLE_GPU_TESTS=ON)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake -DDUCT_ENABLE_GPU_TESTS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_textured_material_draw
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R duct_test_textured_material_draw --output-on-failure

# Boundary check
python tools\check_include_boundaries.py --root .

# Visual smoke: run runtime app
.\build\debug-nmake\runtime-app\duct_runtime.exe
# Expected: window shows triangle (same visual as before, but through textured material pipeline)
```

---

## 16. Change Log

| Date | Change |
|------|--------|
| 2026-05-05 | Initial Batch 10 plan — Scene Textured Material v0 |
| 2026-05-05 | Three-pass review hardening: corrected MaterialResource scope, verified `BindDescriptorSet` exists in code, tightened fallback/error rules, added concrete cache tests, NMake/watchdog verification, and explicit docs/count sync |
| 2026-05-05 | Follow-up review: clarified once-per-update fallback creation and documented material cache stability/invalidation boundary |
| 2026-05-05 | Architect review pass: fixed material cache key to include selected albedo identity, generalized ResourceRef resolution helper, and split missing-resource fallback from corrupted-reference errors |
| 2026-05-05 | Final consistency pass: clarified fallback baseColor behavior, required material UBO `CpuToGpu` memory, and made descriptor-set freeing explicit |
