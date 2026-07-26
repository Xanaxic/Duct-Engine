# Presentation Owner Decomposition Plan

> 日期：2026-07-24
>
> 状态：P12-A--P12-E 已完成；等待父 remediation 台账随 PR 一并归档
>
> 关联台账：`docs/plans/editor-startup-multi-window-pr1-remediation-plan.md` #12

## 1. 目标

把当前集中在三个实现文件中的 presentation / viewport 生命周期责任拆到可独立审查、测试和替换
的 owner 中，同时保持公共 RHI v3、Application render-frame transaction、ImGui backend public API
和产品行为不变。

当前基线：

| 文件 | 2026-07-24 规模 | 集中的责任 |
|---|---:|---|
| `engine/rendering/d3d12/d3d12_device.cpp` | 5367 行 / 257674 bytes | device/resource/command list、target registry、batch acquire、present、resize、retirement |
| `engine/rendering/vulkan/vk_device.cpp` | 2946 行 / 143432 bytes | device/resource/frame executor、swapchain generation、batch acquire/present、recreate、retirement |
| `engine/ui/imgui_backend/imgui_viewport_backend.cpp` | 1868 行 / 86717 bytes | callback adapter、viewport state、Window/target owner、fault policy、retirement、input、monitor/DPI/IME |

完成后必须成立：

- `D3D12Device` / `VulkanDevice` 仍是 `RHIDevice` 的唯一 public backend facade。
- frame slot、command-list validation、GPU submission 和 submitted resource last-use tracking 仍由
  device/frame executor owner 负责。
- backend presentation owner 独占 native target records、registry、target-local acquire/recreate、
  native present outcome 和 GPU + WSI retirement。
- ImGui viewport owner 独占 auxiliary Window/target、显式 presentation state、fault budget 和
  retirement lease。
- Dear ImGui PlatformIO/Renderer callback adapter 只做 native 参数转换、owner lookup 和一次转发；
  callback 中不再直接修改 viewport state、fault policy 或 retirement state。

## 2. 非目标

- 不修改 `RHIDevice`、`rhi_presentation.h` 或 RHI API version。
- 不启用 Editor 产品 multi-viewport；Editor 继续显式使用
  `MultiViewportPolicy::Disabled`。
- 不改变 submit / present / signal 的 backend 原生顺序。
- 不改变 primary-first create、primary-last release、generation no-wrap、exactly-once batch consume、
  target-local failure、first-present show 或 safe-point drain 语义。
- 不把 Vulkan/D3D12 vendor 类型移入 `engine/rendering/rhi/`。
- 不用 device-wide `WaitIdle()`、callback 内等待、silent fallback 或 BestEffort policy 简化拆分。
- 不以行数下降作为唯一完成证据；责任和状态所有权必须真实迁移。
- 不顺带实施 `strict-gpu-gate-hardening-plan.md` 中的 validation、artifact 或 Editor GPU E2E 工作。

## 3. 当前仓库事实

### 3.1 已存在且必须复用的共享基础

- `engine/rendering/rhi/presentation_target_registry_internal.*` 已拥有 backend-neutral
  reserve/commit/rollback、Live/Retiring identity 和 primary/follower 顺序。
- `engine/rendering/rhi/presentation_target_retirement_internal.*` 已拥有 GPU + WSI retirement
  reservation/service contract。
- `engine/rendering/rhi/rhi_presentation.h` 已拥有 public target identity、batch token、acquire facts、
  submit outcome 和 retirement ticket。
- `tests/unit/rendering/test_presentation_target_registry.cpp` 与
  `test_presentation_target_retirement.cpp` 已覆盖共享状态机。

拆分不能复制第二套 registry、generation allocator 或 retirement tracker。

### 3.2 Device 与 presentation 的真实交界

Device 必须继续拥有：

- frame executor / frame slot；
- active command list 的来源与可执行状态验证；
- native graphics submission；
- submitted buffer/texture/pipeline/bind-group last-use progress；
- submission 已发生但无法继续跟踪时的 sticky device-lost / untrackable policy。

Presentation owner 必须拥有：

- native presentation record 和 target lookup；
- target create、info、extent notification；
- requested target 的 acquire、recreate 和 target-local unavailable/failed facts；
- active batch 的 acquired target set；
- native present 与逐 target outcome；
- target last presentation progress；
- release、retirement service、native destruction和 ticket completion。

`BeginPresentationBatch()` 和 `SubmitAndPresent()` 仍由 Device public facade 编排，因为它们横跨
frame executor 与 presentation owner。它们不应被整体搬入 presentation owner。

### 3.3 ImGui viewport 的真实交界

`ImGuiViewportBackend` 继续负责 public lifecycle facade、Required/Disabled policy 初始化、
per-frame input/IME/monitor 更新以及 supplemental presentation contract。

新的 viewport owner 负责：

- borrowed primary record 与 owned auxiliary records；
- `WindowId` / target / ImGui viewport lookup；
- `Hidden -> AwaitingFirstPresent -> Visible <-> Minimized -> Retiring`；
- Window/target create、resize、release 和 retiring Window lease；
- target-local fault policy、bounded queue 和 sticky fatal；
- `CollectPresentationTargets()`、`ProcessFrameReport()`、retirement diagnostics。

callback adapter 不得直接读取或写入 `ViewportRecord` 字段。需要的行为必须成为 owner 的具名操作，
例如 show request、position/size/focus/DPI query 或 renderer target create/resize/release。

## 4. 依赖和层级约束

- `duct_rhi_d3d12` 与 `duct_rhi_vulkan` 继续只依赖 `duct_rhi`、`duct_platform` 和各自 backend
  依赖，不互相依赖。
- 两个 backend owner 是 backend-private 类型，不进入 public include directory 或
  `RHIDevice` contract。
- `duct_imgui_backend` 继续只通过 `duct_platform` 与 `duct_rhi` 操作 Window/target；不包含 SDL、
  Vulkan 或 D3D12 header。
- internal header 必须自包含。不得把整份 `D3D12Device::Impl`、`VulkanDevice::Impl` 或
  `ImGuiViewportBackend::Impl` 移到头文件来伪装拆分。
- 若 owner 需要访问与其责任无关的 resource registry、pipeline manager 或 editor product state，
  必须停止该批并重新收窄接口，不能增加 broad friend 或“万能 context”。

## 5. 实施批次

### P12-A：边界规格和 baseline

本文件即 P12-A 的交付。

- 固定三个 owner 的责任、不变量、非目标、批次顺序和验证矩阵。
- remediation 台账只改为“修复中”；不得在任何物理拆分完成前标记 #12 已修复。
- baseline 使用当前 public/unit/GPU target 名称，不新造验证入口。

验收：

- 计划与 `03a-rendering-rhi.md`、`imgui-backend.md` 和当前代码一致。
- `git diff --check` 通过。

### P12-B：ImGui callback adapter / viewport owner 边界

优先处理 ImGui，因为现有 `duct_test_imgui_viewport_backend` 可在无真实 GPU 条件下覆盖大部分状态和
错误政策。

目标文件：

- 新增 `engine/ui/imgui_backend/imgui_viewport_owner_internal.h`
- 新增 `engine/ui/imgui_backend/imgui_viewport_owner_internal.cpp`
- 新增 `engine/ui/imgui_backend/imgui_viewport_callbacks_internal.h`
- 新增 `engine/ui/imgui_backend/imgui_viewport_callbacks_internal.cpp`
- 修改 `engine/ui/imgui_backend/imgui_viewport_backend.cpp`
- 修改 `engine/ui/imgui_backend/CMakeLists.txt`
- 按需要扩展 `tests/unit/imgui_backend/test_imgui_viewport_backend.cpp`

步骤：

1. 将 `ViewportRecord`、`RetiringWindow`、record maps、fault queue/budget、presentation state 和
   retirement operations 收进 `ImGuiViewportOwner`。
2. 为每个 PlatformIO/Renderer callback 建立具名 owner 操作；返回值继续使用现有 `Result<T>`，
   callback adapter 负责把不能返回 `Result` 的 native callback failure送回 owner。
3. 将 callback 安装/清除集中到 adapter；adapter 只通过当前 ImGui context 取得唯一 owner 并转发。
4. 保留 `ImGuiViewportBackend` 对 input、IME、monitor refresh 和 supplemental frame contract 的
   facade，避免 owner 反向依赖上层产品或 DGUI。
5. 复跑现有 budget、failure injection、SurfaceLost、first-show、event routing、retirement tests；
   对 callback 只转发和 owner lookup failure 增加针对性断言。

完成门：

- callback 实现中没有直接 `ViewportRecord` 字段修改。
- state/fault/retirement 容器只存在于 `ImGuiViewportOwner`。
- `imgui_viewport_backend.cpp` 不再定义 PlatformIO/Renderer callback bodies。
- public `imgui_viewport_backend.h` 无行为或 ABI 合同变化。

当前进度（2026-07-24）：

- 已新增 `imgui_viewport_callbacks_internal.*` 与 `ImGuiViewportCallbackOwner`；18 个
  PlatformIO/Renderer callback 只负责 current-owner lookup、一次转发和 native-required fallback。
- 已新增 `imgui_viewport_owner_internal.*`；`ViewportRecord`、retiring Window lease、lookup maps、
  presentation state、fault queue/budget、failure injection 和 retirement operations 已物理迁入
  `ImGuiViewportOwner`。
- `ImGuiViewportBackend` 只保留 public lifecycle、input/IME/monitor、supplemental frame contract 的
  facade；public header 和 public API 未变化。
- fresh Review 工作树构建已实际编译并链接 `imgui_viewport_owner_internal.cpp`；
  `duct_imgui_backend`、`duct_test_imgui_viewport_callbacks`、
  `duct_test_imgui_viewport_backend` 构建通过。
- 定向 CTest 共 27/27 通过：viewport backend 25 个、callback adapter 2 个；无 skip 或 failure。
- P12-B 完成；后续 P12-C--P12-E 的闭环记录见本节末尾。

### P12-C：D3D12 native presentation owner

目标文件：

- 新增 `engine/rendering/d3d12/d3d12_presentation_owner.h`
- 新增 `engine/rendering/d3d12/d3d12_presentation_owner.cpp`
- 修改 `engine/rendering/d3d12/d3d12_device.cpp`
- 修改 `engine/rendering/d3d12/CMakeLists.txt`
- 按需要新增 backend-private owner 单测；共享 registry/retirement tests 不复制

步骤：

1. 迁移 `D3D12PresentationRecord`、`D3D12PresentationRetirementRecord`、registry、retirement
   tracker 和 native target storage。
2. 迁移 create/info/extent、target lookup、target-local readiness/resize、present outcome、
   release/service/is-retired。
3. owner 接受最小、具名的 borrowed native dependencies；不得接受整个 `D3D12Device::Impl&`。
4. Device 保留 frame begin/abort、command list validation/execution、queue signal、resource last-use
   tracking和 public batch token consume。
5. Device 与 owner 通过显式阶段交互：
   acquire target facts → execute/present → signal common progress → 标记 acquired target progress →
   构造 public submitted outcome。
6. 保持当前 D3D12 native顺序；如果提取要求重排 Present/Signal，停止并先补顺序合同测试。

完成门：

- `d3d12_device.cpp` 不再定义 native presentation records、registry/retirement containers 或
  target destruction loop。
- public presentation methods是 device/frame 与 owner 的窄编排。
- failure after native submission 仍返回 terminal untrackable outcome，不会变成 outer `Err`。
- resize 仍只等待 target-local last present progress，不引入 device-wide idle。

### P12-D：Vulkan native presentation owner

目标文件：

- 新增 `engine/rendering/vulkan/vk_presentation_owner.h`
- 新增 `engine/rendering/vulkan/vk_presentation_owner.cpp`
- 修改 `engine/rendering/vulkan/vk_device.cpp`
- 修改 `engine/rendering/vulkan/CMakeLists.txt`
- 按需要新增 backend-private owner 单测

步骤：

1. 迁移 `VulkanPresentationGeneration`、`VulkanPresentationRecord`、
   `VulkanPresentationRetirementRecord`、`VulkanRetiredGenerationRecord` 和对应容器。
2. 迁移 surface/swapchain create、target lookup、acquire/recreate、present fence pool、native present
   逐 target结果、retired generation 与 target retirement。
3. owner 通过最小 borrowed dependency set 使用 instance/physical device/device/present queue；
   frame executor 与 command list仍留在 Device。
4. Device 保留 public batch token、frame begin/abort、queue submit 和 submitted resource tracking；
   owner 提供 acquired native image/sync facts和 present outcomes。
5. 保持 `oldSwapchain` replacement、64-fence budget、zero extent、per-swapchain `pResults`、
   shared-present-queue drain 和双 completion gate 语义。

完成门：

- `vk_device.cpp` 不再定义 presentation generation/record/retirement containers。
- 任何 Vulkan failure 继续携带 native error；`VK_ERROR_DEVICE_LOST` 仍进入统一 device-lost tracker。
- failed replacement 不丢旧 generation；retirement 不只等待最后一次 present。

### P12-E：文档、结构和双 backend closure

- 更新 `docs/architecture/01-core/03a-rendering-rhi.md` 的 backend owner 划分。
- 更新 `docs/architecture/04-editor/imgui-backend.md` 的 viewport owner/callback adapter 划分。
- 更新 remediation 台账 #12 的提交和验证记录。
- 运行 include boundary、双 backend build、CPU tests；真实 GPU 测试结果必须按实际运行记录。
- 只有 P12-B、P12-C、P12-D 都完成，且没有遗留 broad Impl dependency，#12 才能标记已修复。

### Closure 记录（2026-07-25）

- **P12-C / `f2d3bc0b`**：新增 `D3D12PresentationOwner`，迁入 DXGI target/native payload、
  active batch、registry 和 retirement state。Device 继续拥有 frame executor、command
  validation、Execute/Signal、resource progress tracking 和 public batch token；owner 只接收具名
  native dependencies，不依赖整个 Device Impl。定向验证为 registry/retirement/D3D12 status
  26/26、真实 hidden multi-target D3D12 4/4。
- **P12-D / `5e453a13`**：新增 `VulkanPresentationOwner`，迁入 surface/swapchain generations、
  active target facts、acquire/present sync、64-fence pool、registry 和 retirement state。Device
  保留 frame preparation/activation、AbortFrame、queue Submit、public batch token 与 GPU progress
  polling；`oldSwapchain`、逐 swapchain `pResults`、native error/device-lost 和双 completion gate
  语义保持。定向验证为 swapchain/fence、command-list、registry/retirement 80/80，真实 Vulkan
  hidden multi-target 4/4 与 clear-resize 1/1。
- **P12-E / 本次 closure 提交**：架构文档与 remediation 台账改为反映实际 owner 边界；最终
  HEAD 的构建、CPU、GPU、include boundary、ArchMap、Linux 和 diff 验证结果以台账 #12 的
  验证记录为准。
- 三个 owner 均由独立类型和 private state 表达；没有 broad Device Impl dependency，没有公共
  RHI、ImGui public API、产品 multi-viewport policy 或 Editor UI 行为漂移。#12 已满足关闭条件。

## 6. 错误和清理合同

- create：reserve → native create → commit；任一步失败必须 rollback，不能泄漏 Window/target slot。
- acquire：每个 request 必须得到 acquired/unavailable/failed 之一；Active batch 必须恰好一次 abort
  或 submit。
- submit：native GPU submission 前失败返回 outer `Err`；submission 后无法跟踪返回
  `RhiUntrackableSubmission`。
- present：target-local unavailable/failure不能伪造 Presented，也不能回滚其他 target 的已提交工作。
- resize/recreate：零 extent 与瞬态 not-ready 保留旧 native generation；replacement 不完整时不能
  提前销毁旧 generation。
- release：public handle 先失效，native payload 由 retirement owner持有到 GPU + WSI 完成。
- ImGui fault：普通 auxiliary platform/target fault 只关闭对应 viewport；owner corruption、
  exactly-once 破坏、cleanup invariant 破坏或 fault budget耗尽才 sticky fatal。
- shutdown：primary borrowed object不销毁；owned auxiliary 必须先 release target、完成 ticket，再析构
  Window lease。

## 7. 验证矩阵

每批先跑目标构建，再跑对应测试。Windows 默认使用 MSVC + Ninja；只有真实失败或停滞才回退。

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_imgui_backend duct_rhi_vulkan duct_rhi_d3d12

.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_imgui_viewport_backend duct_test_presentation_target_registry duct_test_presentation_target_retirement duct_test_d3d12_present_status

.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_(imgui_viewport_backend|presentation_target_registry|presentation_target_retirement|d3d12_present_status)"

python tools/check_include_boundaries.py
git diff --check
```

GPU target至少编译：

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_vulkan_hidden_multi_target_presentation duct_test_d3d12_hidden_multi_target_presentation duct_test_imgui_backend_gpu
```

真实运行只在 GPU/display/validation 环境成立时记录：

- `duct_test_vulkan_hidden_multi_target_presentation`
- `duct_test_d3d12_hidden_multi_target_presentation`
- `duct_test_imgui_backend_gpu`
- `multi_window_lab` 的 detach/redock/resize/close/retirement 人工门

Linux 可移植性在 Vulkan/ImGui 批完成后运行：

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

## 8. 提交切片

1. `docs(rendering): plan presentation owner decomposition`
2. `refactor(imgui): separate viewport owner from callbacks`
3. `refactor(d3d12): extract presentation owner`
4. `refactor(vulkan): extract presentation owner`
5. `docs(rendering): close presentation owner remediation`

每个代码提交必须独立可编译、可回滚。不得把 D3D12/Vulkan 行为修复、validation 加固或产品能力
启用混进结构拆分提交。

## 9. 停止条件

出现以下任一情况时停止当前代码批并回到计划：

- 必须改变 public RHI v3 才能完成提取；
- 必须把整个 Device Impl 暴露给 presentation owner；
- 必须用 broad friend、全局单例或无类型 `void*` context 连接 owner；
- 必须改变 native submit/present/signal 顺序但没有先建立行为测试；
- 任一 backend 无法表达与另一 backend 等价的 public outcome；
- callback adapter 仍需直接操作 owner record；
- 现有 focused test/GPU target 无法覆盖被移动的不变量，且没有可建立的确定性测试 seam；
- 工作区出现与本计划无关的修改。

## 10. 完成定义

#12 只有在以下条件全部满足时关闭：

- 三个原始文件都不再拥有台账所列的交叉责任；
- owner 边界由类型和 private state实际表达，不是 include 文件或代码区段重命名；
- public API 和产品 policy无漂移；
- CPU 测试、include boundary、目标构建通过；
- Vulkan/D3D12 GPU target至少编译，运行证据按真实执行情况记录；
- 架构文档、CMake、remediation 台账与最终代码一致；
- `git diff --check` 通过。
