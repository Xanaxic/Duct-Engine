# Batch D1 — Mini D3D12 Backend Spike（可执行 spec）

> **执行前提：** 先读 `AGENTS.md`、`CODEBASE_REALITY.md`、`03a-rendering-rhi.md`、
> `03e-descriptor-bindless.md`、`15-build-system.md` 和本文件。D1 是 D0 多后端 RHI
> contract 之后的最小 D3D12 接入验证批次，不实现完整 renderer backend。

## 目标

在 Windows 上新增一个最小 `duct_rhi_d3d12` backend spike，用真实 D3D12 device/swapchain
路径验证 D0 的 backend-neutral contract：

- `Backend::D3D12` 能创建明确的 D3D12 feature profile。
- `ShaderBytecodeFormat::Dxil` 能进入 D3D12 shader module / pipeline path。
- `ResourceState` 能映射到 D3D12 resource states，不复用 Vulkan layout 概念。
- `BindGroup` 能被映射到 D3D12 root signature + descriptor heap 方案，而不是把 Vulkan
  descriptor set 语义搬过去。

## 非目标

- 不接 SceneRenderer、Editor viewport、post-processing 或 ImGui backend。
- 不做 bindless、global/frame/transient descriptor allocator、shader reflection 或 PSO disk cache。
- 不做跨平台 D3D12 emulation；D3D12 backend 只在 Windows 构建。
- 不引入 silent fallback：D3D12 不可用、DXIL 格式错误、root signature 不匹配都必须返回显式
  `Result` 错误。
- 不让 public RHI header include Windows、D3D12、DXGI、D3DCompiler 或 DXC native headers。

## 当前地基

| 范围 | D0 后事实 |
|------|-----------|
| Backend enum/config | `Backend::{Vulkan,D3D12}` 与 `RHIConfig::preferredBackend` 已存在；只有 Vulkan backend 可运行，D3D12 选择必须显式失败。 |
| Feature profile | `RHIDevice::GetFeatureProfile()` 暴露 public RHI 已实现的 backend、push/root constant 上限、bind group 上限和能力位。 |
| Shader bytecode | `ShaderModuleDesc` 显式携带 `ShaderBytecodeFormat::{Spirv,Dxil}`、`bytecode`、`entryPoint`。 |
| Bind group | Public RHI 使用 `BindGroupLayoutHandle` / `BindGroupHandle`；Vulkan backend 私有映射到 descriptor set。 |
| Resource state | Public `ResourceState` 已扩展到 buffer、copy、shader、attachment、present、resolve、depth read/write 状态。 |

## 架构决策

### 1. Backend target 独立

新增 `engine/rendering/d3d12/` 与 `duct_rhi_d3d12` 静态库。该 target 只在 Windows 构建，并且
私有链接 D3D12/DXGI/DXCompiler 依赖。`duct_rhi` 继续只依赖 `duct_core`。

### 2. D3D12 native 类型只存在于 backend-private 层

允许 `d3d12_device.*`、`d3d12_command_list.*`、`d3d12_shader.*` 等文件包含 Windows/D3D12
headers。禁止 public RHI headers 暴露 `ID3D12*`、`DXGI_*`、`D3D12_*` 类型。

### 3. Shader contract 先验证 DXIL

`D3D12Device::CreateShaderModule()` 只接受 `ShaderBytecodeFormat::Dxil`。D1 可以使用已提交的
最小 DXIL fixture 或测试内嵌 byte vector；不得把 SPIR-V 自动转换为 DXIL，也不得在 DXIL 不可用时
回退到 Vulkan shader。

### 4. BindGroup 映射先做显式小模型

D1 只支持与当前 public v0 一致的 `UniformBuffer` 和 `CombinedImageSampler`，并明确 D3D12 mapping：

- `UniformBuffer` -> CBV descriptor table 或 root CBV，按实现选择其一并写入文档。
- `CombinedImageSampler` -> SRV descriptor table + sampler descriptor table；combined 是 RHI 语义，
  D3D12 backend 必须拆成 texture view 与 sampler storage。
- `count > 1` 仍按 public validation 拒绝，不能偷偷变成 descriptor array。

### 5. ResourceState 映射独立实现

新增 backend-private `d3d12_resource_state.*`，把 `ResourceState` 映射到 D3D12 states。禁止复用
Vulkan layout helper 或把 buffer-only state 映射到 image layout。

## Task 分解

### Task 1 — CMake 与 backend skeleton

- 新增 `engine/rendering/d3d12/CMakeLists.txt`。
- 新增最小 `D3D12Device` / factory 入口，先覆盖 device creation、feature profile 和 teardown。
- Windows 以外平台不构建 `duct_rhi_d3d12`，调用方也不得看到半可用 target。

### Task 2 — Shader module 与 DXIL validation

- 实现 D3D12 shader module registry。
- 拒绝非 `ShaderBytecodeFormat::Dxil`。
- 保留 entry point 字符串并在 pipeline creation 时使用；空 entry point 返回显式错误。

### Task 3 — ResourceState mapper

- 新增 `d3d12_resource_state.h/.cpp`。
- 覆盖 present/copy/shader/color/depth/resolve/buffer states。
- 为无效或上下文不适用状态返回显式错误或明确的 restricted mapping，不做 silent default。

### Task 4 — Minimal pipeline / bind group proof

- 建立最小 root signature 和 graphics PSO path，验证一个 CBV + combined image sampler layout 可以被
  D3D12 backend 表达。
- D1 可只做到 unit-level construction validation；真实 draw 可作为 stretch goal。

### Task 5 — Swapchain smoke path（可选 stretch）

- 通过 SDL native window handle 创建 DXGI swapchain。
- 清屏或单三角 smoke test，只验证 D3D12 command queue、backbuffer transition 和 present。
- 不接现有 SceneRenderer。

## 文档更新

完成 D1 时至少更新：

- `CODEBASE_REALITY.md`：说明 D3D12 backend spike 已到哪个层级，仍缺哪些 renderer integration。
- `03a-rendering-rhi.md`：补充 D3D12 feature profile、DXIL 和 state mapping 当前事实。
- `03e-descriptor-bindless.md`：记录 D3D12 bind group 到 descriptor heap/root signature 的实际选择。
- `15-build-system.md`：记录 `duct_rhi_d3d12` target、Windows-only linkage 和 CI/build gating。

## 验证

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_rhi_d3d12
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "d3d12|rhi_shader_pipeline|rhi_bind_groups|rhi_resource_desc"
git diff --check
```

如果 local Windows SDK、D3D12 runtime 或 DXC 不可用，验证输出必须写明缺失项；不得把测试跳过描述为通过。
