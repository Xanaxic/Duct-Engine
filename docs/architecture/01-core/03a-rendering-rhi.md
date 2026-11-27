---
id: rendering-rhi
layer: 2
title: Rendering RHI
status: v0
path: engine/rendering/rhi/
group: renderer
cmake_targets: [duct_rhi, duct_rhi_vulkan, duct_rhi_d3d12, duct_rhi_dispatch, duct_frame_graph]
depends_on: [core, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L2a: Rendering RHI & Frame Graph

## 职责

只读深度附件的声明和执行必须使用 `LoadOp::Load + StoreOp::None`，PSO depth write 关闭。
FrameGraph 将该组合记录为 `Read / DepthRead`；Clear、DontCare load/store 和 Store 不属于
只读保留合同。Vulkan 1.3 映射为 `VK_ATTACHMENT_STORE_OP_NONE`；D3D12 绑定只读 DSV，
不 discard 内容。两个后端在绑定/绘制时拒绝只读附件上的深度写入 PSO，避免后续采样失去保证。


透明 presentation target 从绑定的 `Window::HasTransparentFramebuffer()` 读取创建要求。
Vulkan 选择受支持的预乘 Alpha（或继承 window-system 合成策略），并在 swapchain replacement
时保留该要求；不支持时显式失败。D3D12 使用预乘 Alpha composition swapchain，target 同时拥有
DirectComposition device/target/visual，与交换链一起按原有 GPU/WSI retirement 释放。
透明 target 的绘制者须清为 `(0,0,0,0)`，输出预乘 Alpha 内容；普通 target 保持原有呈现模式。

引擎的渲染硬件抽象层与帧图编排系统。提供 GPU 资源管理、命令录制、帧级渲染编排和 Shader 编译能力。**不包含**窗口创建（由 L0 负责）、场景管理（由 L5 负责）和上层渲染管线（PBR、光照、后处理等，由 L4 负责）。

Compute Inline RayQuery 由 `supportsInlineRayQuery` 单独准入。Vulkan 需要 BDA、
AS 与 RayQuery，D3D12 需要 DXR Tier 1.1 与 SM 6.5。两端公开静态 BLAS/TLAS
尺寸查询与构建、实例编码和 Compute TLAS 绑定。AS 由调用方持有并在 GPU 完成后退休，
不进入 FrameGraph 瞬态别名分配。D3D12 的 AS backing 始终处于原生 AS 状态，
构建与读取之间用 UAV 屏障；Vulkan 使用 synchronization2 的 AS 读写 scope。
FrameGraph 可导入上一帧以 AS Build 写状态结束的持久资源，为下一帧的 TLAS 或
Compute 读取生成屏障。Ray bake 在前一提交退休后重用 scratch，并保留必要的
写后写依赖；未提交的关闭或中止不推进构建进度。
Editor Lightmap 的默认 `Auto` 使用该能力选择 Inline RayQuery 或软件遍历；
未达到能力门槛不加载硬件 shader，硬件构建或执行失败不回退。

> 公共 RHI 合同要求 `kApiVersion == 13`。`duct_rhi` 只编译
> backend-neutral contract/helper；`duct_rhi_vulkan` 与 Windows-only `duct_rhi_d3d12` 实现同一套
> presentation-target/batch protocol；`duct_rhi_dispatch` 唯一定义公共 device/adapter factory。
> `CreateDevice()` 返回 move-only `DeviceCreateResult`，把 device 与具名 primary
> `PresentationTargetHandle` 一起交给 Application，避免事后查询或隐式唯一交换链。
>
> `PresentationTargetHandle` 是 generation-checked runtime identity。每个 live target 唯一绑定 typed
> `WindowId`；共享 registry 以 reserve/commit/rollback、Creating/Live/Retiring 隔离、primary-first create /
> primary-last release 和 generation no-wrap 约束两个 backend。additional target 只能是 follower。
> `BeginPresentationBatch()` 对 ordered request set 返回 closed `Active | Inactive`：Inactive 只携完整的
> unavailable/failed facts且没有 device frame token；Active 携 move-only `PresentationBatch`、唯一 device
> `FrameResourceContext` 以及 acquired/unavailable/failed target facts。live batch 必须恰好一次由
> `AbortPresentationBatch()` 或 `SubmitAndPresent()` 消费。
>
> 一次 Active batch 只录制和提交一次 graphics work。`SubmitAndPresent()` 的 outer `Err` 保证 native GPU
> submission 未发生；outer `Ok` 要么携有效 common `GpuProgressValue` 与 acquired target 的完整、唯一、
> identity-matching outcome set，要么携 terminal `UntrackableSubmission`。per-target outcome 是
> `PresentedTarget | NotPresentedTarget | FailedPresentationTarget`；Presented 原子保存本次提交对应的非零
> extent。Vulkan 使用 per-swapchain native result，不用 overall aggregate 覆盖 target-local fact；D3D12
> 只有 `S_OK` 进入 Presented，并分别保留 occluded、still-drawing、unknown-success 和 failure。提交后的
> bookkeeping 或 outcome 构造若无法安全跟踪，会 sticky device-lost 并返回 terminal untrackable outcome，
> 不把已执行 GPU work 伪装成 pre-submit error。
>
> `ReleasePresentationTarget()` 返回 retirement ticket；`ServicePresentationRetirements(PollOnly)` 只轮询
> GPU + WSI 双完成，不能伪造 shared-present-queue drain。只有显式 safe point 可使用
> `AllowPresentQueueDrain`，ready ticket 仍须由 backend 完成本地 target 销毁后才退休。Vulkan device-global
> command pool/command buffer/fence ring 位于 `rhi::vulkan::FrameExecutor`，target 只拥有 surface/swapchain 与
> target-local acquire/render-finished sync。启用 swapchain-maintenance present fence 时，每个 Vulkan target
> 另拥有 target-local present-operation fence pool：初始按 swapchain image count 建立；全部 fence 仍 pending
> 时可在显式 64-fence budget 内增长；达到 budget 后该 target 本帧返回 `NotReady`，不得在提交后升级成
> device-lost。pool 跟踪 present operation 而非 image identity，因此跨 swapchain generation 保留；recreate
> 先证明全部 pending fence 完成并 reset，失败或零 surface extent 延后都不能破坏旧 pool。target retirement
> 必须确认池中所有 pending present fence 完成，不能只等待最后一次 present。
> D3D12 device/queue/allocator/fence ring 同样与每个 DXGI target
> owner 分离。D3D12 的 shared-drain fallback 只由 Required product/lab owner 在无 active ImGui frame、无
> active presentation batch 的 lifecycle safe point 显式授权；redock callback 与 Window destructor 都不等待。
> 公共 v2 frame symbols、隐式 attachment 和兼容 shim 不属于公共 RHI。1-window 与 4-window 的双 backend 门禁是
> `duct_test_vulkan_hidden_multi_target_presentation` 与
> `duct_test_d3d12_hidden_multi_target_presentation`：原生窗口全程保持 deferred/hidden，
> 一个 batch 只产生一个 common progress，并返回完整逐 target `Presented` facts；frame completion 与
> follower-before-primary 的 GPU + WSI retirement 同样受门禁约束。Vulkan 与 D3D12 gate 都启用
> validation。D3D12 最终 executable 导出 Agility SDK version/path contract，并从 executable-relative
> `D3D12/` 加载 vcpkg 同版本的 `D3D12Core.dll` 与 `d3d12SDKLayers.dll`，不依赖宿主系统 Core/SDK
> Layers 恰好版本匹配。DXGI diagnostics 仍从系统 `dxgi.dll` 解析 `DXGIGetDebugInterface1`，不误把仅
> 导出旧入口的 `dxgidebug.dll` 当作 runtime owner。
>
> Backend 实现按私有 owner 和职责域拆分，公共 RHI、具名 factory 与 CMake target 均未改变。
> Vulkan 的 `device/vk_device.cpp` 负责 device bootstrap/lifecycle/frame/resource delegation，
> `presentation/vk_device_presentation.cpp` 只保留 Device frame/public batch token 的窄编排；
> `rhi::vulkan::PresentationOwner` 独占 surface/swapchain generations、active target facts、
> present-fence pool、registry 和 retirement state。D3D12 的 `device/d3d12_device.cpp` 负责
> bootstrap/lifecycle/frame，command recording、memory/resource/copy、binding/pipeline/descriptor
> 分别由 `execution/d3d12_command_list.cpp`、`resources/d3d12_device_memory.cpp` 和
> `pipeline/d3d12_device_binding.cpp` 实现；`presentation/d3d12_device_presentation.cpp` 只保留 Device 与 frame
> execution 的窄编排，`rhi::d3d12::PresentationOwner` 独占 DXGI target/native payload、active batch、
> registry 和 retirement state。两个 owner 只接收具名 native dependencies，不接收整个 Device
> Impl；backend-private `*_device_internal.h` 只借由 `unique_ptr` 持有 owner，不再重复拥有
> presentation containers。上层不得 include 这些 internal header，也不得按源文件边界推导新的
> public subsystem。
>
> `WriteBuffer()` 只直接写 CPU-visible mapped memory，不提交 GPU work，也不等待 fence，因此允许在 active
> presentation batch 内为已经退休并重新取得的 frame-slot resource 写入本帧数据。range/frame-slot 同步由
> caller 显式负责；`CopyBuffer*` / readback 等会提交并同步内部 GPU work 的 blocking helper 继续拒绝 active
> frame。Vulkan 与 D3D12 遵守同一公共语义。
>
> RHI v6 包含 backend-neutral `ExecuteBlockingCopyBatch()` setup/tooling seam。调用方提交
> `BlockingBufferCopyCommand` / `BlockingBufferToTextureCopyCommand` 的显式序列；非空批次在 Vulkan 与
> D3D12 都只录制一个 native command buffer/list、提交一次并等待一次。后端必须先完成整批 handle、范围、
> usage、layout 与冲突校验，验证失败不得录制或产生部分 copy；空批次直接成功且不提交，active frame
> 继续显式拒绝。Vulkan 对同一目标 texture 每批只做一次进入 transfer layout 和一次恢复，只有整批成功
> 后才提交 tracked layout。
> D3D12 单次 buffer/texture copy 与 Vulkan 单次 texture upload 复用该协议；Vulkan 单次
> texture upload 与 batch 均接受合法的 `bufferRowLength` / `bufferImageHeight` 填充布局，
> 保留调用方 staging 的实际跨度。Vulkan 单次 buffer copy 允许同 buffer 不重叠拷贝，
> 与批量入口的冲突合同不同，保留其独立入口。
> Vulkan 仅为 sampled / attachment 用途创建 image view；Transfer-only image 无 view。
> blocking texture upload 完成后，Sampled 纹理进入 ShaderRead 布局，其余进入 General，
> tracked layout 与 native barrier 使用同一份准备结果；readback 仍恢复进入时的布局。

> descriptor/bindless、pipeline cache、GPU memory、frame-resource sync 的细化合约分别以
> `03e-descriptor-bindless.md`、`03f-pipeline-cache.md`、`03g-gpu-memory.md`、
> `03h-frame-resources-sync.md` 为准。本文中的 VMA、自动 barrier、shader reflection、磁盘 pipeline
> cache、timeline retirement 和 bindless table 是计划目标。完成度见
> [IMPLEMENTATION_STATUS.md](../IMPLEMENTATION_STATUS.md)。

## 依赖

- `01-platform.md` , concrete Vulkan backend 获取窗口 native handle 创建 VkSurface，处理窗口事件（Resize）。
- `02-core-foundation.md` , 使用 Math 库进行矩阵运算，Memory 库进行内存分配，Profiler 进行性能标记，Threading 进行多线程录制。
- `01-core/error-policy.md` , `Result<T>` 返回类型、`ErrorCode` 枚举、错误处理合约。

---

## 模块划分

## 当前 v0 与计划合约边界

| 范围 | 当前 v0 | 计划合约来源 |
|------|---------|--------------|
| RHI handles | `BufferHandle`、`TextureHandle`、`ShaderHandle`、`PipelineHandle` 等为 `{index, generation}` 运行时 handle；不可序列化。 | `identity-handles.md` |
| Backend boundary | 公共 RHI 已有 `Backend::{Vulkan,D3D12}`、`Config::preferredBackend`、`FeatureProfile`、adapter 枚举/选择、adapter/window presentation 查询、多观察者 device-lost seam 和 shader bytecode format contract；公共工厂定义在 `duct_rhi_dispatch`。Windows 下 `duct_rhi_d3d12` 可枚举 DXGI/D3D12 adapter、通过同一 selected-adapter resolver 查询 presentation、映射 `ResourceState`、校验 DXIL/reflection metadata，并在 public device path 创建 D3D12-backed resources、bind group descriptors、shader modules、pipeline layouts/root signatures 与 graphics PSO；D3D12 public device 已接通 D3D12MA-backed committed/placed buffer/texture/sampler 资源路径、阻塞 setup copy/readback helper、command-list recording、texture/buffer/swapchain barriers、SetBindGroup、draw、submit/present 和 feature profile 能力暴露。RF-00 后 D3D12 是 public backend parity target，不是 proof-only backend；shared RHI/rendering contract 的完成标准必须包含 D3D12 可解释结果或显式 unsupported gate，不能以 Vulkan-only 成功替代。 | 本文 RHI 章节 / D3D12 spike plan / RF-00 rendering foundation |
| FrameGraph | 支持 builder-only pass 注册、显式 `CompilePlan`、backend-neutral state/barrier/queue/culling/debug/history/AS-scratch contract、conservative compile alias plan、RF-11.2 transient physicalization plan，以及按 live execution plan 执行；imported texture/buffer/presentation target 必须声明 concrete initial RHI state。`ImportPresentationTarget()` 要求显式 valid target、imported current-frame lifetime、`Present` initial state 与 current frame serial/slot；presentation resource 不参与 transient physicalization/aliasing。执行路径会在 live pass 前和 final-state 阶段把可解析的 texture/presentation target 与有物理 RHI handle 的 buffer/scratch/transient barrier 转为公共 `ResourceBarrierDesc` batch。 | 本文 Frame Graph 章节 / RF-00 rendering foundation |
| Barriers | 公共 RHI 暴露 backend-neutral `CommandList::TransitionResources(std::span<const ResourceBarrierDesc>)`，覆盖 presentation target、texture、buffer、acceleration structure barrier kind；`RenderingAttachmentTarget` 必须显式选择 `PresentationTarget` 或 `Texture`，默认值不再表示隐式输出。Vulkan 当前执行 texture/presentation-target、buffer 和 aliasing barrier；D3D12 command path 执行 presentation-target/texture/buffer barriers 并更新 tracked state。AS barrier 在缺 native AS resource owner 时返回显式 `InvalidData`；async queue ownership transfer 仍未完成。 | `03h-frame-resources-sync.md` |
| Blocking copy batch | `Device::ExecuteBlockingCopyBatch()` 接收 backend-neutral buffer / buffer-to-texture command variant；整批 preflight 后在一个 native command buffer/list 中执行，一次 submit + 一次 wait，并返回 copy 数与 bytes。空批次不提交；active frame、device lost、无效 handle/range/usage/layout 或同一 buffer 同时作为 src/dst 均整批失败且无部分执行。既有单 copy/readback helper 保持兼容签名。 | `03b-gpu-runtime.md` |
| Bind group | 当前是小规模显式 bind group layout/group API；Vulkan backend 保存 layout binding 合同并映射到有上限的 growable descriptor set pools；D3D12 backend 已将 bounded CBV/SRV/UAV + SAMPLER descriptor storage 接入 public bind group layout/group/update/free 和 command-list `SetBindGroup`，root signature table 映射将 `UniformBuffer` 映射为 CBV table、`CombinedImageSampler` 拆成 SRV table + sampler table，未写 descriptor 在 bind 时显式失败；`duct_gpu_runtime` 已定义 backend-neutral descriptor/bindless runtime handle、固定容量记录、stale-safety、write-token 和 retirement data model；shader-visible bindless table、per-frame backend pool reset 和 reflection-owned layout 尚未接入。 | `03e-descriptor-bindless.md` |
| Pipeline cache | 当前可创建 shader module、pipeline layout、graphics / compute pipeline；无 runtime/disk cache、prewarm 或 key schema。 | `03f-pipeline-cache.md` |
| GPU memory | 公共 RHI 已有 backend-neutral `GpuProgressValue` 查询、`GpuRetirementToken`、`DeviceLimits` alignment contract、`BackingBlockHandle`、backing block desc、placed buffer/texture desc seam，以及 `Device::GetPlacedBufferRequirements` / `GetPlacedTextureRequirements` backend-neutral preflight query；该 seam 不暴露 VMA、D3D12MA、`VkDeviceMemory`、`ID3D12Heap` 或 native allocation object。`duct_gpu_runtime` 已定义 runtime-only allocation tracking、usage/domain vocabulary、ledger snapshots、staging ring/readback queue occupancy、upload/readback retirement contracts、direct-write last-use gates 和 non-coherent flush/invalidate layout contracts，但不 mirror committed RHI resources。Vulkan backend 已通过 backend-private `vulkan::GpuAllocator` 接入 VMA-backed production allocation、VMA budget sampling diagnostic、非首选 heap placement diagnostic、DeviceLocalHostVisible heap capability 和 buffer-device-address feature gate，并支持 backing/placed buffer/texture seam 与真实 Vulkan memory requirements query；required/optional device-extension probe 使用结构化 `Result`，两阶段枚举任一 Vulkan failure（包括 `VK_INCOMPLETE`）都会终止 adapter/device probe，只有成功枚举后缺失扩展才是 unsupported。D3D12 backend 已通过 backend-private D3D12MA allocator wrapper 接入 committed/backing/placed buffer/texture/sampler public resource path，记录 allocation metadata/capability/budget diagnostics，并通过 D3D12 allocation info 暴露 placed-resource requirements；不支持的资源/heap 合同必须显式报错。公共 `Device::CaptureMemoryBudget()` 把两端 allocator budget sample 映射为 finalized public snapshot，缺失能力/扩展输出 unsupported diagnostic，不伪造零 budget。完整 timeline semaphore precision、backend-executed async upload/readback queue、typed residency 和跨后端 alias allocator 仍属后续批次。 | `03g-gpu-memory.md` |
| Shader system | 公共 `ShaderModuleDesc` 显式声明 `ShaderBytecodeFormat`、`bytecode` 和 `entryPoint`；`format` 默认 `Undefined` 且创建前必须显式填充。Vulkan backend 当前只接受 SPIR-V；D3D12 public shader module path 当前只接受 DXIL，会校验 `DXBC` 容器，把 bytecode 复制进 backend-owned `IDxcBlob`，并用动态加载的 `dxcompiler.dll` 提取 CBV/SRV/Sampler/resource metadata 与 VS input signature，用于 root signature / PSO validation。`shaders/shader_packages.ductshader` 已为 Forward scene、skybox 和 tonemap 同时声明 SPIR-V 与 D3D12 DXIL artifacts，`shader::Library` lookup 按目标 backend 选择匹配格式，不按 manifest 顺序 fallback。完整 driver pipeline blob、热重载和 variant 编译仍是计划目标。 | `03e-descriptor-bindless.md`, `03f-pipeline-cache.md` |

### 当前 compute 合同

- `ComputePipelineDesc` / `Device::CreateComputePipeline` 使用已有 shader / pipeline-layout handle；
  `DestroyComputePipeline` 遵守现有完成证明和退休规则。Vulkan 管线由现有 PipelineManager 持有，
  D3D12 注册表记录 command-list 使用并按提交 progress 退休。调用方不得提前释放仍在使用的布局或资源。
- `SetComputePipeline`、`SetComputeBindGroup`、`Dispatch` 在 rendering scope 外录制，使用现有 graphics queue。
  group count 每轴为 1–65535；compute push constants 使用 `ShaderStageMask::Compute`。
  不新增独立队列。
- `BindingType::StorageBuffer` 只支持 compute 阶段的读写 structured buffer，对应
  `RWStructuredBuffer<T>`；`BufferBinding::stride` 是元素字节数，必须为 4 的倍数且不超过 2048。
  offset/range 必须覆盖完整元素；资源必须是 `GpuOnly` 且有 `BufferUsage::Storage`。
  Vulkan 另检查真实 storage offset/range 限制；D3D12 映射 structured UAV。
- `BindingType::StorageTexture` 只支持 Compute。绑定选择一个 mip（一个 layer）；
  `TextureUsage::Storage` 限单层、单采样、非压缩非 sRGB 的 2D 色彩图。原有
  CombinedImageSampler 在同时声明 Sampled 时仍读整条 mip 链。创建检查设备 typed store；
  ReadWrite 额外检查 D3D12 typed load。Vulkan 校验实际用途组合及 compute storage image
  限额，不把五个并列输出作为设备初始化条件。
- `BindingType::ReadOnlyStorageBuffer` 支持单个 Vertex、Fragment 或 Compute 阶段的只读 structured buffer，沿用上述
  元素、范围与内存约束。D3D12 映射 `StructuredBuffer<T>` SRV，不分配 sampler；Vulkan 使用
  storage descriptor，shader 声明只读，屏障的目的阶段与实际读者一致、访问为 storage read。
  D3D12 按 DXIL 反射区分 structured SRV、纹理 SRV 与 structured UAV。
- D3D12 placed 颜色附件从 `Undefined` 首次进入 `ShaderWrite` 时，后端先以
  `DiscardResource` 初始化附件元数据，再转到 UAV。Forward 可直接 Compute 首写
  SceneMotion，无需额外绘制 pass。
- `CommandList::CopyBufferRegion(src, srcOffset, dst, dstOffset, size)` 只录制、不提交或等待。
  两端要求 TransferSrc / TransferDst，范围合法且 4 字节对齐，同 buffer 的区域不能重叠。
  不同 buffer 保持 CopySrc / CopyDst；同 buffer 可处于 CopySrc 或 CopyDst，调用后状态不变，
  FrameGraph 将该复合写操作声明为 Write / CopyDst。D3D12 在 command-list owner 内通过暂存 buffer
  完成两次原生拷贝，沿原有 registry 的真实提交 progress 退休，未提交 abort 直接释放；
  Vulkan 为同 buffer 操作建立完整的 transfer 读写范围，支持连续 self-copy 消费前次写入。
- `SetComputePipeline` 在管线绑定处建立对应 root signature；空参数布局可直接 Dispatch，
  不依赖可选的 BindGroup / PushConstants 调用。切换到不同布局必须替换旧 root signature。
- BC copy 的区域、显式 row length 和 buffer offset 按共享 TextureBlockLayout 检查完整块对齐。
  Vulkan 的显式 image height 也须为块高倍数；零 row/image extent 表示紧密布局。
  D3D12 的 image height 保持逻辑尺寸合同：只能为零或等于 region height，1×1 tail 的值1仍合法；
  原生 footprint 由后端向完整块取整，不接收 caller-provided image stride。
- FrameGraph 声明 ComputeShader / ShaderWrite、Transfer / CopySrc / CopyDst，生成 buffer 屏障；
  连续 ShaderWrite 使用保留 UAV 内存依赖，同布局的 ShaderRead 跨 compute / graphics 新增 reader scope 时也生成屏障，既有 graphics read/read 合并规则不变。
  compute pass 的 queue intent 仍填 Graphics，不能声明尚无执行 owner 的独立 compute queue。
  `Builder::ReadWriteStorage` 声明同一 compute pass 读取既有内容并写回同一 Storage buffer
  或 Storage texture；
  两种访问合为一条依赖。逐帧上传可将帧槽的 CpuToGpu staging 导入为 CopySrc，由 Copy pass
  录制 `CopyBufferRegion`，再经 compute UAV 写入与 fragment SRV 读取；不经过同步上传 API。
  单 mip UAV 只改变绑定范围；多 mip 写共用一个图资源，按整纹理状态转换。Vulkan
  ShaderWrite 使用 Compute / storage 访问域，后续连续的 Compute / Fragment sampled 读者
  都纳入生产者转换的目标阶段；D3D12 对同态 ShaderWrite 保留 UAV barrier。
  上层不手工补屏障。Vulkan buffer scope 保守覆盖 shader 读写，D3D12 使用现有状态转换/UAV 屏障。
- 新 compute 只有一份 HLSL，DXC 生成两种 backend artifact；工具来源、参数和验证见
  [shader 合同](../../../shaders/README.md#compute)。运行时不编译 shader。

### 1. RHI (Rendering Hardware Interface)

**RHI 不是"封装 Vulkan"** , 它是渲染概念的抽象层。RHI 只提供"机制"，不关心"画什么"。当前 Vulkan 1.3 与 D3D12 都有 public resource/command/draw path，D3D12 已被 Forward product path 消费并有 GPU/real-content gate；D3D12 的 AS native owner、dedicated async queue、完整 bindless allocator、深度 copy/readback 和更完整 image-diff/perf gate 仍是后续缺口。公共 RHI contract 必须保持 backend-neutral，并通过 `FeatureProfile`、`ShaderBytecodeFormat` 和 `ResourceState` 表达真实 backend 能力，不能把 Vulkan 私有概念泄漏成上层长期 API。D3D12 是长期 public parity target：当某 shared contract 只在 Vulkan 上可执行时，文档、测试和 diagnostics 必须明确 D3D12 的 unsupported gate 或待补 parity 项，不能把 proof slice 当成最终后端。

#### 核心抽象

| RHI 概念 | 设计 | 当前 Vulkan 映射 |
|----------|------|----------------|
| `Device` | 物理设备、逻辑设备、queue family、backend feature profile | VkPhysicalDevice + VkDevice |
| `RHIBuffer` | 线性数据缓冲区（含 staging） | VkBuffer + backend-private VMA-backed allocation |
| `RHITexture` | 1D/2D/3D/Cube 纹理（含 image view） | VkImage + VkImageView + backend allocation |
| `RHISampler` | 采样器状态 | VkSampler |
| `RHIShader` | 编译后的着色器模块，输入格式由 `ShaderBytecodeFormat` 指定 | VkShaderModule，当前仅接受 SPIR-V |
| `RHIPipeline` | 图形/计算管线状态对象 | VkPipeline (PSO) |
| `RHIBindGroupLayout` | bind group 布局；Vulkan descriptor set layout 是 backend-private 映射 | VkDescriptorSetLayout |
| `RHIBindGroup` | bind group 实例；公共 API 不暴露 descriptor set 术语 | VkDescriptorSet |
| `CommandList` | 命令录制与提交 | VkCommandBuffer 封装 |
| `PresentationTargetHandle` | 具名、generation-checked、WindowId-bound 的呈现目标；native swapchain 不进入公共 API | backend-private VkSurfaceKHR + VkSwapchainKHR |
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
    - 异步计算任务在 Compute Queue 上运行，其结果通过信号量通知 Graphics Queue。
    - 调度器确保计算任务在渲染任务需要结果前完成，最大化 GPU 利用率。
- **传输队列流送 (Streaming)**：
    - 当应用请求上传纹理数据时，RHI 分配 Staging Buffer 并提交至 Transfer Queue。
    - 传输完成后，触发回调通知调用方数据已就绪。
    - 支持优先级调度，关键数据优先上传。

#### 1.2 Presentation target 与 batch

- **目标身份**：canonical factory 创建并返回 primary target；`CreatePresentationTarget()` 只创建
  follower。target info 保存 typed `WindowId`、format、extent、实际 present mode 与 pacing role。
- **批量 acquire**：Application 传入 ordered request set。`PresentationBatchInactive` 表示没有任何 target
  acquired，因此没有 command frame 需要 abort；`PresentationBatchActive` 拥有一个 device frame 与该批次的
  完整 acquire facts。
- **单提交、多结果**：Active batch 只允许一次 graphics submission；每个 acquired target 都必须有一个
  typed submit/present outcome。target-local unavailable/failure 不会回滚已成功提交的同批其他 target。
- **提交前失败**：Vulkan 的显式 Abort 和提交前拒绝共享 acquired-image 回收协议；完成 abort
  synchronization、归还呈现图像并清空 active batch。回收失败作为 related error 保留，不能覆盖
  原始拒绝原因，也不能丢弃逐 target 的 present failure。已知 device lost 时不提交 abort work，
  native 资源留给失效终态析构，不生成完成证明。
- **呈现模式**：public `PresentMode` 保持 backend-neutral；Vulkan/DXGI 的实际选择记录在 target info，
  higher layer 不依赖 native enum。
- **resize/recreate**：Window owner 通过 `NotifyPresentationTargetExtentChanged(target, width, height)` 更新
  指定 target。backend 在安全边界重建 target-local native resources；零 extent/out-of-date/occluded 进入
  typed unavailable/not-present facts，不冒充 Presented。Vulkan surface capabilities 在最小化期间报告的
  `0 x 0` 同样分类为 deferred `ZeroExtent`；保留旧 swapchain，恢复到正 extent 后再重建。D3D12
  只在该 target 最后一次 post-present queue progress 已完成时执行 `ResizeBuffers`；否则该 target
  当批返回 `NotReady`，同批其他 target 继续。Vulkan 使用 `oldSwapchain` 创建 replacement，并把旧
  swapchain generation 移入有界 retirement storage；即使 native replacement 创建已使旧 generation
  retired 后失败，旧 payload 也仍由 GPU + WSI 两道 completion gate 持有，不会丢失或提前销毁。
  正常 resize/recreate 路径不执行 device-wide idle 或 present-queue drain。
- **release**：release 立即使 live handle lookup 失效，但 native payload 只在 common GPU progress 与 WSI
  completion 都满足后销毁。shared backend tracker 以 opaque retirement id 同时管理 target 与 retired
  swapchain generation；irreversible native/registry transition 前必须先预留容量。normal target close
  不允许用隐式 device-wide `WaitIdle()` 代替 retirement；缺少 pollable WSI completion 的 backend 只能
  在显式 `AllowPresentQueueDrain` safe point 使用共享 present-queue drain。

#### 1.3 资源创建 API (Resource Creation)
- `DeviceLimits::maxTexture2DDimension` 公开当前逻辑设备的二维纹理尺寸上限：Vulkan 使用
  physical-device `maxImageDimension2D`，D3D12 使用必需的 16384。需要在资源创建前计算布局的
  产品/驻留消费者通过 `Device::GetFeatureProfile()` 读取它，不从其他 adapter 推断当前设备能力。
- `DeviceLimits::maxTexture3DDimension` 同时约束宽、高、深三轴。普通创建、placed 内存需求查询和
  placed 创建都按真实 3D 类型、格式和用途检查当前设备的能力。D3D12 的 typed UAV load 只在
  `ReadWrite` storage 绑定时要求；只写绑定需要 typed UAV store。
- `DeviceLimits::maxStorageBufferRange` 是单个 storage-buffer 绑定的字节上限：
  Vulkan 取物理设备 `maxStorageBufferRange`，D3D12 按 16 B structured element 公开 2 GiB。
- Buffer 的未知 usage/memory enum、Sampler 的未知 enum 和非有限参数由 RHI `Validate` 拒绝；后端保留实际
  feature、alignment、range 和 allocator 限制。Vulkan sampler 使用已启用的
  `samplerAnisotropy`，并在 native 创建前检查设备的 anisotropy/LOD bias 上限。
  `DeviceLimits::maxSamplerAnisotropy` 是实际可执行上限，最小为 1（关闭各向异性）。
  Vulkan 只有支持并已启用 samplerAnisotropy 时才公开 physical-device 上限，否则为 1；
  D3D12 最低 FL11_0，公开 D3D12_REQ_MAXANISOTROPY（16），依据
  [微软 feature-level 表](https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-feature-levels)。
  上层选择不超过该上限的值，sampler cache 按实际生效的描述（含 maxAnisotropy）复用。
- **RHIBuffer 详细参数**：
    - `Usage`：`VERTEX_BUFFER`, `INDEX_BUFFER`, `UNIFORM_BUFFER`, `STORAGE_BUFFER`, `INDIRECT_BUFFER`, `TRANSFER_SRC`, `TRANSFER_DST`。
    - `MemoryUsage`：
        - `GPU_ONLY`：最快访问，不可由 CPU 直接访问。
        - `CPU_TO_GPU`：用于频繁更新的数据（如 Uniforms），支持内存映射。
        - `GPU_TO_CPU`：用于回读数据（如截图、计算结果）。
- **RHITexture 详细参数**：
    - `Format`：`R8G8B8A8_UNORM`, `R16G16B16A16_SFLOAT`, `D32_SFLOAT` 等。
    - 当前代码契约包含 `R16G16B16A16_SFloat` 和 `R16G16_SFloat`，分别用于 HDR
      SceneColor / environment map 数据与 BRDF LUT 等半精度纹理数据。
    - `Type`：`TYPE_1D`, `TYPE_2D`, `TYPE_3D`, `TYPE_CUBE`, `TYPE_2D_ARRAY`。
    - Cube 必须 `width == height`、`depth == 1`、`arrayLayers == 6`，且 mip 数不能超过资源尺寸可表示范围。
    - `Texture3D` 是单层、单采样的未压缩线性颜色纹理，仅支持 Sampled、Storage、TransferSrc、
      TransferDst；不支持附件或优化清除值。3D SRV 覆盖整个 mip 链；3D UAV 只绑定一个 mip，
      覆盖该 mip 的全部 Z 切片。Z 不是 array layer；屏障按 mip 处理，Vulkan layerCount 为 1。
    - Vulkan 2D array image view 与 `arrayLayers` 匹配；Cube 使用 cube view，普通单层使用 2D view。
    - `Samples`：支持 MSAA (1x, 2x, 4x, 8x)。
    - `InitialData`：支持在创建时传入数据指针，RHI 内部自动处理 Staging 和 Copy。
- **RHISampler 详细参数**：
    - `SamplerDesc` 显式携带 `minLod` / `maxLod`；二者必须有限、非负且 `minLod <= maxLod`。
    - Vulkan backend 必须把该范围直接写入 `VkSamplerCreateInfo::minLod/maxLod`。调用方需要采样
      prefiltered mip chain（如 environment specular IBL）时必须设置覆盖实际 mip 上限的 `maxLod`，
      不得依赖 backend 默认值。

#### 1.4 资源转换与屏障 (Resource Transitions & Barriers)
- **当前 v0**：
    - 公共 API 使用 backend-neutral `ResourceState` 表达目标状态。
    - 公共 RHI contract 版本由 `rhi::kApiVersion` 显式声明；它只描述 public RHI API 合同版本，不替代 asset/schema 持久化版本。
    - `RenderingInfo::transitionPolicy` 默认 `RenderingTransitionPolicy::Automatic`；FrameGraph-managed pass 必须使用 `External`，由 FrameGraph 在 pass 前/最终状态阶段调用 `CommandList::TransitionResources(std::span<const ResourceBarrierDesc>)` 统一执行已计划 barrier，避免 dynamic rendering 再做重复隐式 transition。
    - Vulkan backend 通过 synchronization2 helper 和 per-submit layout commit 处理已知 texture layout 转换；RF-11 Phase 1 的 `TransitionResources` 支持 imported texture、history texture 和当前 acquired presentation target，并在命令录制中更新 pending layout；buffer/AS/scratch barrier 在 Vulkan backend 仍显式 unsupported。
    - 两个后端先校验完整 barrier batch 再录制。Vulkan 的 native barrier 与 pending layout 一起
      准备，失败不保留前半批状态；成功后仍按原顺序发出 alias/transition。当前纹理跟踪粒度为
      整个资源：default-all 和 explicit-all 范围覆盖所有 mip/layer，partial range 明确拒绝。
      Vulkan buffer alias barrier 使用 buffer-relative 全范围，不能把 backing allocation offset
      直接当作 buffer offset（[Vulkan native 范围合同](https://docs.vulkan.org/refpages/latest/refpages/source/VkBufferMemoryBarrier2.html)）。
    - D3D12 backend-private `ResourceState` mapper 按 buffer/texture 上下文分别映射到 `D3D12_RESOURCE_STATES`；`Undefined`、buffer-only 状态用于 texture、texture-only 状态用于 buffer 都返回显式错误，不映射为 `COMMON`。
    - FrameGraph 当前对无法解析到物理 texture/presentation target、buffer、acceleration structure 或 scratch backing 的 barrier，以及非空 queue sync plan 返回显式错误，不静默忽略；imported texture/buffer/presentation target 必须声明 concrete initial RHI state，presentation target 必须是 imported current-frame lifetime 且 initial state 为 `Present`。可解析 texture/presentation-target 与 buffer/scratch barrier 通过公共 `ResourceBarrierDesc` batch 交给 backend，backend 不支持的 kind 必须返回显式 unsupported。
- **计划目标**：
    - Frame Graph compiler 基于 pass 读写声明统一生成 image/buffer/AS/scratch barrier、RAW/WAW/WAR hazard 和 queue ownership transfer；当前已接通公共 batched barrier contract，完整 backend buffer/AS 执行和 async queue waits/signals 仍是后续。
    - barrier batching、layout 合并和 async compute/transfer 同步必须依赖 `03h-frame-resources-sync.md` 的 timeline retirement 合约。
    - 在 async queue/backend buffer hazard model 落地前，不得把自动 barrier 描述为完整跨资源/跨队列 GPU sync 能力。

#### 1.5 描述符管理 (Descriptor Management)

D3D12 按 set、heap class 和精确 RHI 阶段掩码合并根表，view 表内可混合 CBV/SRV/UAV。
寄存器间隙以分段 range 表达，堆内紧排；采样器独立成表并保留各槽原来的状态。
布局分配与 Root Signature/命令绑定共用同一后端计划。反射仍按原 binding 验证，
Vulkan 布局和 Shader ABI 不变。完整 Forward 布局为 9 张表加 16 DWORD model push。
- **当前 v0**：
    - 显式创建 bind group layout/group，当前类型范围较小，layout 由调用方传入。
    - `BindGroupLayoutEntry::count` 为非零固定数组长度，标量为 1；`BindGroupWrite::arrayElement` 逐元素写入，越界拒绝。`UpdateBindGroup` 必须按 bind group 的
      layout 校验 binding 是否存在、binding type 是否匹配；`SetBindGroup` 必须校验
      `groupIndex` 对应的 pipeline layout slot 与 bind group layout 相同，且所有数组元素已写入。
      D3D12 每个 binding 连续分配描述符；每个元素均参与资源使用追踪和 fence 退休。
      binding 保持 HLSL 寄存器起点语义：数组占 `[binding, binding + count)`，区间不得溢出。
      公共入口仍要求起点唯一，并拒绝同寄存器命名空间、实际 D3D12 可见性冲突的重叠区间；
      首尾相邻合法。UniformBuffer 占 b，CombinedImageSampler 同时占 t/s，StorageBuffer 占 u；
      ReadOnlyStorageBuffer 占 t，与 CombinedImageSampler 的纹理寄存器区间不能重叠。
      精确 Vertex/Fragment 分别映射 VERTEX/PIXEL，其余阶段组合（含 Compute）映射 ALL，
      不能仅按 RHI stage mask 的按位交集判断冲突。两后端使用相同准入规则。
    - `UpdateBindGroup` 在两个后端均先准备整批 native writes，再发布 descriptor 及资源引用；
      后项非法不得使前项生效。Vulkan uniform offset/range 按设备实际 limits 校验；D3D12
      保留 256-byte CBV 对齐。资源、descriptor 和 GPU Runtime scope 的生命周期职责不合并。
    - Vulkan backend 使用 device-owned bounded growable explicit-set pools。每个 pool 保持小规模默认预算，
      pool 耗尽时在 `maxPools` 上限内创建下一池；达到上限后返回包含预算的 `DescriptorPoolExhausted`
      诊断。Vulkan device creation 会查询 descriptor-indexing features/properties，满足 RF-10.5
      bindless baseline 时才启用对应 Vulkan 1.2 features 并声明 `supportsBindless`。当前 Application /
      Forward / RenderResidency production path 的 bind group 分配、更新和退休已接入 GPU Runtime
      global/frame/transient/bindless-table/sampler-cache scopes；shader-visible bindless product path
      仍未开启。
    - D3D12 backend 已有 D1 minimal bounded descriptor storage：一个 shader-visible
      CBV/SRV/UAV heap + 一个 shader-visible SAMPLER heap，固定预算、free-list、generation 和
      non-zero fence retirement，耗尽返回包含 heap type/capacity/high-water 的
      `DescriptorPoolExhausted`；连续范围耗尽另含 requested/free/largestRange，调用处保留 binding。
      `Config::descriptorHeapBudget` 是产品可见的创建期预算输入，
      D3D12 device creation 直接用该预算创建 descriptor storage；zero budget 通过同一 storage
      validation 返回显式 `InvalidData`，不会 clamp 或 fallback 到默认值。`Device::CaptureDescriptorHeapDiagnostics()`
      暴露 descriptor heap capacity/live/high-water/free 诊断；非固定 heap backend 必须返回显式
      unsupported diagnostic，不伪造 D3D12 heap 数值。Resource Binding Tier 3 是 bindless material/scene table 的显式 gate。
      sampler table 在 backend-private descriptor storage 按有序 native sampler 状态共享，
      不以逻辑 handle/debugName 为身份；固定数组仍是连续 table。bind group 分配不预占 sampler，
      完整更新先取得共享 table，再原子采用；最后一个 owner 释放且最大使用 fence 已完成后回收。
      部分数组写入只保留状态，完整前不可绑定。默认 SAMPLER heap 仍为 1,024，不因捕获视图数扩容。
      `UniformBuffer` 映射为 CBV table；`CombinedImageSampler` 拆成 SRV table + sampler table；public root signature / PSO 创建会用
      DXIL reflection 校验 register/space/stage visibility 与 `BindGroupLayoutDesc` 一致；
      layout/table 的 stage mask 必须完整覆盖 shader resource 的 stage mask。
- **计划目标**：
    - Bind group layout/push constant contract 由 shader reflection 生成或验证。
    - Frame/global bind group pool、backend descriptor storage、bindless table 和 slot retirement 由 GPU Runtime 管理。
    - `BindlessSlot` 是运行时 GPU descriptor table 引用，不是 `AssetId`，不可序列化。
    - 详见 `03e-descriptor-bindless.md`；本文不重复定义 bindless slot 生命周期。

#### 1.6 Backend Feature Profile 与 Shader Bytecode Contract
- **当前 v0**：
    - `EnumerateAdapters(const Config&)` 提供 window-independent adapter 枚举；config 与后续
      device 创建使用同一份 backend/validation policy，使 backend 能在第一次 capability probe 前
      固定 process-global diagnostics。`AdapterInfo` 只含
      backend-neutral 字段（backend、runtime ordinal、vendor/device id、非持久 UUID/LUID bytes、
      adapter type、dedicated memory、required feature support、`maxTexture2DDimension` 等），
      不暴露 `VkPhysicalDevice`、`IDXGIAdapter*` 或可序列化持久身份。
    - `AdapterSupportsPresentation(adapter, window)` 是 adapter × window 的独立查询；presentation
      能力不写进 adapter 枚举结果。
      D3D12 backend 的 presentation 查询必须复用 selected-adapter resolver，resolver 同时返回
      `IDXGIAdapter1` 与重新验证后的 `AdapterInfo`；禁止 presentation 路径重新构造全 adapter
      列表或重复一套 probe/identity 匹配逻辑。
    - 规范 present-capable device 创建入口是
      `CreateDevice(config, adapter, window)`；兼容入口 `CreateDevice(config, window)`
      只按 `config.preferredBackend` 枚举 adapter、过滤 required features/presentation、用默认策略
      选择 adapter 后委托规范入口。禁止在 config 里持久化 adapter ordinal。
    - `Config::preferredBackend` 选择兼容入口要枚举的 backend。当前 `Backend::Vulkan` 可创建
      完整 command/resource/draw device；Windows 下启用 `DUCT_RHI_ENABLE_D3D12` 时，
      `Backend::D3D12` 可通过 dispatch 枚举 DXGI/D3D12 adapter、执行 presentation 查询，并创建
      present-capable device，并执行 committed/backing/placed resource allocation、
      blocking setup copy/readback helper、blocking multi-copy batch、command-list recording、barriers、SetBindGroup、draw、
      submit/present。选项关闭或非 Windows 构建返回显式 disabled / unavailable，禁止 silent
      fallback 到 Vulkan。
    - 默认 adapter 选择策略是 backend-neutral 纯函数：adapter type rank（discrete > integrated >
      virtual > software/other）+ `maxTexture2DDimension / 1024` 作为主评分，再用 dedicated memory
      和 runtime ordinal 作 deterministic tie-break。主评分保持与旧 Vulkan 选择逻辑等价；旧逻辑在
      同分时未定义，本策略有意固定。
    - `Device` 暴露 backend-neutral device-lost seam：`IsDeviceLost()`、
      `RegisterDeviceLostObserver(callback)`、`UnregisterDeviceLostObserver(id)`。观察者按注册顺序
      snapshot 通知，每个 observer 只通知一次；lost 后注册会立即收到保存的 `DeviceLostInfo`。
      `IsDeviceLost()` 表示后端已终止该设备代：可以是真实 native loss，也可以是排空已提交
      GPU 工作后的软件跟踪失败。设置标志和通知观察者都必须晚于该完成证明，因为观察者、
      residency 回滚和 render-path Shutdown 可以立即释放 GPU 对象并跳过额外等待。
      双后端的软件失败统一经 `DeviceLostObserverRegistry::NotifyAfterGpuDrain`：Vulkan 调
      `vkDeviceWaitIdle`，D3D12 重新 signal/wait 队列 fence，不依赖已损坏的提交跟踪记录。
      native loss 直接通知；排空期间确认 native loss 则保留该原生原因。若既不能排空也未确认
      native loss，进入 Fatal，不能发布允许清理的终态后继续销毁可能仍被 GPU 使用的对象。
      此等待只发生在异常终止边界，不进入正常逐帧路径；CPU FrameLifecycle 的终止仍不构成
      GPU 完成证明。
    - Vulkan backend 在 acquire/present/submit/fence reset/wait 等 Vulkan 失败路径记录
      `VK_ERROR_DEVICE_LOST` 并通过该 seam 通知；D3D12 backend-private
      `rhi::d3d12::DeviceLostTracker` 可将 D3D12/DXGI device-removed HRESULT 和
      `ID3D12Device::GetDeviceRemovedReason()` 收敛为一次性 `DeviceLostInfo` 通知，并已接入
      command-list close/reset、queue/fence/swapchain present、submitted lifetime tracking 与 copy
      helper failure path。
    - Vulkan 与 D3D12 backend error factory 保留 `VkResult` / `HRESULT` native domain、数值与
      source location；operation fallback 不覆盖 host/device OOM 或 device-lost 等具体分类。
      swapchain surface/image 查询失败显式返回，不继续使用默认 format、present mode 或空 image
      list。
    - `PresentationTargetInfo::colorFormat` 表示实际 color-attachment view format，而不是仅表示
      swapchain storage format。Vulkan 的 SDR target 使用 sRGB surface format；D3D12 flip-model
      swapchain storage 保持 `R8G8B8A8_UNORM`，但为 back buffer 创建
      `R8G8B8A8_UNORM_SRGB` RTV，并向 pipeline/FrameGraph 报告 `R8G8B8A8_SRGB`。禁止把 DXGI
      storage 限制泄漏成线性 UNORM attachment，从而让同一线性 shader 输出在 backend 间产生 gamma
      差异。
    - `Device::GetFeatureProfile()` 返回 public RHI 已暴露并由当前 backend 实际实现的 backend、
      push constant/root constant 上限、bind group 数量上限以及 combined-image-sampler /
      bindless / dedicated copy queue / wireframe fill 支持位。`supportsWireframeFill` 表示本
      Device 已启用且能实际执行线框填充，不仅表示物理 GPU 支持。
    - `FeatureProfile::limits` 暴露 backend-neutral alignment：non-coherent
      flush/invalidate atom、dynamic uniform/storage offset、buffer copy offset/row pitch，以及
      placed/backing resource alignment。Upload/readback/runtime code 必须消费这些 device limits，
      不得假设 coherent memory 或硬编码 alignment。
    - `Device::GetPlacedBufferRequirements(desc, domain)` 与
      `GetPlacedTextureRequirements(desc, domain)` 是 placed/backing resource 的公开 preflight
      合同，返回 `PlacedResourceRequirements`：resource kind、required allocation
      size/alignment、memory compatibility mask、domain、mapping coherency 和 budget class。
      FrameGraph、GPU runtime adapter 与测试必须用该 query 填充 backing block / placed resource
      desc；不得从 texture dimensions、generic device limits、Vulkan/D3D12 私有 allocator 状态或
      magic constants 推导。
    - Vulkan backend 使用物理设备 limits 填充 `maxPushConstantBytes` 与 `maxBindGroups`；公共 pipeline/layout validation 不再硬编码 128 bytes。
    - D3D12 public `FeatureProfile` 的可执行上限是
      `maxPushConstantBytes = 128`，`maxBindGroups = 8`，
      `supportsSeparateTextureSampler = false`，`supportsCombinedImageSampler = true`，
      `supportsWireframeFill = true`（D3D12 恒支持）；
      acceleration structure 与 memory budget capability 来自实际 backend capability probe。
      `supportsBindless` 与 `supportsDedicatedCopyQueue` 仍保持 false，直到 product bindless table
      与 dedicated queue submit contract 接通。
    - Vulkan upload/copy path 当前仍是 graphics queue 上的 immediate synchronous copy；
      `CopyBufferToTexture` 支持显式 mip/array layer、tight 或 `bufferRowLength` 描述的
      buffer-to-image copy region，并按目标格式验证源数据范围；当前支持的 upload/copy
      格式范围为 RGBA8、BGRA8、RGBA16F、R16G16F 以及 BC1/3/5/7/BC6H。
      因 public RHI 未暴露 dedicated copy queue 调度/提交接口，`supportsDedicatedCopyQueue`
      必须保持 `false`，即使物理设备存在 dedicated transfer queue。
    - Texture readback 公共合同已落地：`ReadBuffer(handle, offset, dst span)` 从
      `MemoryUsage::GpuToCpu` buffer 读回字节；`CopyTextureToBuffer(src texture, dst buffer, region)`
      把 texture subresource copy 到带 `BufferUsage::TransferDst` 的 buffer，texture 必须带
      `TextureUsage::TransferSrc`。两者都是 blocking submit+wait 的
      **工具/验证/离线路径，非逐帧热路径**（合同注释明确声明，禁止用于 per-frame readback）。
      `BufferTextureCopyRegion::bufferRowLength` 用来描述 row padding，并必须满足
      `DeviceLimits::bufferCopyRowPitchAlignment`。Vulkan texture copy 对 source texture 做真实
      layout snapshot/restore：copy 前 `oldLayout -> TRANSFER_SRC_OPTIMAL`、copy 后还原回
      `oldLayout`，stage/access 由 layout helper 推导，tracking layout 保持不变（不固定转回
      `SHADER_READ_ONLY_OPTIMAL`）。D3D12 texture copy 使用 D3D12 row-pitch/placement alignment，
      并在 active frame 内显式拒绝这些阻塞 helper，要求产品路径改走 command list / FrameGraph。
      支持格式与 upload 一致（含 BC）；depth/stencil 是已知后续缺口，
      当前显式返回错误。
    - `ShaderModuleDesc` 包含 `format`、`bytecode`、`entryPoint` 和 debug name。`format` 默认
      `ShaderBytecodeFormat::Undefined`，调用方必须显式选择 `Spirv` 或 `Dxil`。Vulkan backend 只接受
      `ShaderBytecodeFormat::Spirv`；D3D12 backend 只接受 `ShaderBytecodeFormat::Dxil`。
      D3D12 DXIL reflection 交给 `IDxcContainerReflection` 前必须使用 backend-owned COM blob
      保存一份 bytecode；禁止用借用外部 span 的栈上 fake blob 假设 DXC 不保留引用。
- **约束**：
    - backend 不支持的 shader bytecode format 必须返回显式错误；禁止 silent fallback 到其他格式或默认 shader。
    - public RHI 不暴露 Vk/D3D12 native adapter、shader module、descriptor heap 或 root signature 对象。
    - `duct_rhi` 只声明 public factory / adapter seam；定义必须在 `duct_rhi_dispatch`。具体 backend
      只暴露具名工厂，不能重新定义 `rhi::CreateDevice`。
    - D3D12 backend 当前承诺 present-capable device path、public committed/backing/placed
      buffer/texture/sampler resource path、public bind group descriptor update、DXIL shader module、
      pipeline layout/root signature、graphics PSO 创建、blocking setup/tooling copy/readback helper、
      `BeginCommandList`、`TransitionResources`、`SetBindGroup`、`Draw`/`DrawIndexed`、push constants
      和 `SubmitAndPresent`，并支撑当前 Forward D3D12 product path。AS storage/barrier execution、
      dedicated async queue、shader-visible bindless product table、深度 copy/readback 和更完整
      image-diff/perf gates 仍是显式缺口。
      D3D12 submit 使用 per-frame command allocator 与 per-frame fence slot：command list 执行并完成
      本批所有 `Present` 后才向同一 direct queue signal，所得 common progress 同时作为 frame slot、
      submitted resource last-use 与 acquired target post-present completion frontier；下一次 active
      presentation batch 复用该 slot 时才等待；
      `Present` 失败也保留已提交 slot fence 并推进 frame slot；`ID3D12GraphicsCommandList::Close`
      失败会丢弃并重建 command list，避免复用不可再 reset 的对象；pending resize 只轮询目标的
      post-present frontier，未完成时返回 target-local `NotReady`，不会阻塞其他 target。只有显式
      `WaitIdle()`、teardown 或获批的 retirement drain safe point 才执行全队列 flush，禁止常规
      resize 或每帧 present 强制 `WaitForGpu()`。
      `Device::WaitForFrameCompletion(FrameResourceContext)` 是 backend-neutral frame
      retirement 合同：调用方只能在真实 backend fence 已 signal 后把对应 render-core
      frame token 标记为 GPU retired，不能在 submit/present 后立即伪造退休。当前 Vulkan 与
      D3D12 实现只接受由成功 Active presentation batch 产生的 present-capable frame-ring context；无
      presentation target/headless frame completion 不是当前 public contract。
    - `SubmitAndPresent()` 返回强类型 `SubmitPresentationBatchOutcome`：外层 `Err` 仅表示确定未提交；
      `Ok` 必然表示 native submission 已发生，并进一步区分带 common progress + complete per-target facts 的
      `SubmittedPresentationBatch` 与 terminal `UntrackableSubmission`。每个 target fact 再区分 Presented、
      NotPresented 与 Failed；untrackable 不伪造 progress，且必须携带完整 `DeviceLost` Error。上层禁止再
      通过调用前后 progress 差值推断提交事实，也禁止把已提交失败路径按 never-submitted cancel/释放。
      SDL/Win32 HWND 提取保持 backend-private，public RHI / platform header 不暴露 SDL 或 HWND。
    - D3D12 debug mapping 已定义在 backend-private pre-device bootstrap：
      final executable 导出由 vcpkg `directx-headers` 的 `D3D12_SDK_VERSION` 驱动的
      `D3D12SDKVersion` 以及 `D3D12SDKPath=.\\D3D12\\`；构建系统把同一
      `directx12-agility` 包的 Core/SDK Layers 部署到该目录。SDK 升级必须原子更新 header、runtime 与
      export，不允许回退到宿主系统一组可能不匹配的 DLL。
      `Config::validationPolicy` 的 process-global policy 必须在 adapter enumeration 或
      adapter-explicit creation 触发任何 `D3D12CreateDevice` probe 前固定；同一进程重复相同 policy
      幂等，首次 probe 后切换 policy 显式返回 `InvalidState`，禁止迟启 debug layer。
      `Required` policy 对 D3D12 debug layer、`ID3D12InfoQueue` 与 DXGI teardown diagnostics
      fail-closed；GPU-based validation 会在可用时启用并记录，但当前不属于 required baseline。
      device 创建后保留有界 `ID3D12InfoQueue`，teardown 后通过 lifetime-stable diagnostics handle
      形成 finalized report；warning/error/corruption、dropped message 或 overflow 都会使 strict
      workload 失败，但不把普通 validation message 强制升级为不可恢复的进程 break。
      `Config::enableDebugLabels` 控制
      D3D12 object `SetName()`。fence wait 必须先识别 `GetCompletedValue()==UINT64_MAX` 的
      device-removed sentinel，并在有界等待间隔复查 `GetDeviceRemovedReason()`；device loss 返回 typed
      error，不得被单调值比较误判为已完成，也不得只靠无限阻塞暴露。PIX event markers 仍等待真实
      command recording path。

#### 1.6 管线状态对象 (PSO)
- **PSO 状态封装**：
    - `GraphicsPipelineDesc::fillMode`（已实现）：`FillMode::{Solid, Wireframe}`，默认 Solid。
      Vulkan 映射为 `VK_POLYGON_MODE_FILL / LINE`；Device 创建时从已查询的
      `physicalInfo.features.fillModeNonSolid` 选择启用，成功后发布
      `FeatureProfile::supportsWireframeFill`。D3D12 映射为
      `D3D12_FILL_MODE_SOLID / WIREFRAME`，该能力位恒为 true。
      公共 `Device::Create*` 入口（含 `CreateSampler`、`CreateBindGroupLayout`）的失败优先级在
      两个后端一致：NotInitialized → DeviceLost → InvalidData → 原生创建失败。
      `CreateGraphicsPipeline` 的 InvalidData 校验先 `rhi::Validate`，后
      `ValidateGraphicsPipelineSupport`。Vulkan 的两个校验在 `PipelineManager` 的 device-lost
      检查之后执行，能力从 Device 所有的 `FeatureProfile` 借用；D3D12 在 Device 入口执行同一顺序。
      `rhi::Validate` 拒绝非法 fillMode；Wireframe 缺能力返回 Rendering/InvalidData，明确要求
      fillModeNonSolid / wireframe fill capability，不静默回退。填充模式不限制 topology。
      真实消费者包括 Forward 的逐 view Wireframe 路径。
    - `GraphicsPipelineDesc::cullMode` / `frontFace`（已实现）：
      `CullMode::{None, Front, Back}`、`FrontFace::{CounterClockwise, Clockwise}`，
      默认 None / CounterClockwise，保持既有调用方行为。Vulkan 直接映射
      `VkCullModeFlags` / `VkFrontFace`；D3D12 映射 `D3D12_CULL_MODE` /
      `FrontCounterClockwise`。未知枚举沿用后端 FillMode 映射的 Fatal 边界。
      `PipelineCacheKey` schema 2 将两个字段纳入 equality、hash 与兼容报告。
      Vulkan 使用正高度 viewport，逻辑投影在 Y 轴取负；D3D12 使用同一逻辑投影，
      HLSL vertex stage 仅经既有 `DuctLogicalClipToD3D12NativeClip` 翻转 clip Y 一次。
      两后端按同一 authored CCW 三角形及逻辑投影验证正面约定，不在 PSO 映射增加后端翻转。
      可配置线宽仍未实现：lineWidth 1.0，不启用 wideLines。
    - `DepthStencilState`：深度测试开关、深度写入、比较函数（Less, Equal, etc.）。
    - `ColorBlendState`（v0 已实现，见下节）：单 color attachment 混合状态。
    - `MultisampleState`：采样数、Alpha-to-Coverage 开关。
- **特化常量 (Specialization Constants)**：
    - 允许在创建管线时注入常量值（如最大光源数、是否开启阴影）。
    - 驱动程序在编译时根据常量值进行分支优化 and 死代码剔除。
- **管线缓存边界**：
    - 当前 v0 尚未实现 runtime pipeline cache、磁盘持久化、prewarm 或 cache stats。
    - 未来 cache key 必须包含 shader bytecode hash、reflection layout hash、render target formats、fixed function state、feature profile 和 engine ABI version。
    - Driver pipeline cache blob 只作为 backend/runtime 性能缓存，不是资产数据库或跨设备稳定数据。
    - 详见 `03f-pipeline-cache.md`。

#### 1.6.1 ColorBlendState 公共合约 (v0)

`GraphicsPipelineDesc` 中的 `colorBlend` 字段控制单 color attachment 的混合状态，定义于 `engine/rendering/rhi/rhi_pipeline.h`。

```
struct ColorBlendState {
    bool blendEnable = false;           // 默认禁用，保持现有 pipeline 行为不变
    BlendFactor srcColorBlendFactor;    // 默认 One
    BlendFactor dstColorBlendFactor;    // 默认 Zero
    BlendOp     colorBlendOp;          // 默认 Add
    BlendFactor srcAlphaBlendFactor;    // 默认 One
    BlendFactor dstAlphaBlendFactor;    // 默认 Zero
    BlendOp     alphaBlendOp;          // 默认 Add

    static constexpr ColorBlendState AlphaBlend() noexcept;  // 标准预混合
};
```

**关键契约：**

- 默认值 `ColorBlendState{}` 等价于 `blendEnable = false`，不影响任何已有 pipeline。
- `AlphaBlend()` 预设：`srcColor=SrcAlpha, dstColor=OneMinusSrcAlpha, colorOp=Add, srcAlpha=One, dstAlpha=OneMinusSrcAlpha, alphaOp=Add`。此预设等价于标准 Porter-Duff "over" 操作（src 在 dst 之上的 premultiplied alpha 兼容混合）。
- `ColorBlendState` 仅包含 backend-neutral 枚举与 bool，**不含任何 Vulkan 类型**。Vulkan mapping（`VkPipelineColorBlendAttachmentState`）全部在 backend-private `vk_common.h::ToVkColorBlendAttachment()` 中完成，不暴露于公共 RHI 接口。
- colorWriteMask 恒为 RGBA 全通道写入；v0 不支持 per-channel mask 控制。
- 当前 v0 仅支持单 color attachment。multi-attachment 混合状态为未来扩展目标。
- **消费方（E1）**：`duct_imgui_backend` 的 ImGui pipeline 显式使用 `ColorBlendState::AlphaBlend()`；其余既有 pipeline 不设置该字段，保持默认禁用，行为不变。ImGui 顶点数据在 CPU 端重打包为 RHI 支持的浮点格式（pos/uv→`Float32x2`，col `ImU32`→`Float32x4`），索引 `ImDrawIdx` 加宽为 `uint32`——E1 不扩展 RHI `VertexFormat` 或 index 类型。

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
    - 将多个 `CommandList` 的提交合并为一个 `VkSubmitInfo`。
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

**Frame Graph 是渲染的编排核心** , 声明每个 Pass 的输入/输出资源，目标能力是自动处理资源生命周期、Barrier 插入和内存别名。RF-00 锁定后，FrameGraph 是 frame resource state、pass scheduling、barrier、lifetime、aliasing 和 queue scheduling 的最终 owner；局部 pass 只能声明资源需求和执行体，不能私自拥有跨 pass 状态转换、临时资源生命周期或 aliasing 策略。

> FrameGraph 的完成度见 [IMPLEMENTATION_STATUS.md](../IMPLEMENTATION_STATUS.md)。
>
> 合同边界：FrameGraph handle 是帧图编译期/执行期的虚拟资源引用，不是 RHI persistent resource handle，也不是可落盘 ID。`ImportTexture()` / `ImportBuffer()` / `ImportPresentationTarget()` 只把已有 RHI resource/target 的访问关系纳入 compile plan；imported texture 必须携带 backend-neutral ownership、extent、output kind/policy、concrete initial RHI state，以及 current-frame viewport 需要的 frame serial/slot；imported buffer 必须携带 ownership、size、usage、concrete initial RHI state 和 current-frame identity（如适用）；presentation target 必须携带 explicit `PresentationTargetHandle`、imported current-frame lifetime、`Present` initial state 和 current frame identity。history resource 必须通过 `ImportHistoryTexture()` / `ImportHistoryBuffer()` 显式导入并声明初始化状态。FrameGraph Compile 保持 device-free；真实 transient texture/buffer allocation、pool reuse、GPU Runtime ledger binding 和 retirement 由 `duct_render_transient_runtime` 与 concrete pipeline owner 驱动。没有物理 backing 的 transient barrier、AS/scratch physicalization、AS barrier 和 queue sync point 都是显式错误，不会 silently ignored。

#### 2.1 编译流程 (Compilation Process)
1. **Setup 阶段（RF-09 foundation 已实现）**：
    - 每个 Pass 通过 `Builder::BeginPass(name, type, execute)` 注册。
    - `builder.Read(resourceHandle, state, stage, queue)`：声明读取，必须提供 backend-neutral access stage 与 queue intent，返回 `Result<void>`。
    - `builder.Write(resourceHandle, state, stage, queue)`：声明写入，必须提供 backend-neutral access stage 与 queue intent，返回 `Result<void>`。
    - `builder.SetColorAttachment(resourceHandle, loadOp, storeOp)`：声明 color attachment，返回 `Result<void>`。
    - `builder.SetDepthAttachment(resourceHandle, loadOp, storeOp)`：声明 depth attachment，返回 `Result<void>`。
    - `builder.CreateTexture(desc)`：声明 transient texture，返回 `Result<ResourceHandle>`，声明期拒绝 zero extent、`Format::Undefined`、非 transient lifetime 或非法 ownership。
    - `builder.CreateBuffer(desc)`：声明 transient buffer，返回 `Result<ResourceHandle>`，声明期拒绝 zero size、missing usage、非 transient lifetime 或非法 ownership。
    - `builder.CreateAccelerationStructure(desc)` / `builder.CreateScratchBuffer(desc)`：声明 AS/scratch virtual resource，返回 `Result<ResourceHandle>`，声明期拒绝 zero size 或非法 lifetime/ownership。
    - `builder.ImportTexture(name, textureHandle, desc)`：显式导入调用方持有的 persistent RHI texture。
    - `builder.ImportBuffer(name, bufferHandle, desc)`：显式导入调用方持有的 persistent RHI buffer。
    - `builder.ImportHistoryTexture()` / `builder.ImportHistoryBuffer()`：显式导入 owner-managed history resource。首写屏障从声明的初始状态开始（例如 Vulkan `Undefined`、D3D12 `Common`）；资源状态不代表内容可读。无生产记录的历史须先写后读；已有内容时声明 concrete initial state、producer frame serial 和 texture extent serial（如适用）。
    - `builder.ImportPresentationTarget(name, target, desc)`：显式导入有效 presentation target；desc 必须声明 imported current-frame lifetime、extent、format、output kind/policy、`Present` initial state 和 current-frame identity。
    - 无 active pass、空 pass 名、空 callback、无效 resource/target handle、`Undefined` state、缺失 stage/queue、invalid imported ownership、zero extent/zero size、missing buffer usage、missing imported initial state、presentation target 不是 current-frame lifetime、initial state 不是 `Present`、invalid viewport one-frame-latency policy 或同 pass 冲突访问都会返回显式错误，不再静默忽略。
2. **Compile plan 构建（RF-09 foundation 已实现）**：
    - `FrameGraph::Compile()` 构建并存储 backend-neutral `CompilePlan`。
    - `FrameGraph::GetCompilePlan()` 在未 compile 或 compile 后 mutation 时返回 `Err(InvalidData)`。
    - plan 记录 pass 顺序、declaration index、canonical `uses` 向量、resource kind、imported texture/buffer handle、access intent/stage/queue、ownership/lifetime/output policy/frame serial/slot、buffer size/usage、first writer、last reader 和 lifetime interval 元数据，并提供 read/write/color/depth attachment accessor。
    - plan 生成 `Barrier`、`QueuePlan`、`ExecutionPlan`、`AliasPlan`、pass culling diagnostic 和 `DebugDump`；compile 失败时也能通过 dump 解释 pass/resource/failure reason。
    - transient resource read-before-write、同 pass 冲突访问、imported output final-state policy、queue transfer、AS build/update/read barrier 和 scratch lifetime 都在 compile 阶段显式校验或表达。
3. **依赖/执行计划（RF-09 foundation 已实现）**：
    - 当前 plan 保持声明顺序作为稳定执行顺序，但会基于资源读写关系做 live root 传播。
    - 未使用输出 pass 可剔除；side-effect pass、present/imported-output pass 和 read-only inspection pass 会保留，避免 silent drop。
4. **生命周期分析与物理化计划（RF-09/RF-11.2 foundation 已实现）**：
    - compile plan 记录 transient/imported/history/scratch/AS resources 的 first writer、last reader 和 lifetime interval。
    - RF-11.2 后 aliasing/reuse 已从 conservative-no-reuse 升级为真实 physical aliasing：`PhysicalizationPlan` 由 device-read-only planner (`BuildPhysicalizationPlan`) 基于 post-cull lifetime intervals、RHI `MergePlacedRequirements` 和 initialization proof 生成 alias groups；`Physicalize` 步骤通过持久化 `TransientResourcePool` 将 plan 绑定到真实 backing block 和 placed resource。Compile 仍保持 device-free，`AliasPlan` 仍为 conservative-no-reuse（physical aliasing 由 planner 决定，不是 Compile）。
5. **内存别名计算（RF-11.2 已实现）**：
    - 基于生命周期区间，将不重叠的资源分配到同一块物理内存偏移上。
    - alias group 成员共享 offset=0 的 backing range（aliasing 语义，不是 sub-allocation）。
    - initialization proof 要求：color/depth attachment 的 `LoadOp::Clear` → `Clear`，`LoadOp::DontCare` → `Discard`；`LoadOp::Load` 或 generic `Write` 无法证明完全覆盖 → 拒绝 aliasing。depth-stencil dual-aspect 规则已就位（当前 RHI 只有 depth-only 格式，规则为前瞻性）。
    - aliasing barrier 在 `Execute` 中于 after-resource 首次使用前发出（`ResourceBarrierKind::Aliasing`）。
    - 持久化 `TransientResourcePool` 由 concrete render pipeline 持有；当前 Forward pipeline 在 `render_pipeline_forward::PipelineInstance` 内拥有 pool 和 GPU Runtime ledger sink，并通过 render-runtime neutral controls 订阅 `FrameLifecycle` retirement。Application adapter 只传递 frame-resource context 与 GPU retirement token，不拥有 pool。

#### 2.2 资源句柄 (Resource Handles)
- **虚拟资源 (Virtual Resources)**：
    - Frame Graph 中使用的句柄不等同于 `rhi::TextureHandle` 或 `rhi::BufferHandle`。
    - 句柄可以描述未来由 Frame Graph 分配的 transient resource，也可以描述通过 `ImportTexture()` / `ImportBuffer()` / `ImportPresentationTarget()` 导入的现有 texture/buffer/presentation target。
- **瞬时资源 (Transient)**：
    - 仅在单帧内有效的资源；RF-11.2 后由 `BuildPhysicalizationPlan` + `Physicalize` 通过 RHI placed resource 分配真实物理内存，并通过持久化 `TransientResourcePool` 跨帧复用。alias group 内不重叠 lifetime 的资源共享同一 backing range。
- **导入资源 (Imported)**：
    - 调用方或 backend 已拥有的 `rhi::TextureHandle`、`rhi::BufferHandle` 或 `rhi::PresentationTargetHandle`。
    - Frame Graph 记录访问、attachment 和 first/last use 元数据，但不接管 lifetime。
- **持久资源 (Persistent)**：
    - 跨帧存在的资源（如 history buffer、scene/viewport target），需由 owner 手动管理生命周期，并在每帧 build 时显式导入。
- **资源版本化**：
    - 每次写入资源都会产生一个新版本，确保依赖关系的正确性。

#### 2.3 Pass 声明细节
- **RenderPass 属性**：
    - `Name`：调试名称。
    - `Type`：当前 API 为 `Graphics`, `Compute`, `Copy`。
    - `ExecuteCallback`：包含实际录制逻辑的 Lambda 或函数对象。
- **附件操作**：
    - `LoadOp`：`CLEAR` (清空), `LOAD` (保留旧内容), `DONT_CARE` (不关心)。
    - `StoreOp`：`STORE` (保存结果), `DONT_CARE` (丢弃结果)。
- **异步计算标记**：
    - 标记 Pass 是否可以在 Compute Queue 上异步执行。

#### 2.4 内存别名算法 (Memory Aliasing)
- RF-09 compile plan 仍输出 conservative `AliasPlan`：Compile 不读取 device，不分配 GPU resource，也不把 physical aliasing 写回 compile-time alias plan。
- RF-11.2 physicalization plan 已启用 texture/buffer physical aliasing：planner 在 Compile 后读取 RHI placed-resource requirements，基于 live lifetime interval、memory compatibility、full resource signature 和 initialization proof 生成 alias group；runtime physicalization 通过 `TransientResourcePool` 创建或复用 backing/placed resources，并把 aliasing barrier 交给 Execute。

- **区间图着色算法**：
    - 将资源视为节点，如果两个资源的生命周期重叠，则在它们之间连线。
    - 目标是给节点着色（分配内存块），使得相邻节点颜色不同。
- **显存节省**：
    - 在复杂的渲染管线中，通过内存别名可以节省 40%-60% 的临时纹理显存。
- **Placed-resource aliasing**：
    - alias group 成员必须共享同一 backing offset=0。这是 aliasing，不是 packed sub-allocation。

#### 2.5 屏障自动生成 (Automatic Barrier Generation)
- RF-11 Phase 1 后，FrameGraph compile plan 已生成 backend-neutral `Barrier`，不暴露 Vulkan-only public shape，也不排除 D3D12 resource-state model。当前执行路径通过 `CommandList::TransitionResources` 消费 backed texture/presentation target 和有物理 handle 的 buffer/scratch barrier batch；AS barrier 保留公共 kind，但在物理 AS backing owner 落地前执行时返回显式错误。backend 未支持的 barrier kind、缺失 physical backing 和 async queue sync 均返回显式错误。
- **状态机跟踪**：
    - Frame Graph 维护每个资源的 compile-time state；transient resource 从 `Undefined` 开始，imported texture/buffer/presentation target 从 desc 声明的 concrete initial RHI state 开始。
    - 在 Pass 切换时，对比当前状态与 Pass 所需状态，生成共享 barrier plan；当前 texture/presentation-target barriers 映射到显式 `RenderingAttachmentTarget` transition，buffer/AS barriers 使用同一 public contract。
- **Final-state policy**：
    - swapchain output 结束为 `Present`。
    - viewport/capture/offscreen color output 结束为 `ShaderRead`。
    - depth attachment 不被 offscreen color policy 强制转为 shader-read。
- **队列同步**：
    - Graphics/Compute/Copy queue intent 变化会生成 `QueuePlan` sync point；当前 `FrameGraph::Execute()` 对非空 sync point 返回 `Err(InvalidData)`，直到真实 async scheduling、timeline wait/signal 和 queue ownership transfer 落地。

#### 2.6 执行与录制 (Execution)
- **动态渲染集成**：
    - 使用 `vkCmdBeginRendering` 替代复杂的 RenderPass 对象。
    - Frame Graph 自动填充 `VkRenderingInfo` 结构体。
    - 当前 dynamic rendering 支持单 color attachment 加可选 depth attachment，或 `hasColor=false` 的 depth-only。
      无颜色时 color format 为 Undefined，允许不提供 fragment shader，仍必须提供 depth。Color
      attachment target 可为显式 `PresentationTargetHandle` 或 `TextureHandle`；depth attachment
      target 仅支持 `TextureHandle`。Texture target 必须声明目标
      纹理、匹配格式和非 Present 的最终状态，例如 SceneColor 渲染后转为 `ShaderRead` 供
      tonemap 采样，SceneDepth 渲染后转为 `DepthAttachment`。
    - `RenderingInfo::hasDepth = false` 保持与 B26 前完全相同的 color-only 行为；所有现有
      triangle / textured-quad / tonemap pass 不受影响。
    - `GraphicsPipelineDesc` 携带 `DepthStencilState`（默认关闭），现有 color-only pipeline
      无需修改描述符即可继续工作。
    - RHI 公共 API 暴露 `Format::D32_SFloat`、`ResourceState::DepthWrite` 和
      `IsDepthFormat(Format)` 分类器；无 Vulkan 类型泄漏到公共 RHI 头文件。
    - Depth image layout 转换使用 depth aspect，通过与 color texture 相同的 per-submit
      layout-commit 机制提交。
- **命令流顺序**：
    - 当前 v0 按 compile plan 中的 live execution plan 调用 Pass 的执行回调；每个 live pass 前先执行该 pass 的 backed texture/presentation-target barriers，所有 live pass 完成后执行 final-state barriers。
    - FrameGraph-managed pass 的 `RenderingInfo::transitionPolicy` 必须设置为 `External`，避免 Vulkan dynamic rendering 在 FrameGraph barrier 之外再做 Begin/EndRendering 隐式 transition。非 FrameGraph local helper path 保持默认 `Automatic`。
    - 未来 DAG compiler 落地后，执行顺序才可改为拓扑排序结果。

#### 2.7 缓存机制 (Caching)
- **结构 Hash**：
    - 对所有 Pass 的输入输出关系进行 Hash。
    - 如果 Hash 未变，跳过耗时的编译阶段。
- **失效触发**：
    - 当窗口缩放、管线变更或 Pass 逻辑改变时，触发重新编译。

---

### 7. Shader System

> 当前边界：运行时 Vulkan 路径只加载已提交 `.spv`，不提供 runtime shader compiler，也不使用
> reflection 生成 bind group layout。D3D12 D1 slice 加了 backend-private DXIL
> reflection metadata 提取，并用它验证 root-signature/PSO construction proof；尚未把
> reflection 升级为 public runtime layout owner。以下编译、反射、热重载和
> variant 控制为计划目标；进入 Scene Renderer 长期路径前，bind group layout 与 push constant
> contract 必须由 reflection 生成或验证。

#### 7.1 编译管线 (Compilation Pipeline)
1. **源码处理**：
    - 支持自定义预处理器，处理 `#include` 和宏替换。
    - 支持 `#pragma duct include`.
    - 自动注入全局 Uniform 定义（如 `PerFrameData`）。
2. **前端编译**：
    - 调用 `shaderc` (GLSL) 或 `DXC` (HLSL) 生成 SPIR-V.
3. **反射阶段**：
    - 使用 `SPIRV-Cross` 提取 Bind Group Layout、Push Constants 和特化常量.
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
    3. 在当前帧结束，GPU 空闲时，更新相关 PSO 引用.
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

### 9. 坐标系定义 (Coordinate Systems)

| 坐标系 | 定义 | 备注 |
|--------|------|------|
| **World Space** | 右手系，Y 轴向上 | 引擎统一空间 |
| **View Space** | 相机位于原点，看向 -Z | 观察空间 |
| **Clip Space** | Vulkan 标准：Z 范围 [0, 1] | 投影后空间 |
| **NDC Space** | X, Y 范围 [-1, 1]，Y 向下 | Vulkan 屏幕空间 |

产品 shader ABI 以该 **Duct logical clip/NDC** 为唯一上游约定。Vulkan GLSL 直接输出它；D3D12 的
正高度 viewport 对 native NDC Y 使用相反方向，因此所有产品 HLSL vertex stage 必须恰好一次调用
`shaders/src/common/duct_d3d12_clip_space.hlsli` 的 `DuctLogicalClipToD3D12NativeClip` 后再写入
`SV_Position`。不得以 ImGui 投影常量、UI 坐标、camera/projection matrix 或单个 pass 的局部翻转替代这条
backend ABI 边界。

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

### 11. 内存管理策略 (Memory Management)

Duct Engine 的 Vulkan production buffer/texture allocation 使用 backend-private **Vulkan Memory Allocator (VMA)** wrapper。VMA object/header 不进入 public RHI 或 GPU runtime；budget tracking、pressure signal、deferred destruction 和 transient aliasing 的权威合约见 `03g-gpu-memory.md`。

#### 1.1 内存池划分
- **Default Pool**：用于长生命周期的资源（如持久纹理、缓冲区）.
- **Transient Pool**：用于 Frame Graph 管理的瞬时资源，支持内存别名.
- **Upload Pool**：用于 CPU 到 GPU 的数据传输，映射为 Host Visible.
- **Readback Pool**：用于 GPU 到 CPU 的数据回读.

#### 1.2 预算管理
- 实时监控 `VkPhysicalDeviceMemoryProperties`.
- 当显存占用超过 80% 时，触发上层系统的资源回收.

---

### 14. 详细 RHI 接口定义 (RHI API Detail)

> **按照 error-policy.md 规范，资源创建、编译、映射等可能失败的操作返回 `Result<T>`。设备状态查询保留原始返回类型。**
>
> 公共 API 使用 handle-based 资源模型：`BufferHandle`、`TextureHandle`、`SamplerHandle`、`ShaderHandle`、
> `PipelineHandle`、`BindGroupLayoutHandle`、`BindGroupHandle` 和 `PresentationTargetHandle`。present-capable
> 设备创建入口为 `CreateDevice(config, adapter, window) -> Result<DeviceCreateResult>`；
> `CreateDevice(config, window)` 在内部枚举并选择 adapter 后委托该入口。完整签名以公共头为准。

公共合同以这些头为准：[rhi_device.h](../../../engine/rendering/rhi/rhi_device.h)、[rhi_command_list.h](../../../engine/rendering/rhi/rhi_command_list.h)、[rhi_rendering.h](../../../engine/rendering/rhi/rhi_rendering.h)、[rhi_resource_desc.h](../../../engine/rendering/rhi/rhi_resource_desc.h)、[rhi_timestamp.h](../../../engine/rendering/rhi/rhi_timestamp.h)（`kApiVersion = 13`）。

`CommandList` 的纯虚方法：

- `Begin`
- `End`
- `ResetTimestamps`
- `WriteTimestamp`
- `ResolveTimestamps`
- `BeginRendering`
- `EndRendering`
- `TransitionResources`
- `CopyTextureRegion`
- `SetPipeline`
- `SetViewport`
- `SetScissor`
- `SetVertexBuffer`
- `SetIndexBuffer`
- `SetBindGroup`
- `Draw`
- `DrawIndexed`
- `PushConstants`

公共 RHI 当前没有 indirect draw 和 mesh shader；它们属于未开始的渲染扩展，不在本合同内。
compute dispatch / pipeline 已由上方“当前 compute 合同”定义。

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
        BindingType type;
        uint32_t count;
        ShaderStage stages;
    };
    
    struct PushConstant {
        std::string name;
        uint32_t offset;
        uint32_t size;
        ShaderStage stages;
    };
    
    std::vector<Binding> bindings;
    std::vector<PushConstant> pushConstants;
    std::string entryPoint;
};
```

---

### GPU timestamp 合同

- `DeviceLimits` 的 `timestampQueries`、`timestampPeriodNs`、`timestampValidBits` 描述当前
  graphics queue 的真实 timestamp 能力。Vulkan 取所选 queue family 的有效位数与设备
  `timestampPeriod`；D3D12 取 direct queue 的 `GetTimestampFrequency()`，周期为
  `1e9 / frequency` ns，有效位宽 64。所有读出计数按有效位宽 mask，时间差按无符号回绕换算；
  一次测量范围必须短于计数器的完整周期。
- `CreateTimestampQueryPool({count, debugName})` 返回 generation-checked
  `TimestampQueryPoolHandle`。未初始化、设备丢失、unsupported/非法描述和 native 创建失败分别
  按错误策略返回；当前 unsupported 对应 `InvalidData`，不返回空句柄。池销毁前调用者必须退休
  所有已录制/提交的使用；Application 在现有 GPU shutdown 退休边界之后销毁计时器。
- `ResetTimestamps` 在 rendering scope 外录制。Vulkan 使用 `vkCmdResetQueryPool`；D3D12
  没有 timestamp reset 命令，验证并清除结果跟踪后不录 native 命令，`EndQuery` 会覆盖槽。
  `WriteTimestamp` 在 Vulkan 使用 `vkCmdWriteTimestamp2(ALL_COMMANDS)`，在 D3D12 使用
  `EndQuery(TIMESTAMP)`。
- `ResolveTimestamps` 也在 rendering scope 外录制。D3D12 使用 `ResolveQueryData` 写入池创建时
  分配并 persistent-map 的专用 readback buffer；Vulkan host query read 直接读取池，resolve
  是经过验证的空操作。不扩通用 map API，不使用 `ReadBuffer` 作逐帧读回。
- `ReadTimestamps(pool, first, count, out)` 非阻塞，调用者只在关联 slot 的已提交工作退休后读取。
  未提交、尚未退休或 native availability 未就绪返回 `Ok(false)`，不改输出 span。Vulkan 使用
  `64_BIT | WITH_AVAILABILITY`，不带 `WAIT`；D3D12 在 fence progress 证明完成后读取 mapped
  内存。错误保持 `Err`，不把 native 故障当成“未就绪”。
- `Application::Impl` 跨帧持有一个 `GpuFrameTimer`，默认开启。池按 frame slot 分段，每段
  `2 + 2 * passLimit` 个查询，池容量1,024；普通帧最多记录64个pass，CPU详细采样开启时记录至1,024个，覆盖Bake多面捕获；超过
  上限显式报告 `truncated`，不越界。复用 slot 时，在既有 fence 等待之后先读上一轮，再 reset
  并写 frameBegin；frameEnd/resolve 在 `CommandList::End` 前录制。结果携带 RHI frameSerial，
  延迟 framesInFlight 帧读回。Application 的只读快照显式区分 Unavailable/Waiting/Ready。
  unsupported 不创建计时器，启动只记一条 INFO，产品帧继续正常提交。
- `Graph::Execute` 接收可空的计时 span，统一包围每个执行 pass；pass 声明不增加计时字段。
  passBegin 在本 pass 的前置屏障（包括 aliasing barrier）之前，passEnd 在回调成功返回之后。
  因此每个 pass 自己承担前置屏障时间。`editor_swapchain` 内的 `RenderFinalizedFrame` 按现有
  接线计入这一 pass，没有按名称过滤或将 UI 移出图。
- `unattributedGpuNs = frameGpuNs - Σpass.gpuNs` 只表示整帧 timestamp 范围中没有被任何
  已计时 pass 范围覆盖的工作，正常包括 `ExecuteFinalBarriers` 和图外录制工作，不代表全部屏障
  或全部 UI 时间。截断时还包含未计时 pass 的工作，不能把截断结果当完整分解。Σpass 大于
  frame 返回明确错误，不夹成零、不分摊余量。frame 范围不包含 Present、排队等待和 CPU 时间。
- `ReadTimestampClock()` 是产品计时和 profiling 共用的可选 native CPU/GPU 时钟相关样本，不测量帧时间。
  D3D12 使用 `GetClockCalibration`，Vulkan 在支持时启用 calibrated timestamps
  扩展并使用 QPC（Windows）/CLOCK_MONOTONIC（Linux）域。native calibration 不可用显式报告，
  不影响引擎 timestamp 计时。`DUCT_ENABLE_PROFILING` 下，Tracy 通过 `TracyC.h` 手动接口创建
  context、做一次 calibration，并消费同一池的 pass timestamp；不创建第二套 query，也不引入
  `TracyVulkan.hpp` 或 `TracyD3D12.hpp`。关闭 profiling 时 zone 接线不参与编译。
- `PresentationTargetInfo::actualPresentMode` 是实际协商的呈现模式。Vulkan 的 FIFO fallback
  保持原策略；D3D12 在 tearing 支持时为创建/ResizeBuffers 保留 ALLOW_TEARING，Immediate、
  syncInterval=0 且非全屏独占时 Present 使用 ALLOW_TEARING。tearing 不支持时将请求 Immediate
  的实际模式报告为 FIFO。基准读取实际值，非 Immediate 显式失败。
- `duct_bench_gpu_frame_timing` 使用 `Application::Create → RenderOneFrame →
  RenderFrameTransaction → Graph::Execute` 与默认 scene adapter 的 setup 边界。固定
  ViewportTexture extent 独立于 320×240 host window；局部灯基准可在同一帧为四个输出建表并测量，
  而不是将单视图时间乘四。该路径没有编辑器 UI，CSV 不包含
  `editor_swapchain` 是正常结果。CSV/summary 的 P50/P99 为 nearest-rank，1% low 为最慢
  `ceil(n/100)` 个 GPU 帧的平均毫秒数与 `1000 / 平均毫秒数` FPS。完整口径见
  [样例场景计划 §5](../../plans/rendering-sample-scenes-plan.md#5-性能预算)。

### 20. Frame Graph Builder 接口 (Frame Graph Builder API)

```cpp
class Builder {
public:
    // 资源声明
    Result<ResourceHandle> CreateTexture(const TextureDesc& desc);
    Result<ResourceHandle> CreateBuffer(const BufferDesc& desc);
    Result<ResourceHandle> CreateAccelerationStructure(const FrameGraphAccelerationStructureDesc& desc);
    Result<ResourceHandle> CreateScratchBuffer(const FrameGraphScratchBufferDesc& desc);
    ResourceHandle ImportTexture(const char* name, rhi::TextureHandle texture,
                                 const TextureDesc& desc);
    ResourceHandle ImportBuffer(const char* name, rhi::BufferHandle buffer,
                                const BufferDesc& desc);
    Result<ResourceHandle> ImportPresentationTarget(
        const char* name, rhi::PresentationTargetHandle target,
        const rhi::PresentationTargetInfo& acquiredInfo,
        rhi::FrameResourceContext frameResource);

    Result<void> BeginPass(const std::string& name, PassType type, ExecuteCallback execute);
    
    // 读写声明
    Result<void> Read(ResourceHandle handle, rhi::ResourceState state,
                      FrameAccessStage stage, FrameQueueIntent queue);
    Result<void> Write(ResourceHandle handle, rhi::ResourceState state,
                       FrameAccessStage stage, FrameQueueIntent queue);
    
    // 附件声明
    Result<void> SetColorAttachment(ResourceHandle handle, rhi::LoadOp loadOp,
                                    rhi::StoreOp storeOp);
    Result<void> SetDepthAttachment(ResourceHandle handle, rhi::LoadOp loadOp,
                                    rhi::StoreOp storeOp);
};
```

---

### 26. GPU 显存预算管理 (GPU Memory Budgeting)

RF-10.10 后公共 RHI 暴露 backend-neutral `GpuMemoryBudgetSnapshot`、heap budget、
pressure level、pressure diagnostic 和 split RHI leak report 类型。Vulkan allocator 可通过
VMA budget stats 形成 heap budget/usage sample，D3D12 allocator 在当前 RF-11 resource/draw slice 中
报告 D3D12MA metadata/budget capability 与 residency-risk placement diagnostics。L2 GPU
runtime 可消费 deterministic fake budget provider 以便无真实 GPU 测试 pressure level，并报告
descriptor/upload pressure；它不选择要卸载的资产。Render residency 将 pressure 转成
owner-visible eviction request signal 与 candidates，并在记录持有者内实现有界淘汰策略
（`ApplyMemoryPressure`：pin/最短年龄/滞回/批量上限，R15.4a）；产品侧已由
`PipelineInstance::BeginFrame` 每帧调用（含 Normal，只推进 last-use 时钟、不淘汰）。
公共 `Device::CaptureMemoryBudget()` 已把两个 backend 的 allocator budget sample 映射为
finalized public snapshot：Vulkan 经 VMA heap budgets（依赖 `VK_EXT_memory_budget`），
D3D12 经 D3D12MA `GetBudget` local/non-local；缺失能力或扩展时返回 unsupported diagnostic，
不伪造零 budget，pressure 保持 Normal。生产预算 provider 接线（pressure 仍恒 Normal）与
transient budget 接真值属 R15.4b。

RF-10.10 还把未来 GPU residency/memory seams 命名为 public contract：`GpuVirtualAddress`
和 `DeviceAddressable` usage 必须由 buffer-device-address/GPU virtual-address capability
支持；texture compression profile/block layout、acceleration-structure domains、BLAS/TLAS
residency records、scratch allocation、compaction/readback metadata、virtual/tiled texture
handles、streaming mip range、sparse/tiled binding strategy 和 defrag relocation record 都是
backend-neutral shape。当前 slice 不执行 ray tracing、live sparse/tiled binding、virtual texture
streaming 或 live defrag relocation。

- **预算查询**：backend 可通过 allocator budget API 或 deterministic provider 填充
  `GpuMemoryBudgetSnapshot`，缺失能力必须输出 unsupported diagnostic，不伪造 zero budget。
- **压力诊断**：descriptor pool、upload staging ring、non-preferred heap placement 和
  residency-risk placement 必须作为 diagnostics 可见，不能作为静默成功隐藏。
- **Setup-time unsupported diagnostics**：buffer-device-address/GPU virtual-address、
  acceleration structure、sparse/tiled binding、texture compression 和 defrag relocation
  缺失必须在 setup diagnostics 中可见；不得用 silent fallback 或普通 placed resource 路径掩盖。
- **泄漏报告**：RHI committed/backing resource ledger 与 GPU Runtime
  pool/descriptor/ticket/transient-suballocation ledger 分开报告，并携带 owner、handle kind、
  debug name、bytes 和 generation。
- **碎片整理**：RF-10.10 已定义 backing-block relocation record 与 descriptor rebind required
  seam；VMA/D3D12MA live relocation execution、跨后端 alias allocator 和资产 streaming eviction
  policy 仍是后续批次。

---

### 28. 设计决策

| 决策 | 理由 |
|------|------|
| **Backend-neutral RHI + Vulkan 1.3 first backend** | 保持上层 API 可接 D3D12，同时当前 Vulkan backend 继续使用 Dynamic Rendering 简化 RenderPass/Framebuffer 管理；D3D12 是 public parity target，不能被降级为 proof-only backend。 |
| **Named backend factory + neutral dispatch** | `duct_rhi` 保持纯 contract，具体 backend 暴露具名工厂；`duct_rhi_dispatch` 唯一定义 public factory/adapter seam，避免静态链接下多个 backend 重复定义 `CreateDevice`、反向依赖或 static-init 注册表。 |
| **Adapter-explicit present-capable creation** | `EnumerateAdapters` 与 window 解耦，presentation 作为 adapter/window 查询，规范创建吃选定 `AdapterInfo`；这保留未来持久 Instance、Backend::Auto、多 GPU 与 headless 工厂的追加空间，不把 runtime ordinal 写入 config/资产。 |
| **Bindless Textures** | 消除每物体绑定开销，简化 Shader 编写. |
| **Frame Graph** | 自动化资源管理与同步，降低复杂管线维护难度；最终拥有 frame resource state、pass scheduling、barrier、lifetime、aliasing 和 queue scheduling。 |
| **Timeline Semaphores** | 统一同步模型，支持跨队列 and CPU/GPU 灵活同步. |
| **VMA (Vulkan Memory Allocator)** | 工业级内存管理，避免手动处理复杂的内存对齐 and 分配. |
| **Triple Buffering** | 最大化吞吐量，减少 VSync 带来的性能损失. |
| **Shader Reflection** | 从 SPIR-V/DXIL reflection 生成或验证 bind group layout 与 push/root constant contract，减少手动配置错误。 |

---

### 29. 对外接口摘要

> **按照 error-policy.md 规范，资源创建、编译、映射等可能失败的操作返回 `Result<T>`。设备状态查询保留原始返回类型。**
>
> 当前代码以 handle-based API 为准；本节摘要描述的是长期目标形态，不应作为当前编译接口直接引用。

```cpp
namespace duct::rhi {

struct Config {
    bool enableValidation;
    bool enableHDR;
    uint32_t maxFramesInFlight = 2;
};

class Device {
public:
    // 生命周期
    static auto Init(const Config& config) -> Result<Device>;
    void Shutdown() -> void;

    // presentation batch / 帧控制
    auto CreatePresentationTarget(const platform::Window& window,
                                  const PresentationTargetDesc& desc)
        -> Result<PresentationTargetHandle>;
    auto BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
        -> Result<BeginPresentationBatchOutcome>;
    auto GetFrameResourceContext() const -> Result<FrameResourceContext>;
    auto WaitForFrameCompletion(FrameResourceContext context) -> Result<void>;
    auto AbortPresentationBatch(PresentationBatch&& batch) -> Result<void>;

    // 资源创建
    auto CreateBuffer(const BufferDesc& desc, const void* initialData = nullptr) -> Result<RHIBuffer>;
    auto CreateTexture(const TextureDesc& desc, const void* initialData = nullptr) -> Result<RHITexture>;
    auto CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) -> Result<RHIPipeline>;
    auto CreateComputePipeline(const ComputePipelineDesc& desc) -> Result<RHIPipeline>;
    auto AllocateBindGroup(RHIBindGroupLayout& layout) -> Result<RHIBindGroup>;

    // 一次提交与逐目标呈现结果
    auto SubmitAndPresent(PresentationBatch&& batch, CommandList& commandList)
        -> Result<SubmitPresentationBatchOutcome>;
    auto ReleasePresentationTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket>;

    // 调试绘制
    void DebugDrawLine(const vec3& from, const vec3& to, const vec4& color);
    void DebugDrawAABB(const AABB& aabb, const vec4& color);
    void DebugDrawSphere(const vec3& center, float radius, const vec4& color);
    void DebugDrawFrustum(const mat4& viewProj, const vec4& color);
    
    // 统计信息
    RHIStats GetStats() const;
};

} // namespace duct::rhi
```

---

### 30. 被依赖

- `03c-rendering-scene.md` (L5-Scene Renderer) — 场景渲染器使用 RHI 和 Frame Graph 构建上层渲染管线。
- `03b-gpu-runtime.md` (L2b-GPU Runtime) — GPU Runtime 在 RHI 之上构建资源管理。
- `11-editor.md` (L11-Editor) — 编辑器 Viewport 使用渲染输出，调试 Pass 绘制 Gizmo 与诊断信息。

### Graph declaration scope

Each Builder owns an opaque scope token. Graph-local texture bindings copy that token;
validation rejects another builder or a prior Reset even when handle and texture shape match.
Appending declarations preserves scope. Move transfers scope and declarations together; a moved-from
builder requires Reset before reuse. Tokens keep only identity alive, not graph/GPU resources, and
persistent OutputTexture lifetime remains independent. FrameGraph has no global token registry.


### 帧内纹理区域上传

`CommandList::CopyBufferToTexture(src, srcOffset, srcRowPitchBytes, dst, dstRegion)` 是 RHI v7
帧命令，只录制，不提交、不等待。必须在 rendering scope 外调用，源需 TransferSrc，目标需
TransferDst；目标 CopyDst 由调用方或 FrameGraph 声明，方法不偷偷插入屏障。源缓冲的保活及
CPU 写入安全由产品 owner 负责；GPU-only 源还需 CopySrc 状态。

区域使用 `TextureCopyRegion` 的 destinationSubresource、destinationOffset 和 extent；source
字段须为零。支持单采样颜色 2D/Cube（含 BC）和未压缩线性颜色 3D 子区域，不支持深度格式。
`DeviceLimits::textureUploadOffsetAlignment` / `textureUploadRowPitchAlignment` 是
帧内上传对齐基数，调用方还须满足格式 texel-block 字节数。D3D12 为 512 / 256；Vulkan 基数
为 1 / 1，格式字节对齐为未压缩 texel 大小或 BC 的 8/16 B block。BC 区域起点需块对齐，非整块 extent 仅允许到 mip 边缘。源 offset、row pitch 不对齐时返回 InvalidData，不在
内部修正。D3D12 使用 PLACED_FOOTPRINT 的 CopyTextureRegion，Vulkan 使用 vkCmdCopyBufferToImage。

3D 上传固定 array layer 0，可指定 mip、非零 Z 偏移及多切片深度。录制接口的 `slicePitch`
以字节计，0 表示相邻切片间只有对应区域的图像行；非零时须覆盖完整区域并是行 pitch 的整数倍。
阻塞接口用 `bufferRowLength`（texel）和 `bufferImageHeight`（行）表达相同的布局。两条路径均
校验最后一个切片的最后一行的有效数据；D3D12 还校验原生 footprint 是否完整落在缓冲区内。`gpu_runtime`
上传批次会重排 3D 请求的行和切片；`UploadTexture2D` 保持原有非 3D 合同。录制的 RHI
`CopyTextureRegion` 及录制、阻塞的 `CopyTextureToBuffer` 均不接受 3D。

FrameGraph 的 transient 和 history 声明保留维度、深度与 mip；placed 池按完整纹理形状匹配，
跨帧历史的资源所有权和 GPU 完成同步仍由导入方负责。

Editor 缩略图服务在每个 RHI frame slot 持有 CpuToGpu buffer，容量是两个按上述约束对齐的
128×128 RGBA8 格子。只有 BeginFrame 已等待该 slot fence 后才写入；Vulkan 的依据为
`execution/vk_frame_executor.cpp` 的 AcquireFrameSlot fence wait，D3D12 为 BeginFrame 调用
WaitForFrameSlot。服务不增加每帧等待，不使用或修改 gpu_runtime staging ring / UploadTexture2D。
setup 工具接口的 Sampled 目标终态按下述统一合同执行。

Sampled 纹理的 setup CopyBufferToTexture / ExecuteBlockingCopyBatch 成功后，两后端均处于
ShaderRead；失败不发布成功状态。D3D12 非 Sampled 目标继续恢复原态。缩略图 owner 在创建
图集时用 setup helper 一次性写入全零 RGBA，此后不再调用阻塞上传。

FrameGraph 每帧按真实 ShaderRead 初态导入 atlas，discardContentsBeforeFirstWrite=false；存在待上传格子时录制
editor_thumbnail_upload，声明暂存 buffer CopySrc 与 atlas CopyDst。所有采样 atlas 的 UI
pass 声明 ShaderRead，包括单窗口 editor_swapchain 和 supplemental UI。没有待上传格子时
不增加 upload pass。格子只在实际提交确认后变成 Ready；取消未提交帧使其映射失效。

依据：[Vulkan copy contract](https://docs.vulkan.org/spec/latest/chapters/copies.html)、
[D3D12 texture upload alignment](https://learn.microsoft.com/en-us/windows/win32/direct3d12/upload-and-readback-of-texture-data)。


P0 timestamp 的可选观测输出：设置 `DUCT_GPU_TIMING_CSV` 为已有目录下的 CSV 路径，在产品
运行期间追加 long-form frame/pass 记录。默认不输出；不增加 timestamp query 或 GPU wait。
`observed_cpu_ns` 仅是 CPU 读取结果的墙钟时间，用于和操作阶段对齐，GPU 耗时仍来自原有
frame/pass timestamp。一次进程中的多个 Application 顺序追加同一文件，frame serial 仅在
各 Application 内有效；分析时应按实际 pass 名与 serial 重启分段。CPU 主线程缩略图服务开销
由其独立 steady_clock 记录，不计入或冒充 GPU 时间。

## In-frame HDR readback

CommandList::CopyTextureToBuffer records a whole single-mip/layer 2D color or D32_SFloat copy
into a GpuToCpu buffer with the backend's readback row-pitch alignment. D32 readback copies the
depth aspect as raw FP32 bytes; the source depth attachment must include TransferSrc. Callers
declare CopySrc/CopyDst access in the frame graph; D3D12 readback buffers start in COPY_DEST in both abstract and native tracking.
ReadCompletedBuffer requires an already retired writer token and performs no GPU/Present wait.
Vulkan invalidates mapped allocator memory before reading non-coherent allocations; D3D12 maps
the completed read range. The older blocking ReadBuffer contract is unchanged.
GPU Runtime binds buffer/range to the readback ticket, verifies Ready, and consumes its mapping
lease on success or read failure. Abort releases unsubmitted capacity only; healthy submitted
readbacks cannot be aborted before retirement. A lost generation uses terminal cleanup instead.

### BC 采样格式与能力

RHI v11 支持 BC1/BC3/BC7 UNorm+sRGB、BC5 UNorm、BC6H UF16。
`Device::QueryTextureFormatSupport(format)` 按实际设备返回 sampled / linearFilter / cube；
Vulkan 查询 optimal-tiling format features 与 cube image properties，并仅启用支持的 textureCompressionBC；
D3D12 查询 FORMAT_SUPPORT 的 TEXTURE2D、SHADER_SAMPLE 与 TEXTURECUBE（采样支持也覆盖线性过滤）。
`ValidateTextureFormatSupport` 报告格式、缺失用途和 debugName；资源消费者补充稳定资产身份。
缺 BC 不拒绝 device 启动。BC 禁止 color/depth attachment、storage 与 MSAA，顶层宽高须 4 对齐。

`FormatBlockLayout` 是 RHI 格式的存储依据；frame upload/readback 与 blocking copy 按块行校验和布局，
bufferRowLength 仍以 texel 表示。texture-to-texture copy 同样校验源、目标的块边界。D3D12 的 box 与 placed footprint
使用向上对齐的物理 block extent（含小于 4 的尾 mip），RHI extent 仍表示逻辑 texel 尺寸。
GPU runtime 与后端预算估算按完整 mip blocks 计算，1×1/2×2 尾 mip 各占一块。
