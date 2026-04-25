> **⚠ DEPRECATED — 本文档已被拆分为三个模块：**
> - **L2a RHI & Frame Graph** → `01-core/03a-rendering-rhi.md` （Vulkan 抽象层、Frame Graph 核心、Shader 系统）
> - **L2b GPU Resource Bridge** → `01-core/03b-gpu-resource-bridge.md` （GPU 资源生命周期、上传队列、描述符分配、Bindless 表）
> - **L4 Scene Renderer** → `01-core/03c-rendering-scene.md` （PBR 渲染、光照、后处理、GPU Culling）
>
> 拆分原因：原文档混淆了 L2（纯 RHI，无 ECS/Resource 依赖）和 L4（场景渲染，依赖 ECS+Resource+Scene）。详见 `00-overview.md` 更新后的层堆栈。
>
> 本文档保留作为历史参考，不再更新。

# L2: Rendering (Vulkan) [DEPRECATED]

## 职责

引擎的渲染子系统，基于 Vulkan 1.3 实现。从 RHI 抽象层到上层 PBR 光照管线，提供完整的实时 3D 渲染能力。**不包含**窗口创建（由 L0 负责）和场景管理（由 L5 负责）。

## 依赖

- `01-platform.md` , 获取窗口 native handle 创建 VkSurface，处理窗口事件（Resize）。
- `02-core-foundation.md` , 使用 Math 库进行矩阵运算，Memory 库进行内存分配，Profiler 进行性能标记，Threading 进行多线程录制。
- `04-ecs.md` , 渲染组件（MeshRenderer, Light）的数据来源。
- `06-resource.md` , 纹理、模型、Shader 资源的加载与生命周期管理。

---

## 模块划分

### 1. RHI (Rendering Hardware Interface)

**RHI 不是"封装 Vulkan"** , 它是渲染概念的抽象层。RHI 只提供"机制"，不关心"画什么"。Duct Engine 的 RHI 旨在屏蔽底层 API 的复杂性，同时保留 Vulkan 的高性能特性。

#### 核心抽象

| RHI 概念 | 设计 | 对应 Vulkan |
|----------|------|------------|
| `RHIDevice` | 物理设备+逻辑设备+Queue 族 | VkPhysicalDevice + VkDevice |
| `RHIBuffer` | 线性数据缓冲区（含 staging） | VkBuffer + VMA |
| `RHITexture` | 1D/2D/3D/Cube 纹理（含 image view） | VkImage + VkImageView |
| `RHISampler` | 采样器状态 | VkSampler |
| `RHIShader` | 编译后的着色器模块 | VkShaderModule |
| `RHIPipeline` | 图形/计算管线状态对象 | VkPipeline (PSO) |
| `RHIDescriptorLayout` | 描述符集合布局 | VkDescriptorSetLayout |
| `RHIDescriptorSet` | 描述符集合实例 | VkDescriptorSet |
| `RHICommandList` | 命令录制与提交 | VkCommandBuffer 封装 |
| `RHISwapchain` | 交换链（多个 backbuffer） | VkSwapchainKHR |
| `RHIRenderPass` | 渲染通道（attachment 描述） | VkRenderPass / DynamicRendering |
| `RHIFramebuffer` | 帧缓冲（attachments 集合） | VkFramebuffer |
| `RHIFence` | GPU→CPU 同步 | VkFence |
| `RHISemaphore` | GPU↔GPU 同步（含 timeline） | VkSemaphore + Timeline |

#### 1.1 队列系统 (Queue System)
- **多队列并发架构**：
    - **Graphics Queue**：负责主要的渲染任务，包括几何阶段、光照阶段和后处理。支持图形、计算和传输操作。
    - **Compute Queue**：独立于图形队列，用于异步计算任务。通过 `VK_QUEUE_COMPUTE_BIT` 识别。适用于物理模拟、遮挡剔除、光照剔除等。
    - **Transfer Queue**：专用数据传输队列，用于后台资源上传，支持 `VK_QUEUE_TRANSFER_BIT`。优化了 DMA 传输，不占用图形计算资源。
- **异步计算调度 (Async Compute Scheduling)**：
    - 利用 `Timeline Semaphores` 实现精细的跨队列同步。
    - 场景剔除（Culling）和物理模拟（Physics）在 Compute Queue 上运行，其结果通过信号量通知 Graphics Queue。
    - 调度器确保计算任务在渲染任务需要结果前完成，最大化 GPU 利用率。
- **传输队列流送 (Streaming)**：
    - 资源系统（L6）请求加载纹理时，RHI 分配 Staging Buffer 并提交至 Transfer Queue。
    - 传输完成后，触发回调通知资源系统资源已就绪。
    - 支持优先级调度，关键资源（如玩家周围的纹理）优先上传。

#### 1.2 交换链管理 (Swapchain Management)
- **三重缓冲 (Triple Buffering)**：
    - 维持三个 Image 实例，允许 CPU 在 GPU 渲染前一帧的同时录制下一帧，最大化帧率。
    - 解决了双重缓冲在 VSync 开启时的性能瓶颈。
- **呈现模式 (Present Modes)**：
    - `VK_PRESENT_MODE_MAILBOX_KHR`：首选模式，低延迟且无撕裂。类似于三重缓冲。
    - `VK_PRESENT_MODE_FIFO_KHR`：强制垂直同步，作为回退方案。保证不撕裂，但可能增加延迟。
    - `VK_PRESENT_MODE_IMMEDIATE_KHR`：禁用同步，用于性能测试。可能产生撕裂。
- **表面格式与色彩空间**：
    - 优先选择 `VK_FORMAT_B8G8R8A8_SRGB` 配合 `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`。
    - 对于 HDR，支持 `VK_FORMAT_R16G16B16A16_SFLOAT` 配合 `VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT`。
- **调整大小流程 (Resize Flow)**：
    1. 监听 SDL3 窗口大小改变事件。
    2. 等待当前所有 GPU 任务完成（`vkDeviceWaitIdle`）。
    3. 销毁旧的 `VkSwapchainKHR` 和关联的 `VkImageView`。
    4. 获取新的窗口 Surface 能力。
    5. 根据新的窗口尺寸重建交换链。
    6. 通知 Frame Graph 更新所有依赖交换链尺寸的瞬时资源（如深度缓冲、GBuffer）。

#### 1.3 资源创建 API (Resource Creation)
- **RHIBuffer 详细参数**：
    - `Usage`：`VERTEX_BUFFER`, `INDEX_BUFFER`, `UNIFORM_BUFFER`, `STORAGE_BUFFER`, `INDIRECT_BUFFER`, `TRANSFER_SRC`, `TRANSFER_DST`。
    - `MemoryUsage`：
        - `GPU_ONLY`：最快访问，不可由 CPU 直接访问。
        - `CPU_TO_GPU`：用于频繁更新的数据（如 Uniforms），支持内存映射。
        - `GPU_TO_CPU`：用于回读数据（如截图、计算结果）。
- **RHITexture 详细参数**：
    - `Format`：`R8G8B8A8_UNORM`, `R16G16B16A16_SFLOAT`, `D32_SFLOAT` 等。
    - `Type`：`TYPE_1D`, `TYPE_2D`, `TYPE_3D`, `TYPE_CUBE`, `TYPE_2D_ARRAY`。
    - `Samples`：支持 MSAA (1x, 2x, 4x, 8x)。
    - `InitialData`：支持在创建时传入数据指针，RHI 内部自动处理 Staging 和 Copy。

#### 1.4 资源转换与屏障 (Resource Transitions & Barriers)
- **自动状态管理**：
    - RHI 内部维护 `ResourceState` 结构体，记录每个资源的 `Layout` 和 `AccessMask`。
    - 当 `RHICommandList` 录制时，如果发现资源当前状态与所需状态不符，自动插入 `PipelineBarrier`。
- **屏障批处理 (Barrier Batching)**：
    - 避免频繁调用 `vkCmdPipelineBarrier`。在 Pass 开始前，将所有需要的转换收集到一个数组中一次性提交。
    - 减少了驱动程序的上下文切换开销。
- **RAW 危险检测**：
    - 针对 Storage Buffer 的读写操作，自动插入 `VK_ACCESS_SHADER_WRITE_BIT` 到 `VK_ACCESS_SHADER_READ_BIT` 的屏障。
    - 确保计算着色器的写入结果对后续读取可见。

#### 1.5 描述符管理 (Descriptor Management)
- **布局缓存 (Layout Cache)**：
    - 使用 `std::unordered_map` 存储 `VkDescriptorSetLayout`，Key 为 Shader 反射出的绑定信息。
    - 避免重复创建相同的布局对象。
- **池化分配策略**：
    - `DescriptorAllocator` 维护多个 `VkDescriptorPool`。
    - 每个池预分配一定数量的描述符集。
    - 每一帧开始时，重置用于动态数据的池，实现零分配开销。
- **无绑定设计 (Bindless)**：
    - 利用 `VK_EXT_descriptor_indexing` 扩展。
    - 预分配一个巨大的 `DescriptorSet`（如 100,000 个插槽）。
    - 使用 `VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT` 允许插槽为空。
    - 纹理加载后，在全局表中分配一个索引，Shader 通过该索引直接访问。
    - 极大地简化了材质系统的实现，消除了每物体绑定纹理的开销。

#### 1.6 管线状态对象 (PSO)
- **PSO 状态封装**：
    - `RasterizationState`：剔除模式（None, Front, Back）、多边形模式（Fill, Line）、线宽。
    - `DepthStencilState`：深度测试开关、深度写入、比较函数（Less, Equal, etc.）。
    - `BlendState`：混合因子、混合操作、颜色掩码。
    - `MultisampleState`：采样数、Alpha-to-Coverage 开关。
- **特化常量 (Specialization Constants)**：
    - 允许在创建管线时注入常量值（如最大光源数、是否开启阴影）。
    - 驱动程序在编译时根据常量值进行分支优化 and 死代码剔除。
- **管线缓存序列化**：
    - 引擎关闭时，调用 `vkGetPipelineCacheData` 将二进制数据存入磁盘。
    - 下次启动时加载，显著缩短 Shader 编译时间，减少游戏启动时的卡顿。

#### 1.7 命令录制 (Command Recording)
- **命令池管理**：
    - `CommandPool` 按线程和队列族分配。
    - 录制前调用 `vkResetCommandPool`，避免内存碎片。
- **二级命令缓冲应用**：
    - 在渲染大规模场景时，将物体按空间区域分配给不同线程。
    - 每个线程录制一个 Secondary Command Buffer。
    - 主线程最后通过 `vkCmdExecuteCommands` 统一提交。
    - 充分利用多核 CPU 性能。

#### 1.8 同步机制 (Synchronization)
- **时间轴信号量 (Timeline Semaphores)**：
    - 统一了 Fence 和 Semaphore 的功能。
    - 支持 `Wait` 和 `Signal` 操作，可以跨队列甚至跨进程同步。
    - 允许 CPU 等待 GPU 到达特定的进度值。
- **帧延迟控制算法**：
    - 确保 CPU 不会领先 GPU 太多，防止输入延迟过大。
    - 通常限制在 2 帧以内。
- **提交批处理**：
    - 将多个 `RHICommandList` 的提交合并为一个 `VkSubmitInfo`。
    - 减少了系统调用次数，提升了提交效率。

#### 1.9 调试支持 (Debug Support)
- **验证层策略**：
    - Debug 模式：开启 `VK_LAYER_KHRONOS_validation`，开启 GPU-Assisted Validation。
    - 捕获内存泄漏、非法状态转换、描述符绑定错误等。
- **对象命名与标记**：
    - 通过 `VK_EXT_debug_utils` 为所有 Vulkan 对象设置名称。
    - 在命令流中插入 `vkCmdBeginDebugUtilsLabelEXT` 标记 Pass 边界。
    - 在 RenderDoc 中可以清晰地看到每一帧的执行结构。

---

### 2. Frame Graph

**Frame Graph 是渲染的编排核心** , 声明每个 Pass 的输入/输出资源，自动处理资源生命周期、Barrier 插入和内存别名。

#### 2.1 编译流程 (Compilation Process)
1. **Setup 阶段**：
    - 每个 Pass 注册其所需的资源。
    - `builder.Read(resourceHandle)`：声明读取。
    - `builder.Write(resourceHandle)`：声明写入。
    - `builder.Create(resourceDesc)`：声明创建新资源。
2. **依赖图构建**：
    - 基于资源读写关系构建有向无环图 (DAG)。
    - 节点为 Pass，边为资源流向。
3. **拓扑排序**：
    - 确定 Pass 的执行顺序。
    - 识别并剔除未被引用的孤立 Pass（Culling）。
4. **生命周期分析**：
    - 计算每个资源的第一个使用 Pass 和最后一个使用 Pass。
    - 确定资源的物理分配时机。
5. **内存别名计算**：
    - 基于生命周期区间，将不重叠的资源分配到同一块物理内存偏移上。

#### 2.2 资源句柄 (Resource Handles)
- **虚拟资源 (Virtual Resources)**：
    - Frame Graph 中使用的句柄不直接对应 `RHITexture`。
    - 只有在执行阶段，Frame Graph 才会从池中分配真实的 RHI 对象并绑定到句柄。
- **瞬时资源 (Transient)**：
    - 仅在单帧内有效的资源，由 Frame Graph 自动管理内存。
- **持久资源 (Persistent)**：
    - 跨帧存在的资源（如历史帧、阴影贴图），需手动管理生命周期。
- **资源版本化**：
    - 每次写入资源都会产生一个新版本，确保依赖关系的正确性。

#### 2.3 Pass 声明细节
- **RenderPass 属性**：
    - `Name`：调试名称。
    - `Type`：`Graphics`, `Compute`, `AsyncCompute`。
    - `ExecuteCallback`：包含实际录制逻辑的 Lambda 或函数对象。
- **附件操作**：
    - `LoadOp`：`CLEAR` (清空), `LOAD` (保留旧内容), `DONT_CARE` (不关心)。
    - `StoreOp`：`STORE` (保存结果), `DONT_CARE` (丢弃结果)。
- **异步计算标记**：
    - 标记 Pass 是否可以在 Compute Queue 上异步执行。

#### 2.4 内存别名算法 (Memory Aliasing)
- **区间图着色算法**：
    - 将资源视为节点，如果两个资源的生命周期重叠，则在它们之间连线。
    - 目标是给节点着色（分配内存块），使得相邻节点颜色不同。
- **显存节省**：
    - 在复杂的后处理管线中，通过内存别名可以节省 40%-60% 的临时纹理显存。
- **VMA 虚拟分配**：
    - 利用 VMA 的虚拟分配功能，在大的物理内存块上进行子分配。

#### 2.5 屏障自动生成 (Automatic Barrier Generation)
- **状态机跟踪**：
    - Frame Graph 维护每个资源的全局状态。
    - 在 Pass 切换时，对比当前状态与 Pass 所需状态，自动生成 `VkImageMemoryBarrier`。
- **布局转换优化**：
    - 尽量将转换合并到 `VkRenderPass` 的 `initialLayout` 和 `finalLayout` 中。
- **队列所有权转移**：
    - 在 Graphics 和 Compute 队列交替访问资源时，自动插入 Release/Acquire 屏障。

#### 2.6 执行与录制 (Execution)
- **动态渲染集成**：
    - 使用 `vkCmdBeginRendering` 替代复杂的 RenderPass 对象。
    - Frame Graph 自动填充 `VkRenderingInfo` 结构体。
- **命令流顺序**：
    - 按拓扑排序后的顺序调用 Pass 的执行回调。

#### 2.7 缓存机制 (Caching)
- **结构 Hash**：
    - 对所有 Pass 的输入输出关系进行 Hash。
    - 如果 Hash 未变，跳过耗时的编译阶段。
- **失效触发**：
    - 当窗口缩放、管线变更或 Pass 逻辑改变时，触发重新编译。

---

### 3. GPU-Driven Rendering Pipeline

**Duct Engine 采用前瞻性的 GPU 驱动管线** , 旨在消除 CPU 瓶颈并支持海量几何体。

#### 3.1 可见性缓冲 (Visibility Buffer)
- **设计初衷**：
    - 传统的 G-Buffer 包含 BaseColor, Normal, Roughness 等多个大纹理，带宽开销巨大。
    - Visibility Buffer 只存储几何信息，将材质计算推迟到解析阶段。
- **数据格式**：
    - `R32_UINT`：高 10 位存储 `InstanceID`，低 22 位存储 `PrimitiveID`。
- **解析算法**：
    1. 读取像素对应的 ID。
    2. 从全局 Buffer 检索顶点索引。
    3. 读取三个顶点的属性。
    4. 使用重心坐标插值得到像素点的法线、UV 等。
- **优势**：
    - 极大地减少了过度绘制（Overdraw）。
    - 材质计算只针对最终可见像素。
    - 适合处理极高复杂度的几何体。

#### 3.2 材质解析与纹理数组
- **Bindless 访问**：
    - 解析 Pass 绑定一个包含所有纹理的全局 Descriptor Set。
    - 通过 `MaterialID` 索引到纹理索引表，再通过索引采样。
- **纹理过滤**：
    - 支持各向异性过滤和高质量 Mipmap 采样。

#### 3.3 Mesh Shading (VK_EXT_mesh_shader)
- **Meshlet 结构**：
    - 每个 Meshlet 包含顶点索引、三角形索引和包围球信息。
    - 预处理阶段将 Mesh 划分为 Meshlets。
- **Task Shader 逻辑**：
    - 执行视锥体剔除。
    - 执行背面剔除。
    - 执行遮挡剔除（基于上一帧的 H-Z Buffer）。
    - 决定当前 Meshlet 是否需要分发给 Mesh Shader。
- **Mesh Shader 逻辑**：
    - 快速生成顶点和三角形数据，直接送入光栅化器。
    - 替代了传统的 Vertex/Geometry Shader 阶段。

#### 3.4 GPU 剔除 (GPU Culling)
- **两阶段剔除**：
    1. **粗粒度剔除**：Compute Shader 对 Instance 进行剔除，生成可见 Instance 列表。
    2. **细粒度剔除**：Task Shader 对 Meshlet 进行剔除。
- **H-Z Buffer 遮挡剔除**：
    - 使用上一帧的深度图生成 Hierarchical Z-Buffer。
    - 在当前帧进行遮挡测试。
- **间接绘制 (Draw Indirect)**：
    - CPU 只发出一个 `vkCmdDrawMeshTasksIndirectEXT` 调用。
    - 所有的绘制参数（数量、偏移）都由 GPU 在剔除阶段动态生成。

---

### 4. PBR Material System

**工作流**：Metallic-Roughness（与 glTF 兼容）。

#### 4.1 Shader 变体表 (Shader Permutation Table)
| 变体宏 | 描述 | 影响 |
|--------|------|------|
| `USE_ALBEDO_MAP` | 是否使用基础色贴图 | 采样开销 |
| `USE_NORMAL_MAP` | 是否使用法线贴图 | 切线空间计算 |
| `USE_ORM_MAP` | 是否使用组合的 ORM 贴图 | 采样合并 |
| `ALPHA_CUTOFF` | 是否开启 Alpha 裁剪 | 丢弃像素逻辑 |
| `DOUBLE_SIDED` | 是否双面渲染 | 法线翻转 |
| `SKINNING` | 是否支持骨骼动画 | 顶点变换逻辑 |
| `CLEAR_COAT` | 是否支持清漆层 | 额外的镜面反射计算 |

#### 4.2 材质模板注册 (MaterialType Registry)
- **模板定义**：
    - 包含 Shader 源码路径、默认参数值、渲染状态（混合、深度）。
- **预定义模板**：
    - `StandardPBR`：通用金属/绝缘体模型。
    - `Unlit`：不受光模型，用于特效或 UI。
    - `Glass` : 折射与透明混合模型。
    - `Skin` : 次表面散射 (SSS) 简化模型。
- **注册表管理**：
    - `MaterialSystem` 维护一个全局模板表。
    - 资源加载器根据材质文件的 `type` 字段匹配模板。

#### 4.3 混合与 LOD (Blending & LOD)
- **透明度排序**：
    - 透明物体不进入 Visibility Buffer，而是使用传统的 Forward 渲染。
    - 按照从后往前的顺序进行绘制。
- **LOD 切换**：
    - 结合 `05-scene-world.md` 的 LOD 系统。
    - 远距离物体切换到简化 Shader（如禁用复杂的 ClearCoat 计算）。
- **抖动混合 (Dithered Blending)**：
    - 用于透明物体排序或 LOD 切换时的平滑过渡。

#### 4.4 渲染状态控制
- **双面渲染 (Double-sided)**：
    - 自动处理背面法线翻转。
- **Alpha-to-Coverage**：
    - 解决植被叶片在开启 MSAA 时的锯齿问题。
    - 将 Alpha 值映射到多重采样掩码。

#### 4.5 GPU 数据布局
```cpp
// 存储在 GPU 上的材质常量
struct GPU_MaterialData {
    vec4 baseColor;
    float metallic;
    float roughness;
    float emissiveIntensity;
    float alphaCutoff;
    uint textureIndices[8]; // 0:Albedo, 1:Normal, 2:ORM, 3:Emissive...
    uint flags;
    uint padding[2];
};
```

#### 4.6 实例管理 (Instance Management)
- **引用计数**：
    - 多个物体共享同一个 `MaterialInstance` 时，仅占用一份显存。
- **动态更新**：
    - 支持在运行时通过脚本修改材质参数（如改变颜色），系统自动标记为 Dirty 并同步。
- **句柄化设计**：
    - 用户持有 `MaterialHandle`，内部通过引用计数管理。

---

### 5. Lighting

#### 5.1 基于图像的光照 (IBL)
- **预处理管线**：
    1. **环境映射**：将等距柱状投影 (Equirectangular) HDR 转换为 Cubemap。
    2. **辐照度图 (Irradiance Map)**：对环境图进行漫反射卷积（Diffuse Convolution）。
    3. **预过滤环境图 (Prefiltered Env Map)**：生成不同粗糙度等级的镜面反射图。
    4. **BRDF LUT**：预计算 2D 查找表（NdotV × Roughness），存储 Schlick 近似项。
- **辐照度计算**：
    - 使用蒙特卡洛积分对环境图进行采样。
    - 结果存储在 32x32 的小 Cubemap 中。
- **镜面反射预过滤**：
    - 使用不同的粗糙度作为卷积核。
    - 存储在带 Mipmap 的 Cubemap 中，Mip 0 对应粗糙度 0。

#### 5.2 级联阴影映射 (CSM)
- **级联划分算法**：
    - `split[i] = lambda * near * (far/near)^(i/count) + (1-lambda) * (near + (far-near)*i/count)`。
    - 平衡了近处的高精度和远处的覆盖范围。
- **稳定阴影 (Stable CSM)**：
    - 将阴影相机的移动步长对齐到阴影贴图的像素大小，消除相机移动时的闪烁。
- **视锥拟合**：
    - 自动计算每个级联的最紧凑包围盒，减少阴影贴图浪费。
- **软阴影**：
    - 支持 PCF (Percentage Closer Filtering) 和 PCSS (Percentage Closer Soft Shadows) 实现接触硬化效果。

#### 5.3 点光源阴影 (Point Light Shadows)
- **全向阴影**：
    - 使用 Cube Shadow Map 或双抛物线映射 (Dual-paraboloid mapping)。
- **双抛物线映射**：
    - 相比 Cube Map 需要 6 次绘制，双抛物线只需要 2 次绘制。
    - 缺点是边缘有畸变，适用于远距离或次要光源。
- **阴影图集 (Shadow Atlas)**：
    - 将所有点光源阴影打包进一个大的纹理图集，支持动态分配空间。

#### 5.4 光照探针系统 (Light Probe System)
- **球谐函数 (SH)**：
    - 使用 3 阶 SH（9 个系数）存储低频环境光。
- **探针放置**：
    - 编辑器中手动放置或按网格自动生成。
- **探针体积 (Probe Volume)**：
    - 在空间中生成网格化的探针，支持三线性插值。
- **实时混合**：
    - 支持静态烘焙探针与动态光源的平滑混合。

#### 5.5 大气散射 (Sky & Atmosphere)
- **物理模型**：
    - 基于 Rayleigh 和 Mie 散射理论。
- **Rayleigh 散射**：导致天空呈现蓝色。
- **Mie 散射**：导致太阳周围出现光晕。
- **预计算 LUT**：
    - 生成透射率 (Transmittance)、多重散射 (Multiple Scattering) 和天空视图 (Sky View) 查找表。
- **大气透视 (Aerial Perspective)**：
    - 根据距离自动计算空气雾效和颜色偏移。

---

### 6. GPU Resource Management

#### 6.1 描述符分配器 (DescriptorAllocator)
- **分级分配**：
    - `GlobalPool`：用于长生命周期的描述符.
    - `FramePool`：用于每帧重置的描述符.
- **空闲列表 (Free List)**：
    - 维护每个布局的可用描述符集.
- **按帧重置**：
    - 对于每帧变化的描述符（如 Uniform Buffer），使用环形分配并在帧结束时重置.

#### 6.2 管线缓存 (PipelineCache)
- **Hash 算法**：
    - 结合 Shader SPIR-V Hash、顶点布局、混合状态、深度状态生成唯一 Key.
- **Hash 冲突处理**：
    - 使用 128 位 Hash 确保极低的冲突概率.
- **持久化存储**：
    - 将 `VkPipelineCache` 数据保存至 `cache/pipelines.bin`.
- **异步加载**：
    - 在游戏启动时，后台线程预热常用的 PSO.

#### 6.3 上传环形缓冲区 (UploadRingBuffer)
- **多帧缓冲**：
    - 根据 `MaxFramesInFlight` 分配 N 个缓冲区.
- **同步 Fence**：
    - 使用 Fence 确保 CPU 不会覆盖 GPU 正在读取的内存.
- **内存对齐**：
    - 确保每次上传的偏移量符合硬件 of `minMemoryMapAlignment`.

#### 6.4 GPU 分配器 (GPUAllocator)
- **VMA 自定义池**：
    - 为 Render Targets、Buffers、Textures 分别创建专用内存池.
- **预算跟踪**：
    - 实时监控显存使用情况，支持在显存不足时触发资源卸载.
- **专用分配 (Dedicated Allocation)**：
    - 对于巨大的资源（如 4K 渲染目标），直接调用 `vkAllocateMemory` 而不是从池中分配.

#### 6.5 Bindless 管理器 (BindlessManager)
- **插槽分配**：
    - 管理全局纹理表的插槽占用情况.
- **索引回收**：
    - 使用位图（Bitmap）跟踪已分配的插槽.
    - 资源销毁后，插槽标记为可用.
- **碎片整理**：
    - 定期移动资源以填补空隙，保持索引连续性.
- **最大容量**：
    - 根据硬件限制（通常为 100k+）预分配描述符表.

---

### 7. Shader System

#### 7.1 编译管线 (Compilation Pipeline)
1. **源码处理**：
    - 支持自定义预处理器，处理 `#include` 和宏替换。
    - 支持 `#pragma duct include`.
    - 自动注入全局 Uniform 定义（如 `PerFrameData`）。
2. **前端编译**：
    - 调用 `shaderc` (GLSL) 或 `DXC` (HLSL) 生成 SPIR-V.
3. **反射阶段**：
    - 使用 `SPIRV-Cross` 提取 Descriptor Layout、Push Constants 和特化常量.
4. **后端优化**：
    - 针对目标 GPU 架构进行 SPIR-V 优化.

#### 7.2 变体爆炸控制 (Permutation Control)
- **白名单机制**：
    - 仅编译经过验证的宏组合.
- **宏组合修剪**：
    - 识别互斥的宏（如 `USE_ALBEDO_MAP` 和 `USE_CONSTANT_COLOR`）。
    - 仅生成有效的组合.
- **死代码剔除**：
    - 在编译阶段移除未使用的分支.

#### 7.3 包含依赖图 (Include Dependency Graph)
- **自动扫描**：
    - 建立 Shader 与头文件的依赖关系.
- **深度优先扫描**：
    - 递归查找所有 `#include`.
    - 建立 `File -> List<Shader>` 的反向索引.
- **增量编译**：
    - 当头文件修改时，仅重新编译受影响的 Shader.

#### 7.4 热重载 (Hot Reload)
- **文件监听**：
    - 使用操作系统 API 监听 `shaders/` 目录.
- **安全替换流程**：
    1. 编译新 SPIR-V.
    2. 创建新 PSO.
    3. 在当前帧结束，GPU 空闲时，更新 `MaterialSystem` 中的 PSO 引用.
- **异步重建**：
    - 在后台线程编译新 Shader，成功后在下一帧安全替换 PSO.

#### 7.5 调试符号 (Debug Symbols)
- **SPIR-V 调试信息**：
    - 在 Debug 模式下保留源码映射.
- **Source Mapping**：
    - 在 SPIR-V 中嵌入原始文件名 and 行号.
- **RenderDoc 集成**：
    - 支持在 RenderDoc 中直接查看原始 Shader 源码.

---

### 8. 渲染管线数据流 (Data Flow)

为了清晰描述各模块如何协作，以下是单帧渲染的数据流向：

1. **场景采集 (Scene Gathering)**：
    - `Scene` (L5) 遍历八叉树，根据相机视锥体提取可见的 `MeshInstance` 列表.
    - 提取光源信息（Directional, Point, Spot）.
2. **GPU 剔除 (GPU Culling)**：
    - 将可见列表上传至 GPU.
    - 运行 Compute Shader 进行 H-Z 遮挡剔除.
    - 生成 `IndirectDrawCommands`.
3. **几何阶段 (Geometry Pass)**：
    - 执行 Visibility Buffer Pass.
    - 写入 `InstanceID` 和 `PrimitiveID`.
4. **阴影阶段 (Shadow Pass)**：
    - 为每个级联（CSM）和动态光源录制阴影图.
5. **光照解析 (Lighting Resolve)**：
    - 全屏 Pass 读取 Visibility Buffer.
    - 检索顶点数据，计算 PBR 参数.
    - 结合阴影贴图 and IBL 计算最终颜色.
6. **后处理 (Post-Processing)**：
    - 执行 Bloom, TAA, Tonemapping 等.
7. **呈现 (Present)**：
    - 将最终图像拷贝至交换链 Backbuffer.

---

### 9. 坐标系定义 (Coordinate Systems)

| 坐标系 | 定义 | 备注 |
|--------|------|------|
| **World Space** | 右手系，Y 轴向上 | 引擎统一空间 |
| **View Space** | 相机位于原点，看向 -Z | 观察空间 |
| **Clip Space** | Vulkan 标准：Z 范围 [0, 1] | 投影后空间 |
| **NDC Space** | X, Y 范围 [-1, 1]，Y 向下 | Vulkan 屏幕空间 |

---

### 10. 关键 Vulkan 扩展使用

| 扩展名称 | 用途 | 理由 |
|----------|------|------------|
| `VK_KHR_dynamic_rendering` | 消除 RenderPass 对象 | 简化 Frame Graph 实现，减少对象开销 |
| `VK_KHR_timeline_semaphore` | 统一同步模型 | 灵活的 CPU/GPU 交互，支持单调递增值 |
| `VK_EXT_descriptor_indexing` | Bindless 纹理 | 消除绑定瓶颈，支持海量纹理访问 |
| `VK_EXT_mesh_shader` | Mesh Shading | 高效几何处理，支持 GPU 驱动剔除 |
| `VK_EXT_debug_utils` | 调试标记 | 提升开发效率，支持 RenderDoc 深度集成 |
| `VK_KHR_synchronization2` | 简化屏障 API | 更清晰的同步描述，减少驱动开销 |
| `VK_EXT_scalar_block_layout` | 简化 Buffer 布局 | 允许更紧凑的 GPU 数据结构 |

---

### 11. 内存 management 策略 (Memory Management)

Duct Engine 使用 **Vulkan Memory Allocator (VMA)** 进行显存管理.

#### 1.1 内存池划分
- **Default Pool**：用于长生命周期的资源（如静态 Mesh, 纹理）.
- **Transient Pool**：用于 Frame Graph 管理的瞬时资源，支持内存别名.
- **Upload Pool**：用于 CPU 到 GPU 的数据传输，映射为 Host Visible.
- **Readback Pool**：用于 GPU 到 CPU 的数据回读.

#### 1.2 预算管理
- 实时监控 `VkPhysicalDeviceMemoryProperties`.
- 当显存占用超过 80% 时，触发资源系统的垃圾回收（GC）.

---

### 12. PBR 物理模型细节 (PBR BRDF)

引擎采用标准的 Cook-Torrance 微表面模型：

- **漫反射 (Diffuse)**：Lambert 模型.
  `f_diffuse = albedo / PI`
- **镜面反射 (Specular)**：
  `f_specular = (D * G * F) / (4 * (N·V) * (N·L))`
    - **D (Normal Distribution Function)**：Trowbridge-Reitz GGX。
    - **G (Geometry Function)**：Smith-GGX。
    - **F (Fresnel Equation)**：Schlick 近似。

---

### 13. 性能目标 (Performance Targets)

| 指标 | 目标 | 备注 |
|------|------|------|
| **帧率** | 60+ FPS | 4K 分辨率，主流显卡 |
| **显存占用** | < 4GB | 基础场景 |
| **Draw Calls** | < 100 | 依靠 GPU-Driven 间接绘制 |
| **Shader 编译** | < 1s | 依靠 Pipeline Cache |

---

### 14. 详细 RHI 接口定义 (RHI API Detail)

```cpp
namespace duct::rhi {

class RHICommandList {
public:
    virtual void Begin() = 0;
    virtual void End() = 0;
    
    // 状态设置
    virtual void SetPipeline(RHIPipeline* pipeline) = 0;
    virtual void SetDescriptorSet(uint32_t index, RHIDescriptorSet* set) = 0;
    virtual void SetViewport(const Viewport& viewport) = 0;
    virtual void SetScissor(const Rect& scissor) = 0;
    
    // 绘制操作
    virtual void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) = 0;
    virtual void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance) = 0;
    virtual void DrawIndirect(RHIBuffer* buffer, uint64_t offset, uint32_t drawCount, uint32_t stride) = 0;
    virtual void DrawMeshTasks(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) = 0;
    
    // 计算操作
    virtual void Dispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ) = 0;
    
    // 资源转换
    virtual void Barrier(const RHIBarier& barrier) = 0;
    
    // 动态渲染
    virtual void BeginRendering(const RenderingInfo& info) = 0;
    virtual void EndRendering() = 0;
};

class RHIDevice {
public:
    virtual RHIBuffer* CreateBuffer(const BufferDesc& desc) = 0;
    virtual RHITexture* CreateTexture(const TextureDesc& desc) = 0;
    virtual RHIPipeline* CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) = 0;
    virtual RHIPipeline* CreateComputePipeline(const ComputePipelineDesc& desc) = 0;
    virtual RHIDescriptorSet* AllocateDescriptorSet(RHIDescriptorLayout* layout) = 0;
    
    virtual void Submit(RHICommandList* cmdList, RHISemaphore* wait, RHISemaphore* signal, RHIFence* fence) = 0;
    virtual void Present(RHISwapchain* swapchain, RHISemaphore* wait) = 0;
};

} // namespace duct::rhi
```

---

### 15. Frame Graph 资源别名示例 (Resource Aliasing Example)

| Pass | 资源 A (Life) | 资源 B (Life) | 资源 C (Life) | 物理内存偏移 |
|------|--------------|--------------|--------------|------------|
| Pass 1 | Active | | | Offset 0 |
| Pass 2 | Active | | | Offset 0 |
| Pass 3 | | Active | | Offset 0 (Reuse A) |
| Pass 4 | | Active | Active | Offset 0 (B), Offset 1024 (C) |
| Pass 5 | | | Active | Offset 1024 (C) |

---

### 16. Shader 反射数据结构 (Shader Reflection Data)

```cpp
struct ShaderReflection {
    struct Binding {
        uint32_t set;
        uint32_t binding;
        std::string name;
        VkDescriptorType type;
        uint32_t count;
        VkShaderStageFlags stages;
    };
    
    struct PushConstant {
        std::string name;
        uint32_t offset;
        uint32_t size;
        VkShaderStageFlags stages;
    };
    
    std::vector<Binding> bindings;
    std::vector<PushConstant> pushConstants;
    std::string entryPoint;
};
```

---

### 17. 阴影图集管理 (Shadow Atlas Management)

为了减少描述符切换，所有动态光源的阴影贴图被打包进一个全局图集.

#### 1.1 分配算法
- 使用 **MaxRects** 算法进行 2D 矩形装箱.
- 阴影分辨率根据光源在屏幕上的占比动态调整.

#### 1.2 数据结构
```cpp
struct ShadowAtlasSlot {
    uint32_t lightID;
    vec4 uvRange; // x, y, width, height in [0, 1]
    uint32_t lastUsedFrame;
};
```

---

### 18. 大气散射 LUT 细节 (Sky Atmosphere LUTs)

引擎预计算以下查找表以实现实时大气渲染：

- **Transmittance LUT**：存储光线穿过大气层的透射率.
- **Multi-Scattering LUT**：存储多次散射后的能量贡献.
- **Sky-View LUT**：存储从地面看向天空的颜色.
- **Aerial Perspective LUT**：存储相机到物体之间的雾效.

---

### 19. 后处理管线集成 (Post-Processing Integration)

后处理作为 Frame Graph 的一系列 Pass 实现：

1. **TAA (Temporal Anti-Aliasing)**：利用历史帧和运动矢量.
2. **SSAO (Screen Space Ambient Occlusion)**：基于深度缓冲的遮挡计算.
3. **Bloom**：高亮区域提取与多级高斯模糊.
4. **Tonemapping**：ACES 曲线映射.
5. **Color Grading**：基于 3D LUT 的调色.

---

### 20. Frame Graph Builder 接口 (Frame Graph Builder API)

```cpp
class FrameGraphBuilder {
public:
    // 资源声明
    ResourceHandle CreateTexture(const TextureDesc& desc);
    ResourceHandle CreateBuffer(const BufferDesc& desc);
    
    // 读写声明
    void Read(ResourceHandle handle, VkPipelineStageFlags stages, VkAccessFlags access);
    void Write(ResourceHandle handle, VkPipelineStageFlags stages, VkAccessFlags access);
    
    // 附件声明
    void SetColorAttachment(uint32_t index, ResourceHandle handle, VkAttachmentLoadOp loadOp);
    void SetDepthAttachment(ResourceHandle handle, VkAttachmentLoadOp loadOp);
};
```

---

### 21. GPU 剔除算法步骤 (GPU Culling Algorithm)

1. **Instance 上传**：CPU 将所有潜在可见物体的 AABB 和 Transform 上传至 GPU Storage Buffer.
2. **视锥体剔除**：Compute Shader 对每个 Instance 进行视锥体碰撞检测.
3. **遮挡剔除**：
    - 读取上一帧生成的 H-Z Buffer.
    - 将 Instance AABB 投影至屏幕空间.
    - 比较投影区域的最大深度与 H-Z Buffer 中的对应值.
4. **命令压缩**：使用 `AtomicAdd` 在 GPU 上生成紧凑的 `IndirectDrawCommand` 列表.

---

### 22. 可见性缓冲解析伪代码 (Visibility Buffer Resolve Pseudo-code)

```glsl
// resolve.frag
void main() {
    uint packedID = texture(visibilityBuffer, uv).r;
    uint instanceID = packedID >> 22;
    uint primitiveID = packedID & 0x3FFFFF;
    
    // 检索顶点索引
    uint i0 = indexBuffer[primitiveID * 3 + 0];
    uint i1 = indexBuffer[primitiveID * 3 + 1];
    uint i2 = indexBuffer[primitiveID * 3 + 2];
    
    // 计算重心坐标
    vec3 bary = calculateBarycentrics(screenPos, v0.pos, v1.pos, v2.pos);
    
    // 插值属性
    vec3 normal = interpolate(v0.normal, v1.normal, v2.normal, bary);
    vec2 texCoord = interpolate(v0.uv, v1.uv, v2.uv, bary);
    
    // 采样材质
    uint materialID = instanceData[instanceID].materialID;
    vec4 albedo = sampleBindless(materialData[materialID].albedoIdx, texCoord);
    
    // 光照计算...
}
```

---

### 23. 性能分析集成 (Performance Profiling)

Duct Engine 深度集成 **Tracy Profiler**：

- **CPU 标记**：使用 `ZoneScoped` 标记每个模块的耗时.
- **GPU 标记**：使用 `TracyVkContext` 和 `TracyVkCollect` 收集 GPU 时间戳.
- **内存跟踪**：监控 VMA 的分配和释放.

---

### 24. Meshlet 生成算法 (Meshlet Generation)

为了支持 Mesh Shading，引擎在资源导入阶段进行 Meshlet 预处理：

1. **顶点去重**：合并位置和属性完全相同的顶点.
2. **图划分**：使用 **METIS** 或简单的贪心算法将三角形划分为簇.
3. **约束检查**：确保每个簇不超过 64 个顶点和 126 个三角形.
4. **包围体计算**：为每个 Meshlet 计算包围球（Bounding Sphere）和锥体（Normal Cone）用于剔除.

---

### 25. 材质实例序列化格式 (Material Instance Serialization)

材质文件采用 **TOML** 格式存储，方便版本控制和手动编辑：

```toml
[material]
type = "StandardPBR"
double_sided = false

[parameters]
baseColorFactor = [1.0, 1.0, 1.0, 1.0]
metallicFactor = 1.0
roughnessFactor = 0.5

[textures]
baseColorTexture = "textures/brick_albedo.png"
normalTexture = "textures/brick_normal.png"
```

---

### 26. GPU 显存预算管理 (GPU Memory Budgeting)

引擎通过以下机制确保显存不溢出：

- **预算查询**：每帧调用 `vkGetPhysicalDeviceMemoryProperties2` 获取当前可用显存.
- **分级卸载**：当显存占用超过 90% 时，按优先级卸载低分辨率 Mipmap.
- **碎片整理**：利用 VMA 的 `vmaDefragmentationBegin` 定期整理显存碎片.

---

### 27. Shader 热重载实现细节 (Shader Hot Reload)

1. **文件监听**：使用 `efsw` 库监听 Shader 源码目录.
2. **依赖检查**：根据 Include Dependency Graph 确定受影响的 Shader.
3. **异步编译**：在后台线程调用 `shaderc` 生成 SPIR-V.
4. **PSO 重建**：在主线程安全点（帧结束）销毁旧 PSO 并创建新 PSO.

---

### 28. 设计决策

| 决策 | 理由 |
|------|------|
| **Vulkan 1.3 + Dynamic Rendering** | 简化 RenderPass/Framebuffer 管理，减少对象开销. |
| **GPU-Driven Pipeline** | 现代渲染趋势，极大提升海量物体渲染效率. |
| **Visibility Buffer** | 相比 G-Buffer 显著降低带宽压力，适合高分辨率渲染. |
| **Bindless Textures** | 消除每物体绑定开销，简化 Shader 编写. |
| **Frame Graph** | 自动化资源管理与同步，降低复杂管线维护难度. |
| **Timeline Semaphores** | 统一同步模型，支持跨队列 and CPU/GPU 灵活同步. |
| **Mesh Shading** | 替代传统顶点管线，支持更高效的几何剔除. |
| **VMA (Vulkan Memory Allocator)** | 工业级内存管理，避免手动处理复杂的内存对齐 and 分配. |
| **Triple Buffering** | 最大化吞吐量，减少 VSync 带来的性能损失. |
| **SPIRV-Cross Reflection** | 自动生成 RHI 布局，减少手动配置错误. |

---

### 29. 对外接口摘要

```cpp
namespace duct::renderer {

struct RendererConfig {
    bool enableValidation;
    bool enableHDR;
    uint32_t shadowMapResolution;
    uint32_t maxFramesInFlight = 2;
};

class Renderer {
public:
    // 生命周期
    void Init(const RendererConfig& config);
    void Shutdown();

    // 帧控制
    void BeginFrame();
    void Render(const SceneView& view);
    void EndFrame();

    // 资源管理
    TextureHandle CreateTexture(const TextureDesc& desc, const void* initialData = nullptr);
    BufferHandle CreateBuffer(const BufferDesc& desc, const void* initialData = nullptr);
    MaterialHandle CreateMaterial(const MaterialDesc& desc);
    MeshHandle CreateMesh(const MeshData& data);

    // 调试绘制
    void DebugDrawLine(const vec3& from, const vec3& to, const vec4& color);
    void DebugDrawAABB(const AABB& aabb, const vec4& color);
    void DebugDrawSphere(const vec3& center, float radius, const vec4& color);
    void DebugDrawFrustum(const mat4& viewProj, const vec4& color);
    
    // 统计信息
    RenderStats GetStats() const;
};

} // namespace duct::renderer
```

---

### 30. 被依赖

- `05-scene-world.md` , Scene 提供可见物体列表给渲染.
- `06-resource.md` , 资源系统管理纹理/mesh 等 GPU 资源.
- `11-editor.md` , 编辑器 Viewport 使用渲染输出，Gizmo 绘制.
- `12-application.md` , Game Loop 调用 Render().
- `16-post-processing.md` , 后处理管线作为 Frame Graph 的后续 Pass.
- `24-camera.md` , 提供 View/Projection 矩阵.
- `30-debugging.md` , 调试控制台显示渲染统计信息.
