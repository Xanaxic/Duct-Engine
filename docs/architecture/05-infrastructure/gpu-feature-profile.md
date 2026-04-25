# GPU Feature Profile — 硬件能力基线、Vulkan 特性等级与 CI 策略

## 职责

定义引擎的最低 GPU 硬件要求、Vulkan 必需/可选特性等级、特性检测与回退机制、CI 测试 GPU 策略和显存预算规划。确保引擎在目标硬件上可运行、在 CI 上可测试、在高端硬件上可扩展。

## 依赖

- `03a-rendering-rhi.md` (L2a-RHI) — Vulkan 扩展使用、Dynamic Rendering、Bindless 描述符、Timeline Semaphore
- `03b-gpu-resource-bridge.md` (L2b-GPU Bridge) — Bindless 纹理表、上传队列、GPU 资源生命周期
- `03c-rendering-scene.md` (L4-Scene Renderer) — Mesh Shading、GPU-Driven 管线、Visibility Buffer
- `28-testing.md` (Testing) — CI/CD 集成、Golden Image 测试
- `15-build-system.md` (Build) — 编译器/平台要求、CMake 配置

---

## 1. 最低设备要求 (Minimum Device Requirements)

### Baseline GPU (Tier 1 — 目标 2018+ 独立显卡)

| Requirement | Specification | Justification |
|-------------|---------------|---------------|
| GPU | NVIDIA GTX 1060 / AMD RX 580 / Intel Arc A380 | 2018 mid-range. >50% of Steam hardware survey |
| VRAM | 4 GB | Minimum for 1080p with PBR textures |
| Vulkan | 1.3 | Core requirement — Dynamic Rendering, Timeline Semaphores, Synchronization2 |
| API | Vulkan 1.3 (no 1.2 fallback) | 1.3 eliminates renderpass/framebuffer objects, simplifies API surface |

### Minimum integrated GPU (Tier 0 — 开发/CI 回退)

| Requirement | Specification | Notes |
|-------------|---------------|-------|
| GPU | SwiftShader (CPU) or llvmpipe | CI testing only, not for gameplay |
| Vulkan | 1.3 via SwiftShader | Portable, no GPU hardware needed |
| Uses | CI validation, unit tests, editor preview with reduced quality | No mesh shader, no bindless |

---

## 2. 必需 Vulkan 1.3 特性 (Required Vulkan 1.3 Features)

These features are REQUIRED at device creation. Engine does not start without them.

| Feature / Extension | Vulkan 1.3 Core? | Purpose |
|---------------------|------------------|---------|
| `VK_KHR_dynamic_rendering` | ✅ Core | Eliminate VkRenderPass/VkFramebuffer objects. Every pass uses dynamic rendering (见 03a §1.2, §2.6) |
| `VK_KHR_synchronization2` | ✅ Core | Simplified pipeline barriers with stage/access masks as parameters (见 03a §1.8) |
| `VK_KHR_timeline_semaphore` | ✅ Core | GPU↔CPU timeline synchronization, replaces binary semaphores for frame tracking (见 03a §1.8) |
| `VK_KHR_buffer_device_address` | ✅ Core | GPU buffer device addresses for bindless, GPU-driven pipeline, pointer-based access |
| `VK_EXT_descriptor_indexing` | ✅ Core | Bindless textures: `UPDATE_AFTER_BIND`, `PARTIALLY_BOUND`, variable descriptor counts (见 03a §1.5) |
| `VK_KHR_shader_non_semantic_info` | ✅ Core | Debug printf in shaders (development only) |
| `VK_KHR_maintenance4` | ✅ Core | Maintenance collection — required for push descriptor compatibility |
| `VK_EXT_scalar_block_layout` | ✅ Core | Tighter GPU buffer layouts, avoids padding waste (见 03a §10, 03c §16) |

### Vulkan 1.3 Feature Struct Enablement

At `VkDeviceCreateInfo` time, the engine enables:

```cpp
VkPhysicalDeviceVulkan13Features features13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
features13.dynamicRendering = VK_TRUE;
features13.synchronization2 = VK_TRUE;
features13.timelineSemaphore = VK_TRUE;
features13.bufferDeviceAddress = VK_TRUE;
features13.descriptorBindingPartiallyBound = VK_TRUE;
features13.descriptorBindingVariableDescriptorCount = VK_TRUE;
features13.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
features13.shaderNonSemanticInfo = VK_TRUE;
features13.maintenance4 = VK_TRUE;
// Verify all requested features are supported before device creation
```

---

## 3. 必需设备扩展 (Required Device Extensions — Non-1.3-Core)

These are REQUIRED for Tier 1. Engine does not start without them.

| Extension | Purpose | Availability |
|-----------|---------|-------------|
| `VK_KHR_swapchain` | Window surface presentation | Universal (all GPUs with displays) |
| `VK_EXT_mesh_shader` | Mesh shading pipeline (GPU-Driven rendering, 见 03c §1.3) | NVIDIA: Turing+, AMD: RDNA2+, Intel: Arc |
| `VK_KHR_fragment_shading_rate` | Variable rate shading (VRS) — performance optimization | NVIDIA: Turing+, AMD: RDNA2+ |
| `VK_EXT_memory_budget` | GPU memory budget query (见 03a §26) | Universal (all modern GPUs) |
| `VK_KHR_deferred_host_operations` | Async shader compilation (reduce compile stutter) | Near-universal |

### Mesh Shader Fallback Strategy

The engine uses Mesh Shading as the PRIMARY geometry pipeline for GPU-Driven rendering (见 03c §1.3, §1.4). However:

- **Tier 1 (full)**: Mesh Shaders + Task Shaders for GPU culling. `vkCmdDrawMeshTasksIndirectEXT` for indirect draw.
- **Tier 0 (CI/fallback)**: No mesh shaders. Vertex/Index buffer path with indirect draw (`vkCmdDrawIndirect` / `vkCmdDrawIndexedIndirect`). Visibility Buffer still works but culling is compute-based (not task shader).
- At startup, engine checks `VK_EXT_mesh_shader` availability and selects the geometry path.
- Shader variants are compiled for both paths; the correct variant is selected at PSO creation time based on `GPUFeatureProfile`.

### Fallback Path Detail

| Aspect | Tier 1 (Mesh Shader) | Tier 0 (Vertex Shader) |
|--------|----------------------|------------------------|
| Geometry submission | `vkCmdDrawMeshTasksIndirectEXT` | `vkCmdDrawIndexedIndirect` |
| Culling granularity | Per-meshlet (Task Shader) | Per-instance (Compute Shader) |
| Mesh data format | Meshlet (vertex + triangle indices, bounding sphere) | Traditional vertex buffer + index buffer |
| Visibility Buffer | Yes — `R32_UINT` with InstanceID + PrimitiveID | Yes — same format, different generation path |
| GPU culling | Task Shader reads H-Z buffer, outputs meshlet draw commands | Compute Shader writes `VkDrawIndexedIndirectCommand` buffer |
| Draw call count | ~1 (single indirect) | ~1 (single indirect, but more overdraw) |
| Performance | Higher throughput, less overdraw | More overdraw, but functional |

---

## 4. 可选特性等级 (Optional Feature Tiers)

Features that improve quality/performance but are NOT required.

### Tier 2 — Quality Features (if available, enables better visuals)

| Feature | Benefit | When Enabled |
|---------|---------|-------------|
| `VK_KHR_ray_tracing_pipeline` | RT shadows, reflections, GI | Phase 5+ (future), if GPU supports |
| `VK_EXT_sample_locations` | Better MSAA edge quality | If GPU supports |
| `VK_EXT_conservative_rasterization` | Voxelization, SDF generation | If GPU supports |

### Tier 3 — Performance Features (if available, reduces GPU time)

| Feature | Benefit | When Enabled |
|---------|---------|-------------|
| `VK_EXT_memory_priority` | GPU memory eviction hints | If GPU supports |
| `VK_EXT_pageable_device_local_memory` | OS-managed oversubscription | If GPU supports |
| `VK_KHR_fragment_shader_barycentric` | Visibility Buffer with barycentrics (avoids geometry shader, 见 03c §1.1) | If GPU supports |

---

## 5. 特性检测与回退 (Feature Detection & Fallback)

```cpp
namespace duct::gpu {

struct GPUFeatureProfile {
    // Tier 0/1 detection
    bool meshShading;               // VK_EXT_mesh_shader
    bool fragmentShadingRate;       // VK_KHR_fragment_shading_rate
    bool deferredHostOps;           // VK_KHR_deferred_host_operations

    // Optional (Tier 2/3)
    bool rayTracing;                // VK_KHR_ray_tracing_pipeline
    bool barycentricShading;        // VK_KHR_fragment_shader_barycentric
    bool conservativeRasterization; // VK_EXT_conservative_rasterization

    // Memory
    VkDeviceSize deviceLocalMemory;  // Total VRAM
    VkDeviceSize hostVisibleMemory;  // Upload heap size
    uint32_t maxBindlessSlots;      // Max descriptor count for bindless table
    uint32_t maxMeshOutputVertices; // Mesh shader output limit

    // Derived
    auto SupportsTier1() const -> bool { return meshShading && fragmentShadingRate; }
    auto SupportsTier0() const -> bool { return true; /* SwiftShader always works */ }
};

// Called during Renderer::Init()
auto DetectGPUFeatureProfile(VkPhysicalDevice, VkSurfaceKHR) -> GPUFeatureProfile;

} // namespace duct::gpu
```

### Detection Flow

1. Enumerate `VkPhysicalDevice` list.
2. For each device, query `VkPhysicalDeviceVulkan13Features` — reject if any required feature is unsupported.
3. Query device extensions via `vkEnumerateDeviceExtensionProperties`.
4. Populate `GPUFeatureProfile` from extension presence + feature queries.
5. Query `VkPhysicalDeviceMemoryProperties2` for VRAM budget.
6. Select the best device that passes Tier 1. If none, fall back to Tier 0 (SwiftShader) with a warning log.

### Device Selection Priority

When multiple Vulkan-capable GPUs are present (e.g. laptop with integrated + discrete):

1. Prefer discrete GPU over integrated (check `VkPhysicalDeviceProperties::deviceType` — `VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU` wins).
2. Among discrete GPUs, prefer the one with more VRAM.
3. If no discrete GPU passes Tier 1, check integrated GPUs for Tier 1 support.
4. If no GPU passes Tier 1, fall back to Tier 0 with a clear log message: `"WARNING: No Tier 1 GPU found. Running in fallback mode — mesh shading disabled, reduced quality."`

### Feature Gate Usage in Code

Modules query `GPUFeatureProfile` at initialization, not per-frame:

```cpp
// In SceneRenderer::Init()
if (profile_.meshShading) {
    geometryPath_ = GeometryPath::MeshShader;
} else {
    geometryPath_ = GeometryPath::VertexShaderIndirect;
    Log::Warn("Mesh Shading unavailable — using vertex shader fallback path");
}

// In RHI::Init() — bindless table sizing
const uint32_t bindlessSlots = std::min(profile_.maxBindlessSlots, kMaxBindlessTextures);
```

---

## 6. CI 测试策略 (CI Testing Strategy)

| Test Type | GPU Requirement | CI Runner |
|-----------|-----------------|-----------|
| Unit tests | None (CPU only) | GitHub Actions ubuntu-latest |
| RHI validation tests | Vulkan 1.3 via SwiftShader | GitHub Actions + SwiftShader install |
| Golden image tests | GPU with Vulkan 1.3 | Self-hosted runner with NVIDIA GPU (or cloud GPU with Vulkan support) |
| Shader compilation tests | glslangValidator (CPU) | GitHub Actions ubuntu-latest |
| Performance benchmarks | GPU with Vulkan 1.3 | Dedicated benchmark machine (same hardware for reproducible results) |

### CI Matrix

| OS | GPU Backend | Config | Tests Run |
|----|-------------|--------|-----------|
| Windows | Vulkan RTX 4060 | `DUCT_DEBUG` | All + golden images |
| Windows | SwiftShader | `DUCT_DEBUG` | Unit + RHI validation |
| Linux | SwiftShader | `DUCT_DEBUG` | Unit + RHI validation |
| Linux | Vulkan (CI GPU) | `DUCT_RELEASE` | Benchmark |

### SwiftShader Setup for CI

```bash
# Install SwiftShader Vulkan CPU implementation
wget https://github.com/google/swiftshader/releases/download/vX.Y.Z/Linux.zip
export VK_ICD_FILENAMES=/path/to/vk_swiftshader_icd.json
```

### Golden Image Test Constraints

- Golden image tests (见 28-testing.md) require a **fixed GPU model** across runs — different GPUs produce different pixel output.
- Tolerance: < 0.5% pixel difference (per 28-testing.md).
- Reference images are regenerated when the rendering pipeline changes intentionally.
- CI golden image runner must use the same GPU driver version for reproducibility.

---

## 7. 显存预算规划 (VRAM Budget Planning)

Target budgets for Tier 1 (4 GB VRAM, 1080p):

| Category | Budget | Contents |
|----------|--------|----------|
| Render Targets | 256 MB | GBuffer (Albedo + Normal + Material + Depth), HDR color, velocity, depth pyramid, shadow atlas |
| Textures (streamed) | 1.5 GB | PBR textures (albedo, normal, roughness, metallic, AO), atlased where possible |
| Mesh Data | 384 MB | Vertex buffers, index buffers, meshlet data |
| Descriptor Sets | 128 MB | Bindless table, per-pass descriptor pools |
| GPU Scratch | 256 MB | Compute scratch buffers, transient Frame Graph resources, upload staging |
| Reserves | 512 MB | Driver overhead, OS compositor, other apps |

### Budget Enforcement

- Engine queries `VK_EXT_memory_budget` each frame (见 03a §26).
- When usage exceeds 80% of budget, trigger resource system eviction (stream out high-res mip levels).
- When usage exceeds 90%, aggressive eviction + log warning.
- Frame Graph memory aliasing (见 03a §2.4) reduces transient render target waste by 40–60%.

---

## 8. 设计决策

| 决策 | 理由 |
|------|------|
| Vulkan 1.3 minimum, no 1.2 fallback | 1.3 brings Dynamic Rendering (eliminates RenderPass/Framebuffer), Timeline Semaphores, Synchronization2 as core — no reason to carry 1.2 compatibility burden |
| Mesh Shaders required for Tier 1, fallback to vertex shaders for Tier 0 | Mesh Shading is the future of GPU geometry (见 03c §1.3). But CI and low-end need a fallback path. Dual shader variant compilation keeps both paths tested |
| SwiftShader for CI GPU testing | Avoids CI hardware dependency. Fast enough for unit/validation tests. Golden image tests need real GPU for pixel accuracy |
| 4 GB VRAM minimum | Covers 1080p PBR rendering with reasonable texture quality. 2018 mid-range GPU baseline. Budget planning (§7) shows this is tight but feasible |
| Tier system for optional features | Allows quality improvements on high-end GPUs without blocking lower-end or CI. Detection is one-time at startup, no runtime cost |
| `VK_EXT_scalar_block_layout` required | Avoids GPU buffer padding waste — critical for compact GPU data structures (见 03a §10, 03c §2.5) |
| No ray tracing in initial scope | RT is Tier 2 optional. Adds significant complexity and hardware requirements. Deferred to Phase 5+ when RT hardware is more widespread |
| Fixed GPU for golden image CI | Different GPUs produce different pixel output. A dedicated GPU runner ensures deterministic golden image comparison |

---

## 被依赖

- `03a-rendering-rhi.md` (L2a-RHI) — RHI 初始化时查询 `GPUFeatureProfile` 决定启用哪些特性
- `03b-gpu-resource-bridge.md` (L2b-GPU Bridge) — Bindless 表大小由 `maxBindlessSlots` 决定
- `03c-rendering-scene.md` (L4-Scene Renderer) — 几何管线路径由 `meshShading` 标志决定
- `28-testing.md` (Testing) — CI 矩阵和 GPU 要求由本文档定义
- `12-application.md` (L12-Application) — 启动时设备选择逻辑参考 `DetectGPUFeatureProfile`
