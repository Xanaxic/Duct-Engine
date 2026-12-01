---
id: gpu-feature-profile
layer: 2
title: GPU Feature Profile
status: v0
group: infrastructure
cmake_targets: []
depends_on: [rendering-rhi]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# GPU Feature Profile — 硬件能力基线、Vulkan 特性等级与 CI 策略

## 职责

定义引擎的最低 GPU 硬件要求、Vulkan 必需/可选特性等级、特性检测与回退机制、CI 测试 GPU 策略和显存预算规划。确保引擎在目标硬件上可运行、在 CI 上可测试、在高端硬件上可扩展。

## 依赖

- `03a-rendering-rhi.md` (L2a-RHI) — Vulkan 扩展使用、Dynamic Rendering、Bindless 描述符、Timeline Semaphore
- `03b-gpu-runtime.md` (L2b-GPU Runtime) — Bindless 纹理表、上传队列、GPU 资源生命周期
- `03c-rendering-scene.md` (L5-Scene Renderer) — Mesh Shading、GPU-Driven 管线、Visibility Buffer
- `28-testing.md` (Testing) — CI/CD 集成、Golden Image 测试
- `15-build-system.md` (Build) — 编译器/平台要求、CMake 配置

---

## 1. 最低设备要求 (Minimum Device Requirements)

### Baseline GPU (Tier 1 — 目标 2018+ 独立显卡)

RF-00 backend parity note：本页早期内容以 Vulkan feature tiers 为主，不能被解读为 shared
rendering contract 只需要 Vulkan 成功。D3D12 是 public backend parity target；GPU validation
matrix 必须为 Vulkan 与 D3D12 分别给出 pass、unsupported gate 或缺口说明，不能用 Vulkan Tier 1
通过替代 D3D12 shared-contract 验证。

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
| Uses | **仅用于 RHI 单元测试和验证测试**（管线创建、Frame Graph 编译、shader 编译通过性） | 无 Mesh Shader、无 Bindless（不满足 descriptor indexing 的动态绑定特性）。**不可用于 Golden Image 测试、L5 Scene Renderer 验证、GPU-Driven Pipeline 测试**——这些需要 Tier 1 真实 GPU |

### Tier 1 具体 GPU 型号参考 (Concrete GPU Models Meeting Tier 1)

以下 GPU 均支持 Vulkan 1.3 并满足 Tier 1 要求（Mesh Shading, VRS, BDA, Descriptor Indexing）。Steam Hardware Survey 占比仅供参考，用于评估目标用户覆盖率。

| Vendor | Model | VRAM | Vulkan 1.3 | Architecture | BDA | Mesh Shader | VRS | Notes |
|--------|-------|------|------------|--------------|-----|-------------|-----|-------|
| NVIDIA | GTX 1060 6GB | 6 GB | ✅ (driver 545+) | Pascal (2016) | ✅ | ❌ | ❌ | Baseline minimum. No Mesh Shader — falls back to vertex shader path (§3). Steam ~7% |
| NVIDIA | GTX 1660 | 6 GB | ✅ (driver 545+) | Turing (2019) | ✅ | ✅ | ✅ | First fully Tier-1-capable entry GPU. Steam ~2% |
| NVIDIA | RTX 2060 | 6 GB | ✅ (driver 545+) | Turing (2019) | ✅ | ✅ | ✅ | RT-capable but RT is Tier 2 optional only. Steam ~3% |
| NVIDIA | RTX 3060 | 12 GB | ✅ (driver 545+) | Ampere (2021) | ✅ | ✅ | ✅ | Common mid-range target. Steam ~5% |
| NVIDIA | RTX 4060 | 8 GB | ✅ (driver 545+) | Ada Lovelace (2023) | ✅ | ✅ | ✅ | CI primary GPU (§6). Current-gen entry |
| AMD | RX 580 8GB | 8 GB | ✅ (driver 23.7+) | Polaris (2017) | ✅ | ❌ | ❌ | Baseline AMD minimum. No Mesh Shader — vertex fallback. Steam ~1% |
| AMD | RX 5600 XT | 6 GB | ✅ (driver 23.7+) | RDNA1 (2019) | ✅ | ❌ | ✅ | RDNA1 lacks Mesh Shader. Steam ~0.5% |
| AMD | RX 6600 | 8 GB | ✅ (driver 23.7+) | RDNA2 (2021) | ✅ | ✅ | ✅ | First fully-capable AMD entry GPU. Steam ~1% |
| AMD | RX 7600 | 8 GB | ✅ (driver 23.7+) | RDNA3 (2023) | ✅ | ✅ | ✅ | Current-gen entry AMD |
| Intel | Arc A380 | 6 GB | ✅ (driver latest) | Alchemist (2022) | ✅ | ✅ | ✅ | Entry discrete Intel GPU. Limited market share |
| Intel | Arc A750 | 8 GB | ✅ (driver latest) | Alchemist (2022) | ✅ | ✅ | ✅ | Mid-range Intel Arc. Good Tier 1 coverage |

> **Key**: BDA = `VK_KHR_buffer_device_address`, Mesh Shader = `VK_EXT_mesh_shader`, VRS = `VK_KHR_fragment_shading_rate`. GPUs without Mesh Shader (GTX 1060, RX 580, RX 5600 XT) still meet Tier 1 for non-geometry features but fall back to vertex shader path for GPU-driven rendering — see §3 Fallback Strategy.

---

## 2. 必需 Vulkan 1.3 特性 (Required Vulkan 1.3 Features)

These features are REQUIRED at device creation. Engine does not start without them.

### 全层级必需特性（Tier 0 + Tier 1 共同要求）

以下 Vulkan 1.3 核心特性在**所有模式**下都必须支持，不满足则引擎无法启动：

| Feature / Extension | Vulkan 1.3 Core? | Purpose |
|---------------------|------------------|---------|
| `VK_KHR_dynamic_rendering` | ✅ Core | Eliminate VkRenderPass/VkFramebuffer objects |
| `VK_KHR_synchronization2` | ✅ Core | Simplified pipeline barriers |
| `VK_KHR_timeline_semaphore` | ✅ Core | GPU↔CPU timeline synchronization |
| `VK_KHR_shader_non_semantic_info` | ✅ Core | Debug printf in shaders (dev only) |
| `VK_KHR_maintenance4` | ✅ Core | Maintenance collection |

### Tier 1 专属特性（仅真实 GPU 需要）

以下特性在 Tier 1 模式下**必须支持**，Tier 0（SwiftShader）下**不考虑**：

| Feature | Purpose | Tier 0 Fallback |
|---------|---------|-----------------|
| `VK_KHR_buffer_device_address` | GPU buffer device addresses for GPU-driven pipeline | Skip GPU-driven path, use vertex/index buffers |
| `VK_EXT_descriptor_indexing` | Bindless textures: UPDATE_AFTER_BIND, PARTIALLY_BOUND | Skip L5 Scene Renderer entirely — Tier 0 only runs RHI unit tests |
| `VK_EXT_scalar_block_layout` | Tighter GPU buffer layouts | Not used by RHI core tests |

RF-10.5 current implementation note: Vulkan device creation queries Vulkan 1.2 descriptor-indexing
features plus `VkPhysicalDeviceDescriptorIndexingProperties`. `FeatureProfile::supportsBindless`
is true only when the sampled texture, storage texture, storage buffer, and sampler bindless
baseline gates pass. Non-bindless RHI/editor paths can still create a Vulkan device; a path that
requires bindless material/scene tables must call the explicit bindless gate and fail setup with
table/type/capacity diagnostics when the tier is insufficient.

### Vulkan 1.3 Feature Struct Enablement

**全层级启用（Tier 0 + Tier 1）**：

```cpp
VkPhysicalDeviceVulkan13Features features13{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
features13.dynamicRendering = VK_TRUE;
features13.synchronization2 = VK_TRUE;
VkPhysicalDeviceVulkan12Features features12{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
features12.timelineSemaphore = VK_TRUE;
features12.pNext = &features13;
// Enable optional maintenance4 and hostQueryReset only when reported.
// Verify all requested features are supported before device creation
```

**Tier 1 额外启用（检测后条件开启）**：

```cpp
if (profile.SupportsTier1()) {
    features12.bufferDeviceAddress = VK_TRUE;
    features12.descriptorBindingPartiallyBound = VK_TRUE;
    features12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    features12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
}
```

### Feature Query Code (特性查询代码)

The snippet enables `dynamicRendering` and `synchronization2` through `VkPhysicalDeviceVulkan13Features`,
and `timelineSemaphore` through `VkPhysicalDeviceVulkan12Features` before device creation.
Below is the full `DetectGPUFeatureProfile` query-and-validate logic, which runs once at engine startup before
any device is created. This code queries physical device features, validates the mandatory set,
and populates the `GPUFeatureProfile` struct used by all downstream systems.

```cpp
// Called during Renderer::Init() — one-time startup path
auto DetectGPUFeatureProfile(VkPhysicalDevice device, VkSurfaceKHR surface) -> GPUFeatureProfile {
    GPUFeatureProfile profile{};

    // 1. Query Vulkan 1.3 feature struct
    VkPhysicalDeviceVulkan13Features features13{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES
    };
    VkPhysicalDeviceVulkan12Features features12{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &features13
    };
    VkPhysicalDeviceFeatures2 features2{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &features12
    };
    vkGetPhysicalDeviceFeatures2(device, &features2);

    // 2. Validate mandatory Vulkan 1.3 core features (Tier 0 + Tier 1)
    //    Engine refuses to start if any of these is missing.
    struct RequiredCoreFeature { VkBool32 VkPhysicalDeviceVulkan13Features::*pMember; const char* name; };
    constexpr RequiredCoreFeature kRequiredCore[] = {
        {&VkPhysicalDeviceVulkan13Features::dynamicRendering,        "dynamicRendering"},
        {&VkPhysicalDeviceVulkan13Features::synchronization2,       "synchronization2"},
    };
    if (!features12.timelineSemaphore) {
        Log::Fatal("Vulkan timelineSemaphore not supported by physical device");
        return {};
    }
    for (auto& req : kRequiredCore) {
        if (!(features13.*(req.pMember))) {
            // Fatal — cannot start without Vulkan 1.3 core features
            Log::Fatal("Vulkan 1.3 core feature '{}' not supported by physical device", req.name);
            return {}; // unreachable
        }
    }

    // 3. Query device extensions
    uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> extensions(extCount);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, extensions.data());

    auto hasExtension = [&](const char* name) -> bool {
        return std::ranges::any_of(extensions, [name](const auto& ext) {
            return std::strcmp(ext.extensionName, name) == 0;
        });
    };

    // 4. Require swapchain extension (non-optional for windowed operation)
    if (!hasExtension(VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
        Log::Fatal("VK_KHR_swapchain not supported — cannot present to window surface");
        return {};
    }

    // 5. Query device type for Tier 0 detection
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device, &props);
    profile.deviceType = props.deviceType;

    // 6. Populate feature flags from query results
    profile.meshShading          = hasExtension(VK_EXT_MESH_SHADER_EXTENSION_NAME);
    profile.fragmentShadingRate  = hasExtension(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
    profile.deferredHostOps      = hasExtension(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    profile.rayTracing           = hasExtension(VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
    profile.barycentricShading   = hasExtension(VK_KHR_FRAGMENT_SHADER_BARYCENTRIC_EXTENSION_NAME);
    profile.conservativeRasterization = hasExtension(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME);

    // 7. Query memory properties
    VkPhysicalDeviceMemoryBudgetPropertiesEXT memBudget{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT
    };
    VkPhysicalDeviceMemoryProperties2 memProps2{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &memBudget
    };
    vkGetPhysicalDeviceMemoryProperties2(device, &memProps2);

    VkDeviceSize totalDeviceLocal = 0;
    VkDeviceSize totalHostVisible = 0;
    for (uint32_t i = 0; i < memProps2.memoryProperties.memoryHeapCount; ++i) {
        const auto& heap = memProps2.memoryProperties.memoryHeaps[i];
        if (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            totalDeviceLocal += heap.size;
        } else {
            totalHostVisible += heap.size;
        }
    }
    profile.deviceLocalMemory = totalDeviceLocal;
    profile.hostVisibleMemory = totalHostVisible;

    // 8. Query bindless / mesh shader limits
    VkPhysicalDeviceDescriptorIndexingPropertiesEXT descIndexingProps{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES_EXT
    };
    VkPhysicalDeviceMeshShaderPropertiesEXT meshShaderProps{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT
    };
    VkPhysicalDeviceProperties2 props2{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2
    };
    // Chain properties structs
    descIndexingProps.pNext = &meshShaderProps;
    props2.pNext = &descIndexingProps;
    vkGetPhysicalDeviceProperties2(device, &props2);

    profile.maxBindlessSlots = descIndexingProps.maxDescriptorSetUpdateAfterBindBindlessSampledImages;
    profile.maxMeshOutputVertices = meshShaderProps.maxMeshOutputVertices;

    // 9. Emit diagnostic log
    Log::Info("GPU Feature Profile detected:");
    Log::Info("  Device type: {}", static_cast<int>(profile.deviceType));
    Log::Info("  VRAM: {} MB", profile.deviceLocalMemory / (1024 * 1024));
    Log::Info("  Tier 1: {}", profile.SupportsTier1() ? "YES" : "NO");
    Log::Info("  Mesh Shading: {}", profile.meshShading ? "YES" : "NO (vertex fallback)");
    Log::Info("  Bindless slots: {}", profile.maxBindlessSlots);
    Log::Info("  Ray Tracing: {}", profile.rayTracing ? "YES" : "NO");

    return profile;
}
```

Key design points of the detection logic:

- **Fatal on missing core features**: Missing `dynamicRendering`, `synchronization2`, `timelineSemaphore`, or `maintenance4` results in `Log::Fatal` — the engine cannot start. This is validated before any device is created.
- **Extension names use Vulkan macros** (e.g., `VK_EXT_MESH_SHADER_EXTENSION_NAME`) rather than string literals, ensuring compile-time correctness.
- **Chained `pNext` queries**: Physical-device property queries use `pNext` chains to batch multiple struct queries into a single `vkGetPhysicalDeviceProperties2` call, reducing API overhead.
- **Single point of truth**: The `GPUFeatureProfile` struct is the sole source of capability information for all downstream modules. No module queries physical device properties directly.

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

    // Device identity
    VkPhysicalDeviceType deviceType; // VK_PHYSICAL_DEVICE_TYPE_CPU → Tier 0 (SwiftShader)

    // Derived
    auto SupportsTier1() const -> bool { return meshShading && fragmentShadingRate; }
    auto SupportsTier0() const -> bool {
        // Tier 0 = SwiftShader (or equivalent CPU Vulkan) with Vulkan 1.3 core features
        // Does NOT require mesh shader, bindless, or descriptor indexing dynamic features
        return deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;  // Only CPU-based Vulkan implementations
    }
};

// Called during Renderer::Init()
auto DetectGPUFeatureProfile(VkPhysicalDevice, VkSurfaceKHR) -> GPUFeatureProfile;

} // namespace duct::gpu
```

### Detection Flow

1. Enumerate `VkPhysicalDevice` list.
2. For each device, query `VkPhysicalDeviceVulkan13Features` for `dynamicRendering` and `synchronization2`, and `VkPhysicalDeviceVulkan12Features` for `timelineSemaphore`. Reject a device missing any of those three features. `maintenance4` and `hostQueryReset` are optional.
3. Query device extensions via `vkEnumerateDeviceExtensionProperties`.
4. Populate `GPUFeatureProfile` from extension presence + feature queries — Tier 1 features (bufferDeviceAddress, descriptor indexing, mesh shader, VRS) are checked but not required for Tier 0.
5. Query `VkPhysicalDeviceMemoryProperties2` for VRAM budget.
6. Select the best device that passes Tier 1. If none, fall back to Tier 0 (SwiftShader) with a warning log and a `DUCT_LOG_WARN("No Tier 1 GPU found — running in reduced validation mode.")`. Tier 0 devices only run RHI unit/validation tests, never Scene Renderer or golden image tests.

### Device Selection Priority

When multiple Vulkan-capable GPUs are present (e.g. laptop with integrated + discrete):

1. Prefer discrete GPU over integrated (check `VkPhysicalDeviceProperties::deviceType` — `VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU` wins).
2. Among discrete GPUs, prefer the one with more VRAM.
3. If no discrete GPU passes Tier 1, check integrated GPUs for Tier 1 support.
4. If no GPU passes Tier 1, fall back to Tier 0 with a clear log message: `"WARNING: No Tier 1 GPU found. Running in fallback mode — mesh shading disabled, reduced quality."`
5. For shared rendering/RHI contract tests, record Vulkan and D3D12 independently. A Vulkan-capable
   Tier 1 device does not prove D3D12 parity; D3D12 may pass, explicitly report unsupported, or fail
   with a backend-specific diagnostic that must be tracked.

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
| Shader compilation tests | Pinned DXC and SPIR-V Tools (CPU) | GitHub Actions ubuntu-latest |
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
| Bind Groups | 128 MB | Bindless table, per-pass descriptor pools |
| GPU Scratch | 256 MB | Compute scratch buffers, transient Frame Graph resources, upload staging |
| Reserves | 512 MB | Driver overhead, OS compositor, other apps |

### Budget Enforcement

- Engine queries `VK_EXT_memory_budget` each frame (见 03a §26).
- When usage exceeds 80% of budget, trigger resource system eviction (stream out high-res mip levels).
- When usage exceeds 90%, aggressive eviction + log warning.
- Frame Graph memory aliasing (见 03a §2.4) reduces transient render target waste by 40–60%.

### Multi-Resolution Budget Comparison

The table below extends the 1080p baseline with projected budgets for 1440p and 4K. 1440p targets 8 GB VRAM GPUs (RTX 3070, RX 6700 XT); 4K targets 12+ GB VRAM GPUs (RTX 3080+, RX 6800 XT+).

| Category | 1080p (4 GB VRAM) | 1440p (8 GB VRAM) | 4K (12+ GB VRAM) | Scaling Factor |
|----------|-------------------|-------------------|------------------|----------------|
| Render Targets | 256 MB | 512 MB | 1024 MB | ~2.25x per resolution step (pixel count + extra g-buffer layers at higher res) |
| Textures (streamed) | 1.5 GB | 2.5 GB | 4.0 GB | Higher res mips, larger atlases, film-quality PBR at 4K |
| Mesh Data | 384 MB | 768 MB | 1024 MB | Higher LOD0 density, more meshlet granularity |
| Bind Groups | 128 MB | 256 MB | 384 MB | Larger bindless tables (more unique textures at higher res) |
| GPU Scratch | 256 MB | 512 MB | 768 MB | Larger compute scratch, post-processing intermediates |
| Reserves | 512 MB | 1024 MB | 2048 MB | Driver + compositor overhead scales with resolution |
| **Total** | **~3.0 GB** | **~5.6 GB** | **~9.2 GB** | — |

> **Note**: Reserves are deliberately oversized. At 4K some GPU VRAM will be consumed by the OS compositor
> and other applications; this budget assumes the engine is the primary VRAM consumer but not the only one.

### Frame Graph Transient Memory Aliasing

Frame Graph memory aliasing (见 03a §2.4) is a critical memory optimization that reuses GPU memory
across passes whose lifetimes do not overlap in the frame. Without aliasing, each render target would
allocate dedicated memory for the full frame duration.

**How aliasing works in the Frame Graph:**

1. The Frame Graph compiler performs lifetime analysis on all transient resources — each resource is assigned a `[first_use, last_use]` interval.
2. Resources with non-overlapping intervals are assigned the same backing memory region via offset-aliased sub-allocation.
3. A single large `VkDeviceMemory` block (the "transient heap") is allocated once and sub-allocated to aliased resources each frame.
4. The compiler outputs a `VkMemoryBarrier` or `VkImageMemoryBarrier` between aliased resource transitions to ensure correct GPU cache state.

**Typical aliasing savings by scene configuration:**

| Scene Type | Without Aliasing | With Aliasing | Reduction |
|------------|-----------------|---------------|-----------|
| Forward-only (simple) | 180 MB | 70 MB | ~61% |
| Deferred (standard GBuffer) | 340 MB | 140 MB | ~59% |
| Deferred + post-processing chain | 520 MB | 260 MB | ~50% |
| Deferred + shadows + reflections | 720 MB | 430 MB | ~40% |

> The reduction is less dramatic with more complex frame graphs because more resources have
> overlapping lifetimes (e.g., shadow map lives alongside GBuffer for the lighting pass).

**Design constraints:**

- Aliasing only applies to **transient** resources (lifetime within one frame). **Retained** resources (e.g., shadow atlases reused across frames, history buffers for TAA) are NOT aliased.
- Texture resources (VkImage) can be aliased with buffer resources (VkBuffer) if the backing memory is large enough — but this requires `VK_KHR_maintenance4` (core in 1.3) for correct alignment handling.
- The Frame Graph compiler validates that no two aliased resources are simultaneously bound in any `vkCmdBind*` call within the same command buffer.

### Memory Oversubscription Strategy (显存超限策略)

When VRAM usage approaches or exceeds physical capacity, the engine employs a tiered response.
The strategy prioritizes *graceful degradation* over crashes — the engine should never call `vkAllocateMemory`,
see `VK_ERROR_OUT_OF_DEVICE_MEMORY`, and abort.

#### Tiered Response to Memory Pressure

| Usage % | Action | User-Visible Impact |
|---------|--------|---------------------|
| 0–75% | Normal operation | None |
| 75–85% | **Pre-warning**: Resource system begins proactive streaming. Lower-priority textures evict top mip levels. | Slight texture blur on distant objects if mip streaming is slow. |
| 85–95% | **Eviction**: Aggressive texture streaming — all non-critical textures drop to mip 2+ (quarter resolution). Mesh LODs bias toward lower detail. | Noticeable texture blur, reduced geometry detail. `DUCT_LOG_WARN` emitted. |
| 95–100% | **Emergency**: All streamed textures drop to base mip (64x64 or lower placeholder). Render target resolution halved (dynamic resolution scaling). Frame Graph transient heap shrinks. | Significant visual degradation, resolution drop. Engine remains stable. |
| >100% (oversubscribed) | **Swap-chain resize**: If dynamic resolution scaling cannot free enough VRAM, the engine reduces the swap-chain extent. External memory via OS (integrated GPU) or PCIe BAR (discrete GPU) absorbs the overflow. | Lower window resolution. Still no crash. |

#### Implementation Details

**1. Budget Query**

Each frame, query `VK_EXT_memory_budget` to retrieve `VkPhysicalDeviceMemoryBudgetPropertiesEXT::heapBudget[]` and `heapUsage[]` for each memory heap. The "usage ratio" for each device-local heap is `heapUsage[i] / heapBudget[i]`.

```cpp
// Per-frame budget check (inexpensive — single struct read)
VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{
    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT
};
VkPhysicalDeviceMemoryProperties2 memProps{
    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget
};
vkGetPhysicalDeviceMemoryProperties2(physicalDevice, &memProps);

for (uint32_t i = 0; i < memProps.memoryProperties.memoryHeapCount; ++i) {
    if (memProps.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
        float usageRatio = static_cast<float>(budget.heapUsage[i])
                         / static_cast<float>(budget.heapBudget[i]);
        memoryPressure_ = std::max(memoryPressure_, usageRatio);
    }
}
```

**2. Eviction Priority System**

Resources in the streaming pool are assigned an eviction priority based on:
- **Distance from camera** (closer = higher priority, keep high mips)
- **Screen-space coverage** (larger on screen = higher priority)
- **Last frame used** (recently used = higher priority)

```cpp
enum class EvictionPriority : uint8_t {
    kCritical = 0,   // GBuffer, depth pyramid, shadow atlas — never evict
    kHigh     = 1,   // Textures within 50m of camera, >10% screen coverage
    kMedium   = 2,   // Textures within 100m, visible this frame
    kLow      = 3,   // Textures >100m, not visible, or low screen coverage
    kCullable = 4,   // First to evict — distant, off-screen, or stale
};
```

**3. Dynamic Resolution Scaling (DRS)**

When memory pressure exceeds 95%, the engine enables DRS:
- Render targets are created at `swapchainExtent * resolutionScale` where `resolutionScale ∈ [0.5, 1.0]`.
- The scale is adjusted smoothly with hysteresis (increase slowly, decrease quickly) to avoid oscillation.
- TAA upscales the lower-resolution render to the swapchain resolution.

**4. Integrated GPU / Unified Memory Note**

On platforms with unified memory (integrated GPUs, Steam Deck, consoles), "oversubscription" behaves differently:
- `VK_MEMORY_HEAP_DEVICE_LOCAL_BIT` heaps are backed by system RAM — there is no separate VRAM pool.
- Memory budget queries report the OS-managed allocation limit, not physical VRAM.
- Oversubscription results in system RAM paging, which is much slower than VRAM paging and can cause frame time spikes.
- On unified memory systems, the engine targets a lower usage threshold (70%) to avoid system-level memory pressure.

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

## 9. Shader Model & GPU Timeline Requirements (着色器模型与 GPU 时序要求)

### SPIR-V Version

Vulkan 1.3 mandates **SPIR-V 1.4** as the minimum shader binary format. The engine targets SPIR-V 1.4
as the minimum and may use SPIR-V 1.5/1.6 features on Tier 2+ hardware.

| Requirement | Specification | Justification |
|-------------|---------------|---------------|
| SPIR-V version | 1.4 (Vulkan 1.3 core) | Required by Vulkan 1.3 spec |
| GLSL target | `#version 460 core` or `#pragma use_vulkan_memory_model` | Matches SPIR-V 1.4 feature set |
| Memory model | `VK_KHR_vulkan_memory_model` (SPIR-V 1.4 core) | Required for coherent inter-workgroup communication in compute shaders |
| Entry points | `OpEntryPoint` with full interface lists | SPIR-V 1.4 requires all IO variables declared in entry point interface |
| 8-bit / 16-bit storage | `VK_KHR_8bit_storage` + `VK_KHR_16bit_storage` (optional, Tier 2) | Reduces GPU data footprint for quantized vertex attributes, low-precision compute |

### Required Subgroup Operations

Subgroup operations are mandatory in Vulkan 1.1+ (all of Vulkan 1.3). The engine requires the following
subgroup capabilities, which are supported by all Tier 1 GPUs:

| Subgroup Feature | Vulkan Capability | Purpose | Min Support |
|-----------------|-------------------|---------|-------------|
| **Basic** (`subgroupBallot`, `subgroupElect`) | `shaderSubgroupVote` (VK 1.1 core) | Wave-level predication, quorum checks | All Vulkan 1.3 devices |
| **Vote** (`subgroupAll`, `subgroupAny`, `subgroupAllEqual`) | `shaderSubgroupVote` (VK 1.1 core) | Cross-lane boolean reduction | All Vulkan 1.3 devices |
| **Shuffle** (`subgroupShuffle`, `subgroupShuffleXor`, `subgroupShuffleUp/Down`) | `shaderSubgroupShuffle` (VK 1.1 core) | Lane-to-lane data exchange, reduction trees | All Vulkan 1.3 devices |
| **Arithmetic** (`subgroupAdd`, `subgroupMul`, `subgroupMin`, `subgroupMax`) | `shaderSubgroupArithmetic` (VK 1.1 core) | Wave-level prefix sum, inclusive/exclusive scan | All Vulkan 1.3 devices |
| **Clustered** (`subgroupClusteredAdd`, etc.) | `shaderSubgroupClustered` (VK 1.1 core) | Sub-wave reduction (e.g., quad-level ops) | All Vulkan 1.3 devices |
| **Quad** (`subgroupQuadBroadcast`, `subgroupQuadSwapHorizontal/Vertical/Diagonal`) | `shaderSubgroupQuad` (VK 1.1 core) | Quad-level derivatives, LOD selection fallback | All Vulkan 1.3 devices |

> All required subgroup features are Vulkan 1.1 core and therefore mandatory in Vulkan 1.3.
> The engine does NOT require subgroup size control (`VK_EXT_subgroup_size_control`) — it
> handles wave/warp size differences at the algorithm level.

### Wave / Warp Size Assumptions

GPU wave/warp size varies by vendor. The engine must handle both 32-wide and 64-wide waves
correctly, as the dispatch size may not evenly divide by the wave size.

| Vendor | Wave/Warp Size | Subgroup Size | Notes |
|--------|---------------|---------------|-------|
| NVIDIA (all architectures) | 32 threads | 32 | Warp size has been 32 since Tesla (2006) |
| AMD (GCN, RDNA, RDNA2, RDNA3) | 64 threads | 64 | Wave64 on all RDNA architectures |
| Intel Arc (Alchemist) | 32 threads | 32 | SIMD32 width, similar to NVIDIA |

**Engine policy for wave/warp divergence handling:**

```glsl
// Always query subgroup size — never hardcode 32 or 64
#extension GL_KHR_shader_subgroup_basic : require

layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

void main() {
    uint subgroupSize = gl_SubgroupSize;  // 32 on NVIDIA, 64 on AMD
    uint subgroupID   = gl_SubgroupID;    // unique per wave
    uint laneID       = gl_SubgroupInvocationID;

    // Dispatch N workgroups, each workgroup processes (256 / subgroupSize) waves.
    // Each wave processes one "chunk" of work corresponding to its subgroup size.
    // This ensures full wave occupancy regardless of vendor wave size.

    for (uint i = laneID; i < totalElements; i += subgroupSize) {
        // Each lane processes elements spaced by wave size
        ProcessElement(i);
    }
}
```

**Non-uniform control flow**: The engine avoids divergent branching within a wave where possible.
Performance-critical compute shaders (culling, light binning, visibility buffer resolve) are structured
to ensure all lanes in a wave follow the same control flow path for the majority of execution.

### GPU Timeline Precision

`VK_KHR_timeline_semaphore` (Vulkan 1.3 core) is used for GPU-CPU synchronization. The
timeline semaphore `value` type is `uint64_t` — effectively unlimited range.

| Requirement | Specification | Justification |
|-------------|---------------|---------------|
| Timeline semaphore | `uint64_t` monotonic counter | Vulkan 1.3 core. No wrap-around concern within a frame |
| Timestamp precision | `VkPhysicalDeviceLimits::timestampPeriod` (typically 1–20 ns) | GPU timestamps for profiling; engine converts to nanoseconds |
| Timestamp availability | `timestampValidBits` >= 48 bits (all Tier 1 GPUs) | Ensures no counter overflow within a profiling session |
| CPU-GPU timestamp correlation | `VkPhysicalDeviceLimits::timestampPeriod` + CPU QPC/TSC | Engine records paired CPU+GPU timestamps at frame boundaries for Tracy correlation |

**Tracy Profiler Integration** (Task 6, future):

- GPU timestamp queries are injected into command buffers at the start/end of each Tracy GPU zone.
- `vkGetCalibratedTimestampsEXT` (`VK_EXT_calibrated_timestamps`) is used to align GPU and CPU clock domains.
- Minimum timestamp precision for useful profiling: **10 ns** (100 MHz equivalent). All Tier 1 GPUs exceed this.

---

## 10. Platform-Specific Considerations (平台特定考量)

### Windows

Windows is the primary development and shipping platform. All Tier 1 GPUs are available as
discrete desktop or laptop GPUs.

| Requirement | Specification | Notes |
|-------------|---------------|-------|
| OS minimum | Windows 10 21H2+ (or Windows 11) | Vulkan 1.3 driver support requires WDDM 3.0+ for best results |
| NVIDIA driver | **545.84** or later (October 2023) | First driver with full Vulkan 1.3 conformance for all supported architectures (Pascal through Ada) |
| AMD driver | **23.7.1** or later (July 2023) | RDNA1+ Vulkan 1.3 conformance; Polaris (RX 580) also supported in 23.7.1+ |
| Intel Arc driver | **31.0.101.4577** or later (October 2023) | Alchemist Vulkan 1.3 conformance; Arc A380/A750 validated |
| WDDM version | WDDM 3.0 (Windows 11) / WDDM 2.7+ (Windows 10) | WDDM 3.0 enables hardware flip queue, reduced latency, better HDR support |
| GPU scheduling | Hardware-accelerated GPU scheduling (HAGS) recommended | Reduces driver CPU overhead, improves frame pacing. Not required |
| Vsync / present mode | `VK_PRESENT_MODE_FIFO_KHR` (default), `MAILBOX_KHR` (optional, user setting) | FIFO = standard vsync; MAILBOX = triple-buffer no-tear |
| Installer detection | Vulkan runtime must be present (GPU driver installs Vulkan loader) | No separate VulkanRT installer needed since driver-packaged runtimes in 2020+ |

**Multi-GPU (laptop)**: On laptops with integrated + discrete GPUs, the engine follows the device selection
priority described in §5 (discrete > integrated). On Windows, the discrete GPU may require `VK_KHR_win32_surface`
for proper presentation hand-off.

### Linux

Linux is a supported platform for development, CI, and (eventually) shipping. The Vulkan ecosystem
on Linux is split between Mesa open-source drivers and NVIDIA proprietary drivers.

| Requirement | Specification | Notes |
|-------------|---------------|-------|
| OS minimum | Ubuntu 22.04 LTS / equivalent kernel 5.15+ | Kernel 5.15+ includes necessary DRM/DRM_LEGACY for Vulkan WSI |
| **Mesa RADV** (AMD) | **23.1.0** or later (May 2023) | RADV is the default AMD Vulkan driver on Linux. Full Vulkan 1.3 conformance for RDNA1+. Polaris also supported |
| **Mesa ANV** (Intel) | **23.1.0** or later (May 2023) | ANV is the default Intel Vulkan driver. Arc Alchemist VK 1.3 support in 23.1+ |
| **NVIDIA proprietary** | **545.29** or later (October 2023) | NVIDIA's proprietary driver is required — Nouveau (open-source) does not support Vulkan 1.3 |
| Wayland | Supported via `VK_KHR_wayland_surface` | SDL3 handles Wayland vs X11 selection transparently |
| X11 | Supported via `VK_KHR_xlib_surface` or `VK_KHR_xcb_surface` | SDL3 abstracts the backend selection |
| VKD3D-Proton | NOT required (engine uses native Vulkan, not D3D12 translation) | Relevant only if users run the engine via Proton (unsupported) |

**Mesa vs. NVIDIA proprietary differences:**

| Aspect | Mesa RADV/ANV | NVIDIA Proprietary |
|--------|--------------|-------------------|
| Shader compiler | ACO (since Mesa 20.1, default for RADV) | NVIDIA's internal compiler (nvspv) |
| Ray tracing support | RADV: experimental (RT pipeline in Mesa 23.2+) | Stable (RT cores since Turing) |
| `VK_EXT_mesh_shader` | RADV: ✅ (Mesa 22.3+). ANV: ✅ (Mesa 23.1+) | ✅ (driver 545+) |
| Memory budget reporting | `VK_EXT_memory_budget`: ✅ | ✅ |
| Calibrated timestamps | `VK_EXT_calibrated_timestamps`: ✅ | ✅ |

**CI on Linux**: GitHub Actions `ubuntu-latest` runners use SwiftShader for RHI validation tests (§6). Mesa
software rendering (`llvmpipe` / `VK_DRIVER_FILES`) is used as an alternative CPU-based validation backend.

### Steam Deck

The Steam Deck is a specific target platform because of its fixed hardware specification, wide user
base, and single unified memory architecture.

| Specification | Value | Notes |
|---------------|-------|-------|
| APU | AMD Van Gogh (Aerith) | Custom AMD APU, Zen 2 CPU + RDNA2 GPU |
| GPU Architecture | RDNA2 | Supports Vulkan 1.3, Mesh Shaders, VRS, BDA, Descriptor Indexing |
| VRAM | 16 GB unified LPDDR5 | CPU + GPU share the same memory pool (unified memory architecture) |
| Available for GPU | ~8 GB (typical), up to 12 GB if CPU usage is low | OS reserves ~2 GB; remaining budget shared between CPU and GPU |
| Display | 1280x800 (16:10) | Below 1080p — reduces VRAM pressure significantly |
| Target Resolution | 800p native, or 720p upscaled with FSR | Engine's DRS can render at 540p–800p, upscaled to native panel |
| OS | SteamOS 3 (Arch-based Linux, immutable rootfs) | Mesa RADV driver, gamescope compositor |
| Vulkan Driver | Mesa RADV (SteamOS ships latest Mesa point releases) | Valve actively maintains RADV for Steam Deck |
| Mesh Shader | ✅ Supported via RADV | RDNA2 hardware supports VK_EXT_mesh_shader natively |
| VRS | ✅ Supported | RDNA2 VRS tier 2 (fragment shading rate attachment + pipeline state) |
| Tier Classification | **Tier 1** (full feature set) | All mandatory Tier 1 features are hardware + driver supported |

**Steam Deck-specific design decisions:**

- **800p primary target**: The 16:10 800p display is the primary resolution. Engine UI is laid out for 16:10 aspect ratio.
- **Unified memory advantage**: No CPU-GPU transfer overhead for buffers/textures. Resources allocated as `VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT` reside in the same physical LPDDR5 as CPU-accessible memory.
- **Battery/power budget**: Unlike desktop, the Steam Deck has a 15W TDP ceiling. The engine should support a "Steam Deck" quality preset that caps GPU clocks via `VK_EXT_pipeline_creation_feedback`-informed PSO selection and reduces the draw count.
- **FSR integration**: AMD FidelityFX Super Resolution 2.x (FSR2) is supported via Vulkan compute. The engine can render at 540p–600p and upscale to 800p with FSR2 when running demanding scenes.
- **Gamescope compositor**: Steam Deck uses Gamescope (a Wayland compositor) by default. The engine's Vulkan swapchain interacts with Gamescope via `VK_KHR_wayland_surface`. No special handling needed beyond standard Vulkan WSI.
- **Controls**: SDL3 handles Steam Deck's gamepad (exposed as a standard gamepad via SDL3 gamepad API). Touchscreen input is available as SDL3 touch events.
- **VRAM budget for Steam Deck**: The unified 16 GB means the engine can comfortably use 8–10 GB for GPU resources in most scenarios. The VRAM budget table from §7 for 1080p (3 GB) fits easily at 800p (approximately 1.8 GB — 800p has 62% of 1080p pixels).

---

## 被依赖

- `03a-rendering-rhi.md` (L2a-RHI) — RHI 初始化时查询 `GPUFeatureProfile` 决定启用哪些特性
- `03b-gpu-runtime.md` (L2b-GPU Runtime) — Bindless 表大小由 `maxBindlessSlots` 决定
- `03c-rendering-scene.md` (L5-Scene Renderer) — 几何管线路径由 `meshShading` 标志决定
- `28-testing.md` (Testing) — CI 矩阵和 GPU 要求由本文档定义
- `12-application.md` (L12-Application) — 启动时设备选择逻辑参考 `DetectGPUFeatureProfile`
