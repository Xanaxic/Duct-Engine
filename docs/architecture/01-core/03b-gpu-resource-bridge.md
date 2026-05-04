# L2b: GPU Resource Bridge

## 职责

GPU Resource Bridge 是 L2b 层模块，管理 GPU 侧资源生命周期（纹理、缓冲区、描述符分配），独立于 ECS 和资产管线。它提供上传队列、描述符分配、Bindless 表管理、管线缓存和 GPU 显存追踪——即时模式渲染（L2 RHI 用户）和 ECS 驱动的场景渲染（L5 Scene Renderer）所需的一切 GPU 资源基础设施。

**它不是资产系统**——不知道 `.ductbundle` 文件或 GUID。它管理 GPU 对象，不管理游戏概念。

**历史来源**：本模块继承自旧单体 Rendering 设计中的 GPU Resource Management 与 GPU Memory Budgeting 内容。旧单体 Rendering 文档已被 03a/03b/03c 拆分替代，后续实现以当前拆分文档为准。

> 当前实现状态（Phase 2 Batch 6）：代码中的 `GPUResourceBridge` 已落地同步 `UploadBuffer` 和 `UploadTexture2D` 路径。CPU-visible Buffer 直接调用 RHI `WriteBuffer`；GPU-only Buffer 使用临时 staging buffer 后调用 RHI `CopyBuffer`；Texture 上传使用 staging buffer + `CopyBufferToTexture`。`duct_gpu_upload` 是相邻的 L2b 胶水 target，依赖 Resource + GPU Bridge + RHI，将 `MeshResource` 上传为 `GpuMeshBuffers`，但不把 Resource 依赖引入 `duct_gpu_bridge`。异步 `JobSystem`/`Future` 上传队列、环形 staging、描述符池、Bindless 表、Pipeline Cache 和显存预算追踪仍是本文件定义的目标能力，尚未完全落地。

---

## 依赖

- `03a-rendering-rhi.md` (L2a-RHI) — 提供 `RHIDevice`、`RHIBuffer`、`RHITexture`、`RHIDescriptorSet`、`RHICommandList`、`RHISemaphore`、`RHIFence` 等底层抽象。GPU Bridge 在 RHI 之上构建，不直接调用 Vulkan API。
- `02-core-foundation.md` (L1) — 提供 `JobSystem`（异步上传任务调度）、`Memory Allocators`（Pool/TLSF 用于内部数据结构）、`Profiler`（Tracy 标记用于上传/分配耗时追踪）。

---

## 模块划分

### 0. GPU Upload Glue（当前 v0）

`duct_gpu_upload` 是与 GPU Resource Bridge 相邻的 L2b target，而不是 `duct_gpu_bridge` 内部子系统。它允许同时依赖 `duct_resource`、`duct_gpu_bridge` 和 `duct_rhi`，用于把已经解析好的 CPU resource 转换成 GPU buffer 资源。

- 当前入口：`GpuMeshBuffers`、`ValidateMeshForUpload()`、`UploadMeshBuffers()`、`DestroyMeshBuffers()`
- 当前范围：只支持 `MeshResource` → vertex/index buffer，不发 draw call，不拥有 Scene/Renderer 生命周期
- 所有权：`GpuMeshBuffers` 非拷贝、可 move；持有者必须在 RHI shutdown 前调用 `DestroyMeshBuffers()`
- 边界：`duct_gpu_bridge` 不 include Resource，`duct_resource` 不 include Rendering；两者通过 `duct_gpu_upload` 在上层胶水处汇合

### 1. Upload Queue（上传队列）

异步 Staging Buffer → GPU 传输系统。负责将 CPU 侧数据安全、高效地搬移到 GPU 侧。

- **环形 Staging 内存**：根据 `MaxFramesInFlight`（默认 2）分配 N 个 Staging Buffer 区段。每帧使用一个区段，帧结束时通过 Fence 回收。
- **Fence-per-Chunk 追踪**：每个上传批次关联一个 `RHIFence`。CPU 侧在写入新数据前必须等待对应 Fence 完成，避免覆盖 GPU 正在读取的内存。
- **内存对齐**：每次上传偏移量对齐到 `minMemoryMapAlignment`（Vulkan 规范要求），确保 `memcpy` 到映射内存的正确性。
- **JobSystem 集成**：`EnqueueUpload` 返回 `Future<void>`，上传任务在 JobSystem 工作线程上执行 `memcpy` 到 Staging 内存，主线程仅负责提交 Copy 命令。
- **Flush 语义**：`FlushPendingUploads()` 在每帧渲染线程同步点后调用，将累积的 Copy 命令提交至 Transfer Queue。

### 2. Descriptor Allocator（描述符分配器）

池化描述符集分配，支持多线程录制场景下的并发分配。

- **分级池策略**：
  - `GlobalPool`：长生命周期描述符（材质、Bindless 表），不按帧重置。
  - `FramePool`：每帧变化的描述符（Uniform Buffer 绑定），帧结束时 `vkResetDescriptorPool`，零分配开销。
- **Slab 分配器**：每种 `VkDescriptorType`（`UNIFORM_BUFFER`、`COMBINED_IMAGE_SAMPLER`、`STORAGE_BUFFER` 等）维护独立的 Slab。Slab 内部按固定大小分配，避免碎片。
- **空闲列表**：每个布局维护 `FreeList<DescriptorSet>`，释放时归还到对应布局的空闲列表，同帧内可复用。
- **线程安全**：分配/释放操作通过 per-thread `DescriptorPool` 实现无锁。跨线程共享的 GlobalPool 使用轻量自旋锁。

### 3. Bindless Table（无绑定描述符表）

中央 Bindless 描述符表，由本模块拥有。利用 `VK_EXT_descriptor_indexing` 实现海量纹理/Buffer 的直接索引访问。

- **插槽分配**：预分配巨大 `VkDescriptorSet`（默认 100,000 插槽），使用 `VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT` 允许空槽。
- **索引+代际**：`BindlessSlot { uint32_t index; uint32_t generation; }`。分配返回 index + generation，释放时 generation 递增。持有旧 generation 的引用可检测到悬空访问。
- **位图追踪**：使用 `Bitmap` 追踪已分配/空闲插槽，O(1) 分配和释放。
- **碎片整理**：显式 API `DefragmentBindlessTable()`，将高索引活跃资源移动到低索引空位，压缩表。此操作需要重写所有引用该表的 DescriptorSet 绑定——代价高昂，仅在加载屏幕等受控时机调用。
- **资源类型分区**：Texture / StorageImage / StorageBuffer 分区管理，每个分区独立分配，避免类型混排。

### 4. Pipeline Cache（管线缓存）

`VkPipelineCache` 的序列化/反序列化与预热管理。

- **Hash 算法**：结合 SPIR-V Hash、顶点布局、混合状态、深度状态、光栅化状态生成 128 位 Key。极低冲突概率。
- **磁盘持久化**：引擎关闭时调用 `vkGetPipelineCacheData` 将二进制数据写入 `cache/pipelines.bin`。路径与 VFS 分离——管线缓存是引擎内部数据，不是用户可见资产。
- **启动预热**：加载管线缓存后，后台线程根据历史使用统计预热高频 PSO，减少运行时卡顿。
- **版本控制**：缓存文件头部包含引擎版本号和 Shader 编译器版本号。版本不匹配时自动丢弃旧缓存，避免使用不兼容的管线数据。

### 5. GPU Memory Tracker（GPU 显存追踪）

基于 VMA 的显存预算管理与 OOM 防护。

- **堆级预算**：追踪 `VkMemoryHeap` 级别的使用量（device-local、host-visible 等）。每帧查询 `vkGetPhysicalDeviceMemoryProperties2` 获取可用预算。
- **分级阈值**：
  - 70%：正常，无动作。
  - 80%：发出 `EvictionSignal`，通知上层模块释放低优先级资源（如低分辨率 Mipmap）。
  - 90%：发出 `CriticalEvictionSignal`，强制释放非活跃资源。
- **协作式驱逐**：GPU Bridge 仅发出信号，不直接释放资源。上层模块（Resource System）监听信号并决定释放哪些资产。这避免了 L2b→L4 的依赖倒置。
- **Tracy 集成**：每帧上报各堆的使用量和预算到 Tracy Profiler，支持实时显存监控覆盖层。

---

## 接口

```cpp
namespace duct::gpu {

// ---- 上传队列 ----

struct UploadRequest {
    RHIBuffer* dst;       // 目标 Buffer（RHI 对象，非资产句柄）
    uint32_t   offset;    // 目标偏移
    const void* data;     // 源数据指针（调用方保证生命周期至 Future 完成）
    size_t      size;     // 数据大小
};

struct TextureUploadRequest {
    RHITexture* dst;           // 目标纹理
    uint32_t    mipLevel;      // 目标 Mip 层级
    uint32_t    arrayLayer;    // 目标数组层
    uint32_t    offsetX, offsetY; // 区域偏移
    uint32_t    width, height;    // 区域大小
    const void* data;
    size_t      rowPitch;      // 行步长
};

// ---- Bindless ----

enum class BindlessResourceType : uint8_t {
    Texture,        // COMBINED_IMAGE_SAMPLER
    StorageImage,   // STORAGE_IMAGE
    StorageBuffer,  // STORAGE_BUFFER
};

struct BindlessSlot {
    uint32_t index;      // 描述符表中的索引
    uint32_t generation; // 代际号，用于悬空检测
};

// ---- 显存追踪 ----

enum class HeapType : uint8_t {
    DeviceLocal,     // VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
    HostVisible,     // VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
    HostCoherent,    // VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
};

struct MemoryBudget {
    size_t usedBytes;
    size_t totalBytes;
    float  utilization;  // usedBytes / totalBytes
};

struct EvictionSignal {
    HeapType heap;
    size_t   targetFreeBytes;  // 建议释放的字节数
    bool     isCritical;       // 是否为紧急驱逐
};

// ---- 主接口 ----

class GPUResourceBridge {
public:
    // 当前实现入口（Phase 1 中间态）：
    // static auto Create(RHIDevice& device) -> Result<std::unique_ptr<GPUResourceBridge>>;
    // auto UploadBuffer(const UploadRequest& req) -> Result<void>;

    // 生命周期（全局单例，由引擎启动/关闭调用）
    static auto Init(RHIDevice& device, JobSystem& jobs) -> Result<GPUResourceBridge>;
    static auto Shutdown() -> void;

    // ---- Upload Queue ----
    auto EnqueueUpload(UploadRequest req) -> Future<void>;
    auto EnqueueTextureUpload(TextureUploadRequest req) -> Future<void>;
    auto FlushPendingUploads() -> void;  // 每帧渲染线程同步后调用

    // ---- Descriptor Allocator ----
    auto AllocateDescriptorSet(const RHIDescriptorLayout& layout) -> Result<RHIDescriptorSet*>;
    auto FreeDescriptorSet(RHIDescriptorSet* set) -> void;
    auto ResetFramePools() -> void;  // 每帧开始时调用

    // ---- Bindless Table ----
    auto AllocateBindlessSlot(BindlessResourceType type, const RHIDescriptorInfo& info) -> Result<BindlessSlot>;
    auto UpdateBindlessSlot(BindlessSlot slot, const RHIDescriptorInfo& info) -> void;
    auto FreeBindlessSlot(BindlessSlot slot) -> void;
    auto GetBindlessDescriptorSet() -> RHIDescriptorSet*;  // 绑定到管线用
    auto DefragmentBindlessTable() -> void;  // 显式碎片整理，仅在受控时机调用

    // ---- Pipeline Cache ----
    auto GetPipelineCache() -> VkPipelineCache;
    auto SavePipelineCache(const Path& diskPath) -> void;   // 引擎关闭时调用
    auto LoadPipelineCache(const Path& diskPath) -> void;   // 引擎启动时调用
    auto WarmPipelineCache(Span<const GraphicsPipelineDesc> frequentPSOs) -> void;  // 后台预热

    // ---- GPU Memory Tracker ----
    auto GetMemoryBudget(HeapType heap) -> MemoryBudget;
    auto SetEvictionCallback(Function<void(EvictionSignal)> callback) -> void;  // 上层注册驱逐回调
};

} // namespace duct::gpu
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Bindless 表由 GPU Bridge 拥有，而非 RHI 或 Resource | RHI 不知道资源身份（仅操作原始描述符）；Resource 不知道 GPU 侧分配。Bridge 在 L2b 是自然拥有者——它既理解描述符语义，又管理 GPU 侧生命周期 |
| 上传队列使用环形 Staging 内存 | 避免每帧分配；Fence-per-Chunk 最小化 GPU 停顿。环形缓冲与 `MaxFramesInFlight` 对齐，保证 CPU 永远不会覆盖 GPU 正在读取的帧 |
| 管线缓存磁盘路径与 VFS 分离 | 管线缓存是引擎内部数据（二进制、平台相关、不可手动编辑），不是用户可见资产。`cache/pipelines.bin` 路径独立于 `vfs://` 资产系统 |
| Bindless 碎片整理是显式的，非自动 | 整理需要重写所有引用该表的 DescriptorSet 绑定——代价极高。自动触发可能在关键帧造成卡顿。API 暴露为显式调用，仅在加载屏幕等受控时机使用 |
| GPU 显存驱逐是协作式（信号模式），非强制 | 强制驱逐需要 Resource System 追踪每个资产的 GPU 驻留状态——这会跨越 L2b→L4 边界，违反层级原则。信号模式让 L2b 保持独立，上层自行决定释放策略 |
| 描述符分配器按类型 Slab 分配 | 每种 `VkDescriptorType` 独立 Slab 避免了不同大小描述符混排导致的碎片。空闲列表最大化同帧内复用，减少 `vkAllocateDescriptorSets` 调用 |

---

## 被依赖

- **L5-Scene Renderer**（`03c-rendering-scene.md`）— 材质描述符绑定通过 Bindless Table 分配纹理插槽；管线创建通过 Pipeline Cache 加速；场景数据上传通过 Upload Queue。
- **L4-Resource**（`06-resource.md`）— 资源系统在加载纹理/网格后，调用 GPU Bridge 的 Upload Queue 将数据搬移到 GPU；加载完成后通过 Bindless Table 注册纹理插槽。
- **L11-Editor**（`11-editor.md`）— 编辑器调试视图使用 Bindless Table 直接索引纹理进行预览；Profiler 覆盖层使用 Memory Tracker 数据。
- **L6-Physics**（`07-physics.md`）— 物理调试绘制（Debug Draw）使用 Upload Queue 上传线段/三角形数据到 GPU Storage Buffer。

---

## 与 Rendering 拆分文档的关系

本模块承接旧单体 Rendering 设计中的以下概念，并在拆分后的 L2b 边界内独立定义：

| 原位置 | 内容 | 本文档对应 |
|--------|------|-----------|
| Section 6.1 DescriptorAllocator | 分级分配、空闲列表、按帧重置 | 模块 2: Descriptor Allocator |
| Section 6.2 PipelineCache | Hash 算法、持久化、异步预热 | 模块 4: Pipeline Cache |
| Section 6.3 UploadRingBuffer | 多帧缓冲、Fence 同步、内存对齐 | 模块 1: Upload Queue |
| Section 6.4 GPUAllocator | VMA 自定义池、预算跟踪、专用分配 | 模块 5: GPU Memory Tracker |
| Section 6.5 BindlessManager | 插槽分配、索引回收、碎片整理 | 模块 3: Bindless Table |
| Section 26 GPU Memory Budgeting | 预算查询、分级卸载、碎片整理 | 模块 5: GPU Memory Tracker |

RHI、Frame Graph、Shader System 的底层机制归属 `03a-rendering-rhi.md`；PBR/Lighting/GPU-Driven Pipeline 归属 `03c-rendering-scene.md`。RHI 的 `RHIDevice::AllocateDescriptorSet` 是底层原语，本模块的 Descriptor Allocator 在其之上构建池化策略。
