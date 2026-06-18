# Batch D1 — D3D12 Backend Spike + RHI 后端选择地基（可执行 spec）

> **执行前提：** 先读 `AGENTS.md`、`docs/architecture/CODEBASE_REALITY.md`、
> `docs/architecture/01-core/03a-rendering-rhi.md`、
> `docs/architecture/01-core/03e-descriptor-bindless.md`、
> `docs/architecture/01-core/03f-pipeline-cache.md`、
> `docs/architecture/05-infrastructure/15-build-system.md` 和本文件。
>
> **本批次的真正主体不是"画出 D3D12 三角形"，而是把多后端选择地基（backend-selection
> seam）做成工业级正确形态。** D3D12 spike 只是用来证明这条 seam 真的 backend-neutral。
> 如果 seam 不先做对，D3D12 接进来只会在错误路径上越堆越多。

## 背景：为什么必须先重构 seam

当前 `rhi::CreateRHIDevice(config, window)` 的**唯一定义**在 `duct_rhi_vulkan`
（`engine/rendering/vulkan/vk_device.cpp`）里，内部 `switch(preferredBackend)` 对
`Backend::D3D12` 直接返回 "not implemented"。`duct_application` 和 8 个 GPU/window
integration test 目前 PRIVATE 链接 `duct_rhi_vulkan` 来拿这个工厂；6 个
`tests/unit/rendering_vulkan` target 也链 `duct_rhi_vulkan`，但它们是 backend-private 单元
测试，不是通过公共工厂创建真实 RHI device 的消费者。`duct_rhi` 本身是纯 contract 库
（只链 `duct_core`）。

直接加第二个 backend 会撞上三种坏路径，全都不能走：

| 坏路径 | 后果 |
|--------|------|
| D3D12 库也定义 `CreateRHIDevice` | 同时链两个 backend 的 target → `LNK2005` 重复符号 |
| 在 `vk_device.cpp` 里 `#ifdef` 进 D3D12 | Vulkan 库反向依赖 D3D12 库，违反层级规则 |
| 自注册（static-init 注册表） | 静态库里 init 会被 linker dead-strip，需 `/WHOLEARCHIVE` 之类脆弱黑魔法 |

工业界（Diligent、UE RHI module、bgfx renderer table）的共同做法：**核心 contract 库永远
不依赖具体 backend；后端要么暴露具名工厂由上层显式选，要么由一个中立 dispatch 层聚合。**
本批次采用具名工厂 + 中立 dispatch TU 的组合（见架构决策 1）——静态链接下最透明、无链接顺序
魔法、可用普通 `#if WIN32` 做平台门控。

## 目标

1. **（地基，必做）** 建立 backend-selection seam：把 `rhi::CreateRHIDevice` 从 Vulkan
   backend 里搬到一个中立 dispatch target，后端各自暴露具名工厂。**先只接 Vulkan，行为零变化。**
2. **（spike，必做）** 在 seam 之上新增最小 `duct_rhi_d3d12`，验证 D0 的 backend-neutral
   contract 真的能映射到 D3D12：adapter 选择、device/feature profile、device-lost 状态、
   DXIL shader + reflection 校验、ResourceState 映射、一个 CBV + combined image sampler 的
   descriptor table/root signature/PSO 构造。
3. **（present-capable gate，必做）** D3D12 接入 public `CreateRHIDevice` 前必须经真实 HWND
   创建 DXGI swapchain，并至少跑通清屏 present；单三角 draw smoke 是 stretch。

## 非目标

- 不接 SceneRenderer、Editor viewport、post-processing 或 ImGui backend。
- 不做 bindless 或完整 global/frame/transient descriptor allocator；D1 只做 backend-private、
  bounded、可 fence 回收的最小 descriptor storage 子集，不能做 throwaway heap。
- 不做完整 shader 编译/热重载/variant pipeline；D1 只做 DXIL fixture 的最小 reflection 校验。
- 不实现 PSO disk cache；也不为 cache 加 `void*`/裸指针占位。D1 只保证 shader bytecode 与
  reflection 信息不会阻碍后续 `03f-pipeline-cache.md` 的正式 cache key 设计。
- 不做跨平台 D3D12 emulation；D3D12 backend 只在 Windows 构建。
- 不引入 silent fallback：D3D12 不可用、DXIL 格式错误、root signature 不匹配、请求的 backend
  在本平台不存在，都必须返回显式 `Result` 错误。
- 不让 public RHI header（`engine/rendering/rhi/**`）include Windows、D3D12、DXGI、
  D3DCompiler 或 DXC native headers；具名工厂 header 也只能出现 backend-neutral 类型。
- **不实现 backend 自动选择策略（`Backend::Auto` / 平台默认 + 回退）**：规范创建路径按所选
  `adapter.backend` 分发；便利重载按 `config.preferredBackend` 枚举+选择，目标不存在则显式失败。
  Auto 策略留作后续，本批次只留设计注记。
- **不实现持久 instance 对象、headless device、跨窗口 adapter ownership。** 但 D1 必须把
  device 创建路径做成**前向兼容的 Instance→Adapter→Device 形态**（见决策 7）：window-decoupled
  的 adapter 枚举 + 显式 adapter 选择 + 稳定的 `CreateRHIDevice(config, adapter, window)` 签名。
  将来长出持久 instance / `Backend::Auto`，都必须是这个 seam 上的**追加**，不得回头改 present-capable
  创建签名。headless 复用 adapter 枚举/选择 seam,但需**新增独立工厂**（不套用强制 window 的
  present-capable 签名,见决策 7 末）。不得用"config 上塞 ordinal、工厂内部盲选第一个 adapter"
  这种之后必然推翻的形态。
- **不新增 DXC / DirectX 的 vcpkg 依赖**（见架构决策 3）。

## 当前地基

| 范围 | D0 后事实 |
|------|-----------|
| 工厂位置 | `rhi::CreateRHIDevice` 唯一定义在 `duct_rhi_vulkan`，`duct_application` + 8 个 GPU/window integration test 直接链该 backend 拿工厂；6 个 `unit/rendering_vulkan` target 直接测 Vulkan 私有实现。**本批次第一步就是改掉公共工厂消费者。** |
| Backend enum/config | `Backend::{Vulkan,D3D12}` 与 `RHIConfig::preferredBackend` 已存在；只有 Vulkan 可运行，D3D12 选择当前显式失败。 |
| Feature profile | `RHIDevice::GetFeatureProfile()` 暴露 backend、push/root constant 上限、bind group 上限、6 个能力位：`supportsSeparateTextureSampler`、`supportsCombinedImageSampler`、`supportsDedicatedCopyQueue`、`supportsBindless` 等当前头文件字段。 |
| Shader bytecode | `ShaderModuleDesc` 显式携带 `ShaderBytecodeFormat::{Spirv,Dxil}`、`bytecode`、`entryPoint`；公共 `Validate()` 对 SPIR-V 校验 magic，DXIL 留给 backend 校验。 |
| Bind group | 公共 RHI 用 `BindGroupLayoutHandle`/`BindGroupHandle`；当前只支持 `UniformBuffer` 和 `CombinedImageSampler`，`count==1`（`count>1` 公共层显式拒绝）。 |
| Resource state | 公共 `ResourceState` 已覆盖 Undefined/Common/Present/CopySrc/CopyDst/VertexBuffer/IndexBuffer/UniformBuffer/ShaderRead/ShaderWrite/ColorAttachment/DepthWrite/DepthRead/ResolveSrc/ResolveDst。 |
| 平台 native handle | `platform::Window::GetNativeHandle()` 返回 `SDL_Window*`，**不是 HWND**。DXGI swapchain 需要真实 HWND——见 B8 的前置项。 |

## 架构决策

### 1. Backend-selection seam：具名工厂 + 中立 dispatch（本批次核心）

**目标形态：**

- `duct_rhi`（纯 contract）**仍 backend-neutral，仍只链 `duct_core`**，但其**公共契约本批次扩展**：
  新增 `AdapterType` / `AdapterInfo` / `EnumerateAdapters(Backend)` /
  `AdapterSupportsPresentation(AdapterInfo, Window)`，把工厂改为规范签名
  `CreateRHIDevice(config, adapter, window)` + 兼容重载 `CreateRHIDevice(config, window)`
  （见决策 7），并新增多观察者 device-lost seam（见决策 6）。`duct_rhi` **声明这些但都不定义**
  `CreateRHIDevice` / `EnumerateAdapters` / `AdapterSupportsPresentation`（定义在 dispatch）。变更仍是
  纯 backend-neutral 类型，零 native 泄漏。
- 每个 backend 暴露 backend-neutral 签名的**具名入口**（吃显式选定的 adapter，见决策 7）：
  - `engine/rendering/vulkan/vk_factory.h` → `rhi::CreateVulkanDevice(config, adapter, window)` /
    `rhi::EnumerateVulkanAdapters()` / `rhi::VulkanAdapterSupportsPresentation(adapter, window)`
  - `engine/rendering/d3d12/d3d12_factory.h` → `rhi::CreateD3D12Device(config, adapter, window)` /
    `rhi::EnumerateD3D12Adapters()` / `rhi::D3D12AdapterSupportsPresentation(adapter, window)`
  - 两个 header 只出现 `RHIConfig` / `AdapterInfo` / `platform::Window` / `RHIDevice` /
    `Result`，**零 native 类型**，因此 dispatch TU 可以安全 include 两者。
- 新增中立 target `duct_rhi_dispatch`（目录 `engine/rendering/rhi_dispatch/`），
  **唯一**拥有 `rhi::CreateRHIDevice`、`rhi::EnumerateAdapters` 与
  `rhi::AdapterSupportsPresentation` 的定义。
  `CreateRHIDevice` 按选定 `adapter.backend` 分发（**不再读 `config.preferredBackend`**——
  backend 已由所选 adapter 携带）：
  - `Vulkan` → `CreateVulkanDevice(...)`
  - `D3D12` → `#if defined(DUCT_PLATFORM_WINDOWS)` 调 `CreateD3D12Device(...)`，
    否则返回显式 "D3D12 unavailable on this platform"。
  - 未知 backend → 显式 Err。
  `EnumerateAdapters(backend)` 同样在此分发到各 backend 的具名枚举入口。
  `AdapterSupportsPresentation(adapter, window)` 按 `adapter.backend` 分发到具名 presentation 查询入口；
  D3D12 未构建/不可用时返回显式 "D3D12 disabled / unavailable" 错误，不能返回 `false` 伪装成
  adapter 不支持 presentation。
- `duct_rhi_dispatch` 链：`duct_rhi_vulkan`（全平台）+ `duct_rhi_d3d12`（仅 WIN32）。
- **所有原本链 `duct_rhi_vulkan` 拿工厂的 target（`duct_application` + 8 个 GPU
  integration test）改链 `duct_rhi_dispatch`。**
- `tests/unit/rendering_vulkan` 继续直接链 `duct_rhi_vulkan`，因为它们验证 backend-private
  Vulkan helpers/registries，不是公共工厂消费者；如果新增公共 dispatch 单元测试，应放在
  `tests/unit/rendering` 或新的 `tests/unit/rendering_dispatch` 下。

**为什么这样而不是别的：** contract 库保持纯净；无 `LNK2005`；无反向依赖；无 static-init
dead-strip 黑魔法；平台门控就是一个 `#if`。这是 Diligent 的具名工厂思路 + 单一 dispatch
收口，静态链接下最透明。

**回退留口（只记不做）：** `Backend::Auto`、平台默认+显式回退策略留作未来扩展点，本批次
不实现、不发明占位类型。但它们必须能作为决策 7 的 adapter seam 上的**追加**落地（Auto = 跨
backend 枚举后按策略选 adapter），不需要改 `CreateRHIDevice` 签名。

**链接拓扑权衡（显式记录）：** dispatch 静态链两个 backend ⇒ Windows 每个消费者吃进 Vulkan +
D3D12 两份静态库。静态链接引擎这是标准简化（UE 用动态 RHI module 才能 per-backend 发布；本仓库
不做动态 module）。本批次接受该权衡，但 `engine/rendering/CMakeLists.txt` 必须留一个
`DUCT_RHI_ENABLE_D3D12` CMake 选项（WIN32 下默认 ON，非 WIN32 强制 OFF）门控 d3d12 子目录与
dispatch 的 d3d12 链接，使未来"纯 Vulkan 构建"只需翻选项，不必改 dispatch 拓扑。选项关闭时
dispatch 的 D3D12 分支编译为显式 "D3D12 disabled in this build" 错误，行为仍是显式失败。

### 2. D3D12 native 类型只存在于 backend-private 层

允许 `d3d12_device.*`、`d3d12_command_list.*`、`d3d12_shader.*` 等文件 include
Windows/D3D12 headers。禁止 public RHI headers 与 `*_factory.h` 暴露 `ID3D12*`、
`DXGI_*`、`D3D12_*` 类型。`engine/rendering/rhi/**` 的 header 卫生由现有 build-system
约束继续保证。

### 3. Shader：DXIL 输入，fixture 可复现，不引依赖

- `D3D12Device::CreateShaderModule()` 只接受 `ShaderBytecodeFormat::Dxil`；收到
  `Spirv` 返回显式 Err。不做 SPIR-V→DXIL 转换，不在 DXIL 不可用时回退 Vulkan shader。
- backend 内对 DXIL 做最小结构校验（DXBC 容器 magic `DXBC`），与公共层对 SPIR-V 校验 magic
  对称——不接受空/截断 blob。空 entry point 返回显式 Err。
- **D1 必须有最小 DXIL reflection seam。** D3D12 shader module 保存 backend-private
  reflection metadata，至少覆盖 CBV/SRV/Sampler 的 register、space、stage 和 entry point。
  `CreateGraphicsPipeline()` / root signature proof 必须把 shader reflection 与
  `BindGroupLayoutDesc` 做一致性校验；binding 缺失、类型不匹配、space/register 不匹配都返回
  显式 Err，不能把错误留给 driver 的 `E_INVALIDARG`。
- Reflection API 只能在 backend-private D3D12 层使用。优先使用 Windows SDK 可用的正式
  reflection 路径；如果 DXIL reflection 无法在“不新增 vcpkg 依赖”的约束下可靠实现，必须停下
  修订本 spec，而不是跳过 reflection 或把 D3D12 binding proof 降级为假阳性。
- **DXIL fixture 必须可复现，不能是 magic binary。** 在 fixture 旁提交 `.hlsl` 源、
  `.dxil` blob、`.sha256`，并新增 `tools/compile_dxil_fixture.ps1`：脚本固定 target
  profile、entry、`-Fo` 路径，调用开发机 PATH 上的 `dxc`，生成后计算 SHA-256 并与 `.sha256`
  比对。CI 不要求安装/运行 dxc，但本地复现脚本必须存在且失败时显式说明缺少 dxc。
- **不新增 DXC / DirectX vcpkg 依赖。** `d3d12.lib`/`dxgi.lib`/`d3dcompiler` 来自
  Windows SDK（MSVC 自带），私有链接到 `duct_rhi_d3d12`，不进 `vcpkg.json`；若最终选择的
  reflection 路径需要额外 SDK library，也必须 PRIVATE 链接且记录在 `15-build-system.md`。

### 4. BindGroup → root signature + descriptor storage 的最小正确模型

D1 只支持与公共 v0 一致的 `UniformBuffer` 和 `CombinedImageSampler`，明确映射：

- D3D12 原生**没有** combined image sampler，且 SRV 与 sampler 必须分属不同 heap。D1
  root-signature/PSO proof 可以在 backend-private 层把 RHI `CombinedImageSampler` 拆成
  SRV descriptor + sampler descriptor 两个 table 来证明映射正确；但 public D3D12
  `RHIDevice` 仍是 clear-only device，`RHIFeatureProfile` 必须报告
  `supportsSeparateTextureSampler = false`、`supportsCombinedImageSampler = false`。
- `UniformBuffer` → **CBV descriptor table**（不用 root CBV）。理由：D1 的目的就是验证
  descriptor heap + table 模型，root CBV 会绕过它，失去验证价值。
- `CombinedImageSampler` → SRV descriptor table + sampler descriptor table。
- shader-visible heap 至多两个（CBV/SRV/UAV 一个、SAMPLER 一个），root signature 控制在
  64 DWORD 预算内；backend-private root signature plan 仍记录真实布局的 bind group /
  root constant 数据，但 public clear-only `RHIFeatureProfile` 不得把这些 proof 数据暴露成
  public resource/bind path capability。
- `count > 1` 仍按公共 validation 拒绝，不偷偷变 descriptor array。
- **禁止 throwaway descriptor heap。** D1 要实现 backend-private 的最小可承重
  descriptor storage：一个 bounded CBV/SRV/UAV descriptor heap + 一个 bounded SAMPLER heap，
  通过显式 free list / generation / non-zero fence retirement 防止 stale descriptor 复用。默认预算可以小
  （例如 4096 view descriptors + 1024 sampler descriptors），但必须有上限和
  `DescriptorPoolExhausted` 风格的可诊断错误，不能 silent grow。
- D1 不是完整 `03e` allocator：不实现 global/frame/transient 三层、不实现 bindless table、
  不实现 update-after-bind。文档和代码注释应标注为“D1 minimal bounded D3D12 descriptor
  storage; not the final 03e allocator”，但它必须遵守 `03e` 的 ownership、stale-safety 和
  exhaustion policy，不得用一次性 heap 规避真实生命周期问题。

### 5. ResourceState 映射独立实现，无 fallthrough

新增 backend-private `d3d12_resource_state.*`，把 `ResourceState` 映射到
`D3D12_RESOURCE_STATES`。要求：

- 覆盖全部公共枚举值，`switch` 无 default 兜底（缺一个值编译期暴露）。
- buffer-only 状态绝不映射到 image layout 概念；不复用任何 Vulkan layout helper。
- 对上下文不适用的状态返回显式 Err 或明确的 restricted mapping，不 silent default。
- 该 mapper 可纯函数化、不依赖 device，便于 unit 直接覆盖。

### 6. Device 生命周期、device-lost 与 debug/debug-label 对齐（工业级必做项）

- **teardown 用真实 fence flush。** D3D12 没有 `vkDeviceWaitIdle` 等价物，
  `WaitIdle()` / 析构前必须在 command queue 上 Signal 一个 fence 并 Wait 完成，再销毁资源。
  否则 GPU 仍在引用就析构，得到的是间歇 `0xC0000005`，而非干净错误。
- **补 public device-lost seam（多观察者注册，非单 callback）。** `RHIDevice` 增加
  backend-neutral 的 lost 状态查询与**观察者注册**入口：`IsDeviceLost() const noexcept` +
  `RegisterDeviceLostObserver(callback) -> DeviceLostObserverId` +
  `UnregisterDeviceLostObserver(DeviceLostObserverId) noexcept`。理由：renderer / swapchain /
  resource manager 可能都要观察 device lost，单 setter 是 last-writer-wins,会让后注册者覆盖
  前者。callback 参数只含 backend-neutral `DeviceLostInfo` / `ErrorCode` / message,不暴露
  native HRESULT/VkResult。device 进入 lost 时按注册顺序通知全部观察者，每个观察者只通知一次。
  观察者语义必须写清并测试：空 callback 返回显式 Err；`Unregister` 对无效/已注销 id 幂等且
  `noexcept`；通知开始前 snapshot 当前 observer 列表，避免 callback 内注册/注销破坏迭代；
  lost 后新注册 observer 立即收到已保存的 `DeviceLostInfo` 一次。所有 fallible RHI API 在 lost 后
  必须返回 `ErrorCode::DeviceLost` 或等价显式错误。
- D3D12 backend 在 fence wait、present、device creation / queue operations 失败时检查
  `GetDeviceRemovedReason()`，设置 lost flag，触发一次 callback；Vulkan backend 对
  `VK_ERROR_DEVICE_LOST` 路径对称设置 lost flag。`WaitIdle()` 仍可保持当前 `noexcept` 形态，
  但必须记录 lost 状态和日志，不能吞掉 terminal failure。
- **debug layer 与 `RHIConfig::enableValidation` 对齐。** `enableValidation == true` 时
  开启 `ID3D12Debug::EnableDebugLayer()` + DXGI debug + `ID3D12InfoQueue`
  break-on-error/corruption。GPU-based validation 可留 TODO，但 debug layer 本身是 spike
  阶段安全开发的非可选项。
- **debug labels 与 `RHIConfig::enableDebugLabels` 对齐。** `enableDebugLabels == true` 时
  D3D12 对象使用 `ID3D12Object::SetName()`，命令录制路径接 PIX event markers（若可用）；
  `false` 时不强行命名对象。

### 7. Adapter selection seam：前向兼容的 Instance→Adapter→Device 形态（本批次结构性决定）

工业界 RHI 的 canonical 创建模型无一例外是两阶段对象链——D3D12 `IDXGIFactory`→`IDXGIAdapter`→
`ID3D12Device`、Vulkan `VkInstance`→`VkPhysicalDevice`→`VkDevice`、WebGPU/Diligent 同构。当前
代码把三层塌缩成一次 `CreateRHIDevice(config, window)`。D1 **不实现持久 instance 对象**，但必须把
创建路径做成这条链的前向兼容形态，使将来长出 instance / `Backend::Auto` 都是**追加**而非
**改 present-capable 签名**（headless 是追加新工厂的特例,见本决策末）。具体契约：

- **枚举与 window 解耦。** Public RHI 增加 `AdapterType`、`AdapterInfo`、
  `EnumerateAdapters(Backend backend) -> Result<std::vector<AdapterInfo>>`。`AdapterInfo` 只含
  backend-neutral 字段：backend、runtime ordinal、name、type、dedicated memory bytes、required
  feature support，以及默认选择所需的 backend-neutral capability tie-break（至少
  `maxTexture2DDimension`，用于复现当前 Vulkan 评分）。**不含 presentation support**（那需要
  surface，是 adapter×window 的查询，不是 adapter 固有属性），**不暴露** `IDXGIAdapter*` /
  `VkPhysicalDevice` / 跨进程持久 ID。
- **`AdapterInfo` 需带非持久校验身份,不能只靠 ordinal。** 除 runtime ordinal 外,携带在本平台可得
  的稳定标识:vendor id + device id,以及 D3D12 adapter LUID / Vulkan
  `VkPhysicalDeviceIDProperties::deviceUUID` / `deviceLUID` 的**backend-neutral 表示**（有则填,无则
  置空并标记）。Vulkan `VkPhysicalDeviceProperties::pipelineCacheUUID` **不得**作为
  `AdapterInfo` 身份使用;它只属于后续 `03f-pipeline-cache.md` 的 PSO cache 兼容性 key。
  Public RHI 身份字段必须是固定宽度标量或 byte blob,例如 `std::uint32_t vendorId` /
  `std::uint32_t deviceId` / `std::array<std::byte, 8> adapterLuid` + `bool hasAdapterLuid` /
  `std::array<std::byte, 16> deviceUuid` + `bool hasDeviceUuid`；具体字段名可按实现调整,但 public
  header 只能依赖 `<array>` / `<cstddef>` / `<cstdint>` / `<string>` / `<vector>` 这类标准头。**禁止**
  在 public RHI header 出现 Windows `LUID`、`IDXGI*`、`GUID`、`VkPhysicalDevice*`、
  `VkPhysicalDeviceIDProperties`、Vulkan/DXGI enum 或任何 native 常量/type。这些身份**仅用于同次
  运行内的创建校验,不可持久化**。
  规范 `CreateRHIDevice(config, adapter, window)` 进入 backend 后**必须重枚举并按校验身份比对**
  （优先 LUID/UUID,回退 vendor/device id + ordinal）:不匹配返回显式 `ErrorCode` Err,
  **不得退化成"按 ordinal 盲索引"**——那会把本批次想消除的脆弱性带回来。
- **presentation 是独立查询：** `AdapterSupportsPresentation(const AdapterInfo& adapter,
  const platform::Window& window) -> Result<bool>`。这把 Vulkan 的 surface 约束关进它自己的查询里，
  不污染枚举签名,也让 headless 的 **adapter 枚举/选择部分**天然可复用（headless 的 device 创建仍
  需独立工厂,见本决策末）。该 public 函数由 `duct_rhi_dispatch` 定义,按 `adapter.backend` 分发到
  backend 具名 presentation 查询入口;不能只在某个 backend 内私有实现。
- **创建吃显式 adapter（present-capable device creation）：**
  `CreateRHIDevice(const RHIConfig& config, const AdapterInfo& adapter,
  const platform::Window& window)`。backend 由 `adapter.backend` 决定。**这是规范创建路径。**
  注意：当前 `RHIDevice` 自带 swapchain/frame/present API（`BeginFrame`/`GetSwapchain`/
  `SubmitAndPresent` 等），故此签名明确语义是"**创建一个绑定到 window 的 present-capable
  device**"，必须有 window。
  现有 9 个公共工厂消费者（`duct_application` + 8 个 GPU/window integration test;6 个
  `unit/rendering_vulkan` 是 backend-private,不算公共工厂消费者、默认不改链）为保持 Phase A 零
  变化,可用一个便利重载 `CreateRHIDevice(config, window)`：内部
  `EnumerateAdapters(config.preferredBackend)` → 默认策略选一个 → 调规范路径。便利重载是规范路径
  上的薄糖,不是平行的 monolithic 工厂。
- **默认选择策略显式、可测试、主评分等价当前 Vulkan：** 过滤掉不满足 backend 必需能力、以及
  （给定 window 时）不支持 presentation 的 adapter 后，使用与当前 Vulkan
  `ScorePhysicalDevice()` 等价的 backend-neutral 评分：adapter type rank（discrete/integrated/
  virtual/software/other）+ `maxTexture2DDimension / 1024`；再用 dedicated memory 与 ordinal 作稳定
  tie-break。当前 Vulkan 旧实现对 score 相同的设备没有显式 tie-break，本批次有意把同分选择固定为
  memory 再 ordinal，避免多 GPU 默认选择依赖 STL sort 和枚举偶然性。找不到返回显式 Err，不 silent
  fallback 到其他 backend。该策略是纯函数（吃
  `AdapterInfo` 列表 + 可选 presentation 谓词），可被 unit 直接覆盖；不能改成“只按 type/memory”
  导致同类多 GPU 默认选择漂移。
- **不要 `config.preferredAdapterOrdinal`。** ordinal 只作为 `AdapterInfo` 内的 runtime 身份存在
  （仅对同一次枚举有效）；选择通过"把选中的 `AdapterInfo` 传给创建"完成，不经 config 持久字段。
  这消除了 ordinal 被写进项目/资产格式的风险，也是它"必然被对象模型推翻"的根因。
- D3D12 用 DXGI 枚举并记录选择原因；Vulkan 把现有 `SelectPhysicalDevice()` 评分逻辑拆成
  "枚举 candidates → 策略选择"两步,A0 的默认结果必须与重构前评分一致。
- **未来扩展（只记不做）：** 持久 `Instance`、`Backend::Auto`（跨 backend 枚举后选）在此 seam
  上追加,**不改** `EnumerateAdapters` / `AdapterSupportsPresentation` / 规范 present-capable
  `CreateRHIDevice` 签名。**headless device 是例外**:它与 swapchain/present 解耦,present-capable
  签名（强制 window）容纳不了它,将来需**新增独立工厂**（如 `CreateHeadlessRHIDevice(config,
  adapter)`）并把 swapchain/present 能力从 `RHIDevice` 拆成可选 surface 视图。本批次不实现 headless,
  但记录:它是"加新工厂 + 拆 device/surface ownership",不是"复用现签名"——不得声称 headless 零
  API 追加。adapter 枚举/选择 seam 仍是 headless 直接复用的部分。

### 8. PSO cache：本批次不做弱占位

`03f-pipeline-cache.md` 已定义正式 cache key、版本化磁盘格式和 reflection ownership。D1 不实现
runtime/disk PSO cache，也不改 `CreateGraphicsPipeline()` 签名去塞 `void*`、裸指针或 test-only
cache handle。D1 的责任是让 shader bytecode hash、entry point、reflection layout 和 fixed-function
state 在 backend 内可获得，确保后续 cache batch 能用正规 key 接入。

## 实施阶段

> 分两阶段：**Phase A 是地基重构，行为零变化**；通过后再进 **Phase B 接 D3D12**。
> 这样任何回归都能被精确归因到"是 seam 重构错了，还是 D3D12 错了"。

### Phase A — Backend-selection seam（Vulkan-only，零行为变化）

**A0 — Public RHI seam hardening（默认行为不变）**
- 修正当前 API 事实并补 D1 必需的 backend-neutral seam：
  - device-lost：`DeviceLostInfo` / `IsDeviceLost()` /
    `RegisterDeviceLostObserver(...)` / `UnregisterDeviceLostObserver(...)`（多观察者，决策 6）。
  - adapter seam（决策 7）：`AdapterType` / `AdapterInfo`（含 ordinal + vendor/device id +
    `maxTexture2DDimension` + backend-neutral LUID/UUID 标量或 byte-array 非持久校验身份;禁止
    native type）、
    `EnumerateAdapters(Backend)`（**不吃 window**）、
    `AdapterSupportsPresentation(AdapterInfo, Window)`、规范创建路径
    `CreateRHIDevice(config, adapter, window)` + 便利重载 `CreateRHIDevice(config, window)`。
  - **不加** `RHIConfig::preferredAdapterOrdinal`；选择走"传选中的 `AdapterInfo`"。
- Vulkan backend 先实现这些 seam：把 `SelectPhysicalDevice()` 拆成"枚举 candidates → 纯函数默认
  策略选择"，default 选择的主 score 必须等价于当前评分逻辑；score 相同的旧行为未定义，本批次按
  决策 7 的 deterministic tie-break 固化；`AdapterInfo` 用 backend-neutral 字段填入
  Vulkan 可得的 vendor/device id、`maxImageDimension2D`→`maxTexture2DDimension`，以及
  `VkPhysicalDeviceIDProperties::deviceUUID` / `deviceLUID` bytes（通过
  `vkGetPhysicalDeviceProperties2` 的 pNext 链查询；不要使用 `pipelineCacheUUID`）；
  规范 `CreateRHIDevice` 进入 Vulkan 后按校验身份重验所选 adapter（决策 7）。未触发 device lost
  时 `IsDeviceLost() == false`。新增 public API 不能改变既有 Vulkan 创建、渲染、测试路径行为。

**A1 — 抽出具名工厂**
- 在 `vk_factory.h` 声明 `rhi::CreateVulkanDevice(config, adapter, window)`、
  `rhi::EnumerateVulkanAdapters()` 与 `rhi::VulkanAdapterSupportsPresentation(adapter, window)`；
  把 `vk_device.cpp` 里 `CreateRHIDevice` 的 Vulkan 创建体改名为 `CreateVulkanDevice`，
  **移除其中的 `switch`/D3D12 分支**（分发不再是 backend 的职责）。
- `duct_rhi_vulkan` 不再定义 `rhi::CreateRHIDevice` / `rhi::EnumerateAdapters` /
  `rhi::AdapterSupportsPresentation`。

**A2 — 新增 `duct_rhi_dispatch`**
- 新目录 `engine/rendering/rhi_dispatch/`，加进
  `engine/rendering/CMakeLists.txt`（在 `vulkan` 之后）。
- `rhi_dispatch.cpp` 定义唯一的 `rhi::CreateRHIDevice`（规范路径 + 便利重载）、
  `rhi::EnumerateAdapters` 与 `rhi::AdapterSupportsPresentation`，按决策 1/7 分发；D3D12 枚举
  与 presentation 查询分支此刻仍返回显式 "not implemented / unavailable"（Phase B 才接通）。
- 链 `duct_rhi_vulkan`；`duct_rhi_d3d12` 的链接在 Phase B 用
  `DUCT_RHI_ENABLE_D3D12` 选项（WIN32 默认 ON）门控添加。

**A3 — 改链所有消费者**
- `engine/application/CMakeLists.txt`：`duct_rhi_vulkan` → `duct_rhi_dispatch`。
- `tests/integration/rendering/CMakeLists.txt`（8 处）与任何直接链 `duct_rhi_vulkan`
  拿工厂的 test：改链 `duct_rhi_dispatch`。仍需 Vulkan 私有符号的 test 可两个都链。
- `tests/unit/rendering_vulkan/CMakeLists.txt` 的 6 个 Vulkan backend-private target 默认不改链；
  只有确实通过 `CreateRHIDevice` 公共工厂创建 device 的 test 才改链 dispatch。

**A4 — 验证零变化**
- 全量构建 + 现有 Vulkan GPU/unit 测试全绿，新增 dispatch / adapter-enumeration /
  adapter-presentation-query / default-selection-policy（纯函数）/ device-lost default-state /
  多观察者注册 unit 覆盖，
  既有行为与重构前一致。adapter 默认选择必须断言主 score 等价于旧评分结果，并单独覆盖 memory /
  ordinal deterministic tie-break。**这是 Phase A 的验收门。**

### Phase B — D3D12 spike（接到已验证的 seam 上）

**B1 — CMake 与 backend skeleton（Windows-only）**
- 新增 `engine/rendering/d3d12/CMakeLists.txt`，target `duct_rhi_d3d12`：私有链接
  `d3d12.lib` `dxgi.lib`（及需要时 `dxguid.lib`），PUBLIC 链 `duct_rhi` `duct_platform`。D3D12
  public factory 是 present-capable 创建路径，必须在 backend-private 代码里经 SDL 属性取 Win32
  HWND，因此 `duct_rhi_d3d12` 还必须 PRIVATE 链 `SDL3::SDL3`；当前 `duct_platform` 对 SDL3 是
  PRIVATE 依赖，不能依赖传递链接。
- `engine/rendering/CMakeLists.txt`：声明 `option(DUCT_RHI_ENABLE_D3D12 ...)`，WIN32 默认 ON、
  非 WIN32 强制 OFF；`add_subdirectory(d3d12)` 用 `if(DUCT_RHI_ENABLE_D3D12)` 包住。
- `duct_rhi_dispatch` 的 `target_link_libraries(... duct_rhi_d3d12)` 同样用
  `if(DUCT_RHI_ENABLE_D3D12)` 包。**注意：链接 `duct_rhi_d3d12` 不等于 public
  `CreateRHIDevice` 的 D3D12 分支可创建 device。** B1/B2 可以逐步接通 D3D12 adapter
  enumeration / presentation 查询；但规范 `CreateRHIDevice(config, adapter, window)` 的
  D3D12 分支在 B8 清屏 present gate 通过前必须继续返回显式 "D3D12 not present-ready /
  not implemented" 错误。只有 B8 验收后才允许定义类似 `DUCT_RHI_D3D12_PRESENT_READY` 的
  编译期门控并把 public factory 分发到 `CreateD3D12Device(...)`。
- 这是本仓库 engine rendering backend 的平台/选项门控例外：选择当前 plan 的 **Route B**（不在
  非 Windows / 关闭选项时半空 target），必须写进 `15-build-system.md`，避免后续 backend 作者不知道
  该跟随无条件 subdirectory 还是门控 backend 例外。
- 实现 `D3D12Device::Create()` + `CreateD3D12Device(config, adapter, window)` 工厂入口：device
  创建、feature profile 填充、按传入 `AdapterInfo` 解析 DXGI adapter、debug layer/debug labels
  （决策 6）、fence-based teardown，以及 B8 的最小 DXGI swapchain/清屏 present。**B8 未完成前
  不得把 D3D12 分支接进 public `CreateRHIDevice` 成为可创建 backend**；可先保留 backend-private
  construction tests。
- 非 Windows / 选项关闭时不构建该 target，调用方看不到半可用 target。

**B2 — D3D12 adapter enumeration / selection**（决策 7）
- 实现 `EnumerateD3D12Adapters()`（**不吃 window**）具名入口并接入 dispatch：DXGI 枚举、
  类型/显存/名称填充、required feature probe、默认排序，并填入 `AdapterInfo` 的非持久校验身份
  （backend-neutral `adapterLuid` 8-byte blob + vendor/device id；ordinal 只作为显示/排序
  metadata 与最后 fallback 校验输入；public header 不得暴露 Windows `LUID`）。
  `CreateD3D12Device(config, adapter, window)` 必须重枚举并按该身份比对，不得按 ordinal 盲索引。
- 实现 `D3D12AdapterSupportsPresentation(AdapterInfo, Window)` 具名入口并接入 dispatch：D3D12 上
  present 能力对桌面 adapter 基本恒真，但仍走显式查询路径，保持与 Vulkan surface 查询签名对称。
- 默认选择复用决策 7 的纯函数策略（过滤 required feature + 给定 window 时的 presentation，
  再按 adapter type rank + `maxTexture2DDimension / 1024` + dedicated memory + ordinal 排序）。
- 选项关闭 / 非 Windows 上 D3D12 枚举返回显式 "D3D12 unavailable / disabled"；不能返回空列表
  伪装成功。

**B3 — Shader module、DXIL validation 与 reflection**（决策 3）
- D3D12 shader module registry；拒绝非 DXIL；DXBC magic 校验；保留 entry point 供 PSO 使用；
  空 entry point 显式 Err。
- 提交可复现 DXIL fixture：`.hlsl` + `.dxil` + `.sha256` +
  `tools/compile_dxil_fixture.ps1`。脚本缺少 dxc 时显式失败；CI 不跑 dxc。
- 提取最小 reflection metadata，并在 root signature / PSO proof 中验证
  `BindGroupLayoutDesc` 与 CBV/SRV/Sampler register/space/stage visibility 一致；layout/table
  stage mask 必须完整覆盖 shader resource stage mask。

**B4 — ResourceState mapper**（决策 5）
- `d3d12_resource_state.h/.cpp`，纯函数、无 default 兜底、全枚举覆盖。

**B5 — Minimal descriptor storage + root signature / PSO proof**（决策 4）
- 实现 backend-private bounded descriptor storage：CBV/SRV/UAV heap、SAMPLER heap、
  generation/free-list/non-zero fence retirement、预算耗尽显式错误。不得使用 throwaway heap。
- 构造一个 CBV table + SRV table + sampler table 的 root signature 和 graphics PSO，
  证明一个 `UniformBuffer` + `CombinedImageSampler` 的 bind group layout 能被 D3D12 表达。
- D1 做到 unit-level construction validation 即可；真实 draw 是 stretch。root signature budget、
  backend-private `maxBindGroups` 和 `maxPushConstantBytes` 必须从真实布局推导；public
  clear-only `RHIFeatureProfile` 不得因此暴露尚未接通的 bind/resource/draw 能力。

**B6 — Device-lost/debug plumbing**
- D3D12 fence wait / teardown / present 路径检查 device removed reason，设置 lost flag 并触发
  callback。Vulkan 对称处理 `VK_ERROR_DEVICE_LOST` 的已有错误路径。
- `enableValidation` 控制 debug layer / InfoQueue；`enableDebugLabels` 控制对象命名和 PIX markers。

**B7 — 平台门控的测试注册**
- d3d12 单元测试的 `add_test` / ctest 注册全部 `if(DUCT_RHI_ENABLE_D3D12)` 包住，否则
  `run_wsl_linux_verification.ps1`（Linux 可移植性检查）会在配置阶段直接断掉。

**B8 — Present-capable swapchain gate（public factory 接入前必做）**
- **前置项：** 需要真实 HWND，而 `Window::GetNativeHandle()` 现在返回 `SDL_Window*`。
  在 D3D12 backend-private 代码中 include SDL3，经 SDL window properties 取出 Win32 HWND；
  该实现不得污染 RHI 或 platform public header。`duct_rhi_d3d12` 必须按 B1 PRIVATE 链
  `SDL3::SDL3`。如果无法取得真实 HWND，D3D12 public factory 必须保持 disabled/unsupported
  显式错误，不得伪造 HWND，也不得创建一个不能 present 的 `RHIDevice`。
- 经 DXGI swapchain 跑通 command queue、backbuffer transition、清屏 present。单三角 present 是
  stretch；清屏 present 是 D3D12 接入 public `CreateRHIDevice` 的验收门。不接现有 SceneRenderer。

## 与 "preserve & harden" 阶段的关系

当前阶段目标是冻结功能面、收口架构，新 backend 表面上像功能扩张。本批次**有意把重心放在
Phase A 的 seam 重构**——那是对 D0 多后端抽象的硬化，不是堆功能：它把"D0 声称 backend-neutral"
变成"结构上真的 backend-neutral 且零行为回归"。本批次**特意把 device 创建路径一次做到
Instance→Adapter→Device 的前向兼容形态**——不是为了这批就要多 GPU/headless/Auto，而是因为创建
签名是 9 个公共工厂消费者（`duct_application` + 8 个 integration test）依赖、冻结后最贵改的契约；趁
现在只有一个 backend 把它定对，避免第二次推翻。
D3D12 spike 是这条 seam 的验证负载，且严格最小：adapter/device-lost/reflection/descriptor
storage 只做到避免未来推翻接口的最小子集，B5 只到构造级；但由于 public `RHIDevice` 现阶段自带
swapchain/frame/present API，B8 的**清屏 present gate 不可砍**，只有单三角 draw smoke 可砍。这与
冻结取向自洽，而非在冻结期偷推完整渲染后端。

## 文档更新

完成 D1 时至少更新：

- `docs/architecture/CODEBASE_REALITY.md`：新增 `duct_rhi_dispatch` 真实 target；说明工厂已
  收口到 dispatch 层、adapter/device-lost public seam 的真实状态、D3D12 backend spike 到达的
  层级、仍缺的 renderer integration。
- `docs/architecture/01-core/03a-rendering-rhi.md`：记录 backend-selection seam（具名工厂 +
  dispatch）、**前向兼容的 Instance→Adapter→Device 创建形态**（window-decoupled
  `EnumerateAdapters` + `AdapterSupportsPresentation` + 规范/便利两个 `CreateRHIDevice`、纯函数
  默认选择策略）、多观察者 device-lost seam、D3D12 feature profile、DXIL + reflection 与 state
  mapping 现状；记 `Backend::Auto`、持久 instance、headless device 为此 seam 上的未来追加点。
- `docs/architecture/01-core/03e-descriptor-bindless.md`：记录 D3D12 bind group →
  CBV/SRV/sampler table 的实际选择，并标注 D1 是 bounded minimal descriptor storage，不是完整
  global/frame/transient allocator，也不是 throwaway heap。
- `docs/architecture/01-core/03f-pipeline-cache.md`：若 D1 增加可供 future cache key 使用的
  shader bytecode hash / reflection metadata 描述，记录当前仍未实现 runtime/disk PSO cache。
- `docs/architecture/05-infrastructure/15-build-system.md`：记录 `duct_rhi_dispatch` 与
  `duct_rhi_d3d12` target、`DUCT_RHI_ENABLE_D3D12` 选项（WIN32 默认 ON / 非 WIN32 强制 OFF）门控
  d3d12 子目录与 dispatch 链接的例外约定、dispatch 静态链两 backend 的拓扑权衡、Windows-only
  linkage、D3D12 backend-private HWND 查询导致 `duct_rhi_d3d12` 对 `SDL3::SDL3` 的 PRIVATE 链接
  要求、消费者改链 dispatch、CI/build gating、DXIL fixture 复现脚本。
- 若涉及 archmap front-matter / 依赖 / target 归属变化，按 AGENTS.md「archmap」流程
  更新 front-matter 并重新生成，不手改生成产物。

## 验证

```powershell
# Phase A 验收门：seam 重构后行为零变化（先单独过这步）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure

# Phase A GPU/window 验证（需要 Vulkan GPU + display；默认 no-benchmark preset 不启用 GPU tests）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure

# Phase B：D3D12 target 与 spike 测试
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_rhi_d3d12
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "d3d12|rhi_shader_pipeline|rhi_bind_groups|rhi_resource_desc|rhi_adapter|device_lost|rhi_dispatch"

# Windows 纯 Vulkan 构建口：D3D12 关闭时 dispatch 仍必须可构建，且 D3D12 分支返回显式 disabled 错误
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake -D DUCT_RHI_ENABLE_D3D12=OFF
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_rhi_dispatch
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "rhi_dispatch"

# DXIL fixture reproducibility (local only when dxc is available; missing dxc must be reported)
.\tools\compile_dxil_fixture.ps1

# Linux 可移植性（必须仍绿——证明 d3d12 gating 正确，dispatch 在非 Windows 只走 Vulkan）
.\tools\run_wsl_linux_verification.ps1 -Compiler both

git diff --check
```

`debug-nmake-no-benchmark` 只证明默认 enabled tests，不证明 GPU/window integration 路径。若本机有
Vulkan GPU + display，Phase A 必须额外跑 `debug-vcpkg-gpu` / `debug-gpu`；若没有 GPU/display，报告里
必须明确写"GPU/window tests 未运行：缺少 GPU/display"，不得把默认 CTest 通过描述为 GPU 路径已验证。
如果 local Windows SDK、D3D12 runtime、D3D12 debug layer 或 DXC 不可用，验证输出必须写明缺失项；
不得把测试跳过描述为通过。`compile_dxil_fixture.ps1` 在缺少 dxc 的机器上可以记为未运行，但
不能把旧 blob 当作已复现。Phase A 与 Phase B 必须分别报告结果——Phase A 未达零回归门，不进 Phase B。
