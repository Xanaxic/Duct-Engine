# Batch D1 — D3D12 Backend Spike + RHI 后端选择地基（可执行 spec）

> **执行前提：** 先读 `AGENTS.md`、`CODEBASE_REALITY.md`、`03a-rendering-rhi.md`、
> `03e-descriptor-bindless.md`、`15-build-system.md` 和本文件。
>
> **本批次的真正主体不是"画出 D3D12 三角形"，而是把多后端选择地基（backend-selection
> seam）做成工业级正确形态。** D3D12 spike 只是用来证明这条 seam 真的 backend-neutral。
> 如果 seam 不先做对，D3D12 接进来只会在错误路径上越堆越多。

## 背景：为什么必须先重构 seam

当前 `rhi::CreateRHIDevice(config, window)` 的**唯一定义**在 `duct_rhi_vulkan`
（`engine/rendering/vulkan/vk_device.cpp`）里，内部 `switch(preferredBackend)` 对
`Backend::D3D12` 直接返回 "not implemented"。`duct_application` 和所有 GPU integration
test 都 PRIVATE 链接 `duct_rhi_vulkan` 来拿这个工厂。`duct_rhi` 本身是纯 contract 库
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
   contract 真的能映射到 D3D12：device/feature profile、DXIL shader、ResourceState 映射、
   一个 CBV + combined image sampler 的 root signature/PSO 构造。
3. **（smoke，stretch）** 经真实 HWND 创建 DXGI swapchain，跑清屏/单三角 present。

## 非目标

- 不接 SceneRenderer、Editor viewport、post-processing 或 ImGui backend。
- 不做 bindless、global/frame/transient descriptor allocator、shader reflection 或 PSO disk cache。
- 不做跨平台 D3D12 emulation；D3D12 backend 只在 Windows 构建。
- 不引入 silent fallback：D3D12 不可用、DXIL 格式错误、root signature 不匹配、请求的 backend
  在本平台不存在，都必须返回显式 `Result` 错误。
- 不让 public RHI header（`engine/rendering/rhi/**`）include Windows、D3D12、DXGI、
  D3DCompiler 或 DXC native headers；具名工厂 header 也只能出现 backend-neutral 类型。
- **不实现 backend 自动选择策略（`Backend::Auto` / 平台默认 + 回退）**：dispatch 只按
  `preferredBackend` 显式分发，不存在则显式失败。Auto 策略留作后续，本批次只留设计注记。
- **不实现 instance/adapter 两阶段枚举**（多 GPU、headless adapter 选择）。这是真实的未来
  seam，但不是 D3D12 spike 的承重项；只在文档里记一句"未来在此扩展"，不在本批次发明。
- **不新增 DXC / DirectX 的 vcpkg 依赖**（见架构决策 3）。

## 当前地基

| 范围 | D0 后事实 |
|------|-----------|
| 工厂位置 | `rhi::CreateRHIDevice` 唯一定义在 `duct_rhi_vulkan`，app/test 直接链该 backend。**本批次第一步就是改掉它。** |
| Backend enum/config | `Backend::{Vulkan,D3D12}` 与 `RHIConfig::preferredBackend` 已存在；只有 Vulkan 可运行，D3D12 选择当前显式失败。 |
| Feature profile | `RHIDevice::GetFeatureProfile()` 暴露 backend、push/root constant 上限、bind group 上限、能力位（含 `supportsSeparateTextureSampler` / `supportsCombinedImageSampler`）。 |
| Shader bytecode | `ShaderModuleDesc` 显式携带 `ShaderBytecodeFormat::{Spirv,Dxil}`、`bytecode`、`entryPoint`；公共 `Validate()` 对 SPIR-V 校验 magic，DXIL 留给 backend 校验。 |
| Bind group | 公共 RHI 用 `BindGroupLayoutHandle`/`BindGroupHandle`；当前只支持 `UniformBuffer` 和 `CombinedImageSampler`，`count==1`（`count>1` 公共层显式拒绝）。 |
| Resource state | 公共 `ResourceState` 已覆盖 Undefined/Common/Present/CopySrc/CopyDst/Vertex/Index/Uniform/ShaderRead/ShaderWrite/ColorAttachment/DepthWrite/DepthRead/ResolveSrc/ResolveDst。 |
| 平台 native handle | `platform::Window::GetNativeHandle()` 返回 `SDL_Window*`，**不是 HWND**。DXGI swapchain 需要真实 HWND——见 Task 6 的前置项。 |

## 架构决策

### 1. Backend-selection seam：具名工厂 + 中立 dispatch（本批次核心）

**目标形态：**

- `duct_rhi`（纯 contract）**不变**，仍只链 `duct_core`，仍声明
  `rhi::CreateRHIDevice(config, window)`，但**不再定义它**。
- 每个 backend 暴露一个 backend-neutral 签名的**具名工厂**：
  - `engine/rendering/vulkan/vk_factory.h` → `rhi::CreateVulkanDevice(config, window)`
  - `engine/rendering/d3d12/d3d12_factory.h` → `rhi::CreateD3D12Device(config, window)`
  - 两个 header 只出现 `RHIConfig` / `platform::Window` / `RHIDevice` / `Result`，
    **零 native 类型**，因此 dispatch TU 可以安全 include 两者。
- 新增中立 target `duct_rhi_dispatch`（目录 `engine/rendering/rhi_dispatch/`），
  **唯一**拥有 `rhi::CreateRHIDevice` 的定义。它 `switch(preferredBackend)`：
  - `Vulkan` → `CreateVulkanDevice(...)`
  - `D3D12` → `#if defined(DUCT_PLATFORM_WINDOWS)` 调 `CreateD3D12Device(...)`，
    否则返回显式 "D3D12 unavailable on this platform"。
  - 未知 backend → 显式 Err。
- `duct_rhi_dispatch` 链：`duct_rhi_vulkan`（全平台）+ `duct_rhi_d3d12`（仅 WIN32）。
- **所有原本链 `duct_rhi_vulkan` 拿工厂的 target（`duct_application` + 8 个 GPU
  integration test）改链 `duct_rhi_dispatch`。**

**为什么这样而不是别的：** contract 库保持纯净；无 `LNK2005`；无反向依赖；无 static-init
dead-strip 黑魔法；平台门控就是一个 `#if`。这是 Diligent 的具名工厂思路 + 单一 dispatch
收口，静态链接下最透明。

**回退/枚举留口（只记不做）：** `Backend::Auto`、平台默认+显式回退策略、instance/adapter
两阶段枚举，都在 dispatch TU 的注释和 `03a` 文档里记为未来扩展点，本批次不实现、不发明占位类型。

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
- **DXIL fixture 必须可复现，不能是 magic binary。** 在 fixture 旁同时提交：
  `.hlsl` 源 + 一个 `README` 记录精确的 `dxc` 调用命令行（target profile、entry、
  `-Fo` 等）。CI 不跑 dxc，但任何人能据此重算出同一 blob。
- **不新增 DXC / DirectX vcpkg 依赖。** `d3d12.lib`/`dxgi.lib`/`d3dcompiler` 来自
  Windows SDK（MSVC 自带），私有链接到 `duct_rhi_d3d12`，不进 `vcpkg.json`。

### 4. BindGroup → root signature + descriptor heap 的显式小模型

D1 只支持与公共 v0 一致的 `UniformBuffer` 和 `CombinedImageSampler`，明确映射：

- D3D12 原生**没有** combined image sampler，且 SRV 与 sampler 必须分属不同 heap。因此
  D3D12 backend 的 `RHIFeatureProfile` 报 `supportsSeparateTextureSampler = true`、
  `supportsCombinedImageSampler = true`（combined 是 RHI 语义，由 backend 内部拆成
  SRV descriptor + sampler descriptor 两个 table 实现）。
- `UniformBuffer` → **CBV descriptor table**（不用 root CBV）。理由：D1 的目的就是验证
  descriptor heap + table 模型，root CBV 会绕过它，失去验证价值。
- `CombinedImageSampler` → SRV descriptor table + sampler descriptor table。
- shader-visible heap 至多两个（CBV/SRV/UAV 一个、SAMPLER 一个），root signature 控制在
  64 DWORD 预算内；`maxBindGroups` / `maxPushConstantBytes` 按真实 root signature 布局
  推导填入 feature profile，**不写 magic 常量**。
- `count > 1` 仍按公共 validation 拒绝，不偷偷变 descriptor array。
- **D1 里的 descriptor heap 与 root signature 是一次性证明件，不是 allocator 设计。**
  文档与代码注释必须标注"throwaway, not the allocator design"，避免它和 `03e` 里保留的
  global/frame/transient pool 真实设计互相固化。

### 5. ResourceState 映射独立实现，无 fallthrough

新增 backend-private `d3d12_resource_state.*`，把 `ResourceState` 映射到
`D3D12_RESOURCE_STATES`。要求：

- 覆盖全部公共枚举值，`switch` 无 default 兜底（缺一个值编译期暴露）。
- buffer-only 状态绝不映射到 image layout 概念；不复用任何 Vulkan layout helper。
- 对上下文不适用的状态返回显式 Err 或明确的 restricted mapping，不 silent default。
- 该 mapper 可纯函数化、不依赖 device，便于 unit 直接覆盖。

### 6. Device 生命周期与 debug layer（工业级必做项）

- **teardown 用真实 fence flush。** D3D12 没有 `vkDeviceWaitIdle` 等价物，
  `WaitIdle()` / 析构前必须在 command queue 上 Signal 一个 fence 并 Wait 完成，再销毁资源。
  否则 GPU 仍在引用就析构，得到的是间歇 `0xC0000005`，而非干净错误。
- **debug layer 与 `RHIConfig::enableValidation` 对齐。** `enableValidation == true` 时
  开启 `ID3D12Debug::EnableDebugLayer()` + DXGI debug + `ID3D12InfoQueue`
  break-on-error/corruption。GPU-based validation 可留 TODO，但 debug layer 本身是 spike
  阶段安全开发的非可选项。

## 实施阶段

> 分两阶段：**Phase A 是地基重构，行为零变化**；通过后再进 **Phase B 接 D3D12**。
> 这样任何回归都能被精确归因到"是 seam 重构错了，还是 D3D12 错了"。

### Phase A — Backend-selection seam（Vulkan-only，零行为变化）

**A1 — 抽出具名工厂**
- 在 `vk_factory.h` 声明 `rhi::CreateVulkanDevice(config, window)`；把
  `vk_device.cpp` 里 `CreateRHIDevice` 的 Vulkan 创建体改名为 `CreateVulkanDevice`，
  **移除其中的 `switch`/D3D12 分支**（分发不再是 backend 的职责）。
- `duct_rhi_vulkan` 不再定义 `rhi::CreateRHIDevice`。

**A2 — 新增 `duct_rhi_dispatch`**
- 新目录 `engine/rendering/rhi_dispatch/`，加进
  `engine/rendering/CMakeLists.txt`（在 `vulkan` 之后）。
- `rhi_dispatch.cpp` 定义唯一的 `rhi::CreateRHIDevice`，按决策 1 分发；D3D12 分支此刻
  仍返回显式 "not implemented / unavailable"（Phase B 才接通）。
- 链 `duct_rhi_vulkan`；`duct_rhi_d3d12` 的链接在 Phase B 用 `if(WIN32)` 加。

**A3 — 改链所有消费者**
- `engine/application/CMakeLists.txt`：`duct_rhi_vulkan` → `duct_rhi_dispatch`。
- `tests/integration/rendering/CMakeLists.txt`（8 处）与任何直接链 `duct_rhi_vulkan`
  拿工厂的 test：改链 `duct_rhi_dispatch`。仍需 Vulkan 私有符号的 test 可两个都链。

**A4 — 验证零变化**
- 全量构建 + 现有 Vulkan GPU/unit 测试全绿，行为与重构前一致。**这是 Phase A 的验收门。**

### Phase B — D3D12 spike（接到已验证的 seam 上）

**B1 — CMake 与 backend skeleton（Windows-only）**
- 新增 `engine/rendering/d3d12/CMakeLists.txt`，target `duct_rhi_d3d12`：私有链接
  `d3d12.lib` `dxgi.lib`（及需要时 `dxguid.lib`），PUBLIC 链 `duct_rhi` `duct_platform`。
- `engine/rendering/CMakeLists.txt`：`add_subdirectory(d3d12)` 用 `if(WIN32)` 包住。
- `duct_rhi_dispatch` 的 `target_link_libraries(... duct_rhi_d3d12)` 也用 `if(WIN32)` 包。
- 实现 `D3D12Device::Create()` + `CreateD3D12Device` 工厂入口：device 创建、feature
  profile 填充、debug layer（决策 6）、fence-based teardown。
- 非 Windows 平台不构建该 target，调用方看不到半可用 target。

**B2 — Shader module 与 DXIL validation**（决策 3）
- D3D12 shader module registry；拒绝非 DXIL；DXBC magic 校验；保留 entry point 供 PSO 使用；
  空 entry point 显式 Err。

**B3 — ResourceState mapper**（决策 5）
- `d3d12_resource_state.h/.cpp`，纯函数、无 default 兜底、全枚举覆盖。

**B4 — Minimal root signature / PSO proof**（决策 4）
- 构造一个 CBV table + SRV table + sampler table 的 root signature 和 graphics PSO，
  证明一个 `UniformBuffer` + `CombinedImageSampler` 的 bind group layout 能被 D3D12 表达。
- D1 做到 unit-level construction validation 即可；真实 draw 是 stretch。
- heap/root signature 标注 throwaway。

**B5 — 平台门控的测试注册**
- d3d12 单元测试的 `add_test` / ctest 注册全部 `if(WIN32)` 包住，否则
  `run_wsl_linux_verification.ps1`（Linux 可移植性检查）会在配置阶段直接断掉。

**B6 — Swapchain smoke（stretch，可砍）**
- **前置项：** 需要真实 HWND，而 `Window::GetNativeHandle()` 现在返回 `SDL_Window*`。
  在平台层（backend-private，不污染 RHI/平台公共 header）经 SDL 属性取出 Win32 HWND；
  若该前置未做，B6 直接不做，不得伪造 HWND。
- 经 DXGI swapchain 跑清屏或单三角 present，验证 command queue、backbuffer transition、
  present。不接现有 SceneRenderer。

## 与 "preserve & harden" 阶段的关系

当前阶段目标是冻结功能面、收口架构，新 backend 表面上像功能扩张。本批次**有意把重心放在
Phase A 的 seam 重构**——那是对 D0 多后端抽象的硬化，不是堆功能：它把"D0 声称 backend-neutral"
变成"结构上真的 backend-neutral 且零行为回归"。D3D12 spike 是这条 seam 的验证负载，且严格最小
（B4 只到构造级，B6 可砍）。这与冻结取向自洽，而非在冻结期偷推新渲染后端。

## 文档更新

完成 D1 时至少更新：

- `CODEBASE_REALITY.md`：新增 `duct_rhi_dispatch` 真实 target；说明工厂已收口到 dispatch
  层、D3D12 backend spike 到达的层级、仍缺的 renderer integration。
- `03a-rendering-rhi.md`：记录 backend-selection seam（具名工厂 + dispatch）、D3D12 feature
  profile、DXIL 与 state mapping 现状；记 Auto 策略与 adapter 枚举为未来扩展点。
- `03e-descriptor-bindless.md`：记录 D3D12 bind group → CBV/SRV/sampler table 的实际选择，
  并标注 D1 的 heap/root signature 是 throwaway、非 allocator 设计。
- `15-build-system.md`：记录 `duct_rhi_dispatch` 与 `duct_rhi_d3d12` target、Windows-only
  linkage、消费者改链 dispatch、CI/build gating。
- 若涉及 archmap front-matter / 依赖 / target 归属变化，按 AGENTS.md「archmap」流程
  更新 front-matter 并重新生成，不手改生成产物。

## 验证

```powershell
# Phase A 验收门：seam 重构后行为零变化（先单独过这步）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure

# Phase B：D3D12 target 与 spike 测试
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_rhi_d3d12
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "d3d12|rhi_shader_pipeline|rhi_bind_groups|rhi_resource_desc"

# Linux 可移植性（必须仍绿——证明 d3d12 gating 正确，dispatch 在非 Windows 只走 Vulkan）
.\tools\run_wsl_linux_verification.ps1 -Compiler both

git diff --check
```

如果 local Windows SDK、D3D12 runtime 或 DXC 不可用，验证输出必须写明缺失项；不得把测试跳过
描述为通过。Phase A 与 Phase B 必须分别报告结果——Phase A 未达零回归门，不进 Phase B。
