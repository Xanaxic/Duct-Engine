# RHI 后端缺口实施计划

> 2026-10-19 归档：保留 2026-09-28 至 09-29 的施工与停止决定，不作为当前执行入口。
> E1 已取证，E2–E4 已施工；E5–E7 当时因缺少真实消费者或原假设不成立而停止，并非能力已实现。
> 后续能力准入及 D7/D8 维护责任由[翻新总计划 R11](../../plans/codebase-renovation-plan.md#r11)承接。
> 当前能力以 [RHI 合同](../../architecture/01-core/03a-rendering-rhi.md)和源码为准；下文“现在/事实”均为当时记录。

| 项目 | 约定 |
|---|---|
| 状态 | 对照 2026-09-29 源码，不是表里原来的「未开始」。E2 已把设备和命令列表存成 `ID3D12Device10` / `ID3D12GraphicsCommandList7`。E3 的 Vulkan shader-read stage 已随 barrier 传递。E4 已把调试层和 GPU-based validation 拆开。E5 仍把 color attachment 数写成 1。E6 的 `BindingType` 仍只有 `UniformBuffer` 和 `CombinedImageSampler`。E7 仍是 `SubmitAndPresent`，没有队列身份和 timeline。E1 的 Agility 缺失结论没有写回本文 |
| 与维护计划的关系 | 维护计划只做行为不变的整理，并已收口到 P7。本文件才是这些缺口的施工合同。维护计划的执行者仍不碰这些包 |
| 角色 | 执行者按包施工。上一包进度表写明结果之前，不开始下一包 |
| feature level | **已定：保持 `D3D_FEATURE_LEVEL_11_0`。** 当前产品路径没有 mesh shader、enhanced barriers、也没有必须 12_0 以上才能表达的资源或着色器能力。提高 feature level 会拒绝现在能创建的适配器。这不是接口代际 |
| 接口代际 | **已定：存储接口收到 `ID3D12Device10` / `ID3D12GraphicsCommandList7`。** 这是 enhanced barriers 那一代。mesh shader 要的 `CommandList6` 被这一代覆盖。本计划不调用这些接口上的新方法 |
| 提交 | 未授权。任何包都不提交、不推送，除非用户另行要求 |

## 0. 顺序

依赖是这个顺序的原因。不能并行开工。

| 顺序 | 包 | 对应登记 | 这一包结束时世界变成什么样 |
|---|---|---|---|
| 1 | E1 | D2a | 知道 Agility 没加载时，设备创建是失败还是退回系统运行时。不改产品行为 |
| 2 | E2 | D2b | 设备和命令列表按 Device10 / CommandList7 创建。feature level 仍是 11_0。不调用新方法 |
| 3 | E3 | D1 | Shader read 的 Vulkan stage 跟 FrameGraph 的访问阶段走，不再固定成片元着色器。缺省仍是片元，现有路径不变 |
| 4 | E4 | D6 | D3D12 调试层和 GPU-based validation 分成两个开关。默认与今天相同：开验证就两者都开 |
| 5 | E5 | D5 | 多个 color attachment 和采样数进入管线描述。有真实的前向或离屏消费者，不是只加字段 |
| 6 | E6 | D4 | `rhi::BindingType` 补上已有 gpu_runtime 消费者需要、而 RHI 还不能表达的绑定。不合并两套枚举，不删 `DescriptorKind` |
| 7 | E7 | D3 | 公共提交模型出现队列身份、timeline 等待和异步上传。presentation、retirement、device-lost 一起改 |
| — | D8 | D8 | 不是单独一包。下一个给 `rhi::CommandList` 加纯虚函数的包，必须先让四个测试实现里重复的方法落到一个可配置 mock 上 |
| — | D7 | D7 | 不是单独一包。现在全仓只有 `vk_common.h` 的 `SetDebugObjectName` 一处 `vkGetDeviceProcAddr`。扩展入口超过这一处一个量级时，由那个包引入 volk |

D8 的四个测试实现是：`tests/shared/rendering/mock_rhi_device.h` 的 `MockCommandList`、`tests/shared/rendering/recording_command_list.h`、`tests/unit/rendering/test_frame_graph.cpp` 的本地 `MockCommandList`、`tests/unit/rendering/test_postprocess.cpp` 的 `PostprocessCommandList`。后两个有故障注入和交错记录，不能收成“全部返回 Ok”。

## 1. 所有包共用

- 不改 `vcpkg.json`、`CMakePresets.json`、`config/*.toml`、`.clang-format`。E2 不升级 Agility 包版本。
- 不重录 golden，不改 `tests/data/`。
- 不 `git stash`、`reset`、`clean`，不动 labs 和其他未提交工作。
- 构建与测试命令用维护计划第 0.4 节。GPU 没跑就写“未跑”。
- 日常树 `debug-msvc-vcpkg-ninja`，GPU 树 `debug-msvc-vcpkg-ninja-gpu`。不另建树。
- 每包交付沿用维护计划第 0.5 节格式。

## 2. E1 — Agility 加载失败时设备创建做什么

**事实：** `d3d12_agility_exports.cpp` 导出 `D3D12SDKVersion = D3D12_SDK_VERSION` 和 `D3D12SDKPath = ".\\D3D12\\"`。`cmake/DuctRuntimeDlls.cmake` 把 Agility 的 Core/Layers DLL 拷到可执行文件旁的 `D3D12/`。设备创建在 `d3d12_device.cpp` 调用 `D3D12CreateDevice`。没有任何代码检查 DLL 是否真的被加载，也没有在失败时打出“退回系统运行时”的诊断。

**允许修改的文件：** 无。本包只取证。可以把命令和结论写回本文件进度表。

**步骤：**

1. 用现有 GPU 测试确认正常路径能创建 D3D12 设备（`tests/integration/rendering` 的 `-L d3d12` 里任意一个会 `CreateDevice` 的用例即可，先 `-N`）。
2. 把该测试可执行文件旁的 `D3D12/` 目录改名挪开（测完改回，不删除）。再跑同一个用例。
3. 记录：设备创建成功还是失败；失败的 HRESULT 和诊断原文；成功时是否仍能调用 `ID3D12Device5` 上已有的方法。不要用日志猜测，把测试输出贴进进度表。

**停止条件：** 挪开 DLL 之后无法判断成功或失败。不要为了取证去改加载代码。

**验收：** 进度表里有一句明确结论，二选一：“Agility 缺失时 `D3D12CreateDevice` 失败”或“Agility 缺失时设备仍创建成功（系统运行时）”。

## 3. E2 — 存储接口收到 Device10 / CommandList7

**前置：** E1 的结论已写入进度表。

**固定决定：**

1. `ComPtr<ID3D12Device5> device_` 改为 `ComPtr<ID3D12Device10>`。`ComPtr<ID3D12GraphicsCommandList4>` 和内部 `CommandList` 持有的 `ID3D12GraphicsCommandList4&` 改为 `ID3D12GraphicsCommandList7`。`NativeCommandList()` / `ResetCurrentCommandList()` 的返回类型跟着改。创建处继续用 `IID_PPV_ARGS`，不加 `As()`，不写“拿不到 10 就退回 5”的分支。
2. `D3D_FEATURE_LEVEL_11_0` 的两处（`d3d12_device.cpp` 的创建、`d3d12_adapter.cpp` 的探测）保持 11_0。
3. 适配器探测与真实创建用同一个接口 IID。`d3d12_adapter.cpp` 里硬件探测的 `ComPtr<ID3D12Device> probeDevice`，以及软件适配器用 `__uuidof(ID3D12Device)` 的那次空探测，都改成 `ID3D12Device10`。探测成功的意思改成“能创建我们实际存储的接口”。
4. 若 E1 结论是“Agility 缺失时设备仍创建成功”，E2 在升接口之前先让缺失失败：设备创建前确认 Agility Core DLL 已按 `D3D12SDKPath` 加载；没有加载就返回现有的设备创建失败路径，诊断里写明 Agility 运行时没有加载。不新增配置开关。
5. 不调用 `ID3D12Device10` / `ID3D12GraphicsCommandList7` 上相对 Device5 / CommandList4 新增的方法。enhanced barriers 和 mesh shader 不在本包。
6. 函数参数里只需要基类方法的 `ID3D12Device&` / `ID3D12GraphicsCommandList&` 保持基类。需要把派生指针赋给基类参数时用隐式转换。出现必须 `static_cast` 下行或 `As()` 时停下。

**允许修改的文件：** `engine/rendering/d3d12/` 内因类型名和 Agility 加载检查而必须改的文件。测试里的 WARP `ComPtr<ID3D12Device>` 辅助只有在创建失败、而且失败原因是接口 IID 时才改成 `ID3D12Device10`。不改期望像素。

**验收：**

- `rg -n "ComPtr<ID3D12Device5>|ComPtr<ID3D12GraphicsCommandList4>" engine/rendering/d3d12` 零命中。
- `rg -n "D3D_FEATURE_LEVEL_11_0" engine/rendering/d3d12` 仍是创建和探测那两处，数值仍是 11_0。
- 日常树 `duct_rhi_d3d12`、`duct_editor`、`duct_runtime` 和 `tests/unit/rendering` 的全部 `duct_test_d3d12_*`，并运行 `^duct_test_d3d12_`。
- GPU 树 `-L d3d12` 全部通过，含 `duct_test_d3d12_forward_pipeline` 和 `duct_test_d3d12_ray_tracing_unsupported_or_smoke`。
- 若本包加入了 Agility 缺失即失败：把 `D3D12/` 目录挪开后，设备创建测试必须失败且诊断含 Agility；测完恢复目录。

**停止条件：** GPU 上设备或命令列表创建失败；需要下行转换；为了编译通过去调用新接口方法。

## 4. E3 — Shader read 的 Vulkan stage 不再固定成片元

**事实：** `PipelineStageForLayout2` 在 `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL` 上返回 `VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT`。`ResourceBarrierDesc` 没有阶段字段。`FrameAccessStage` 已经有 `VertexShader`、`FragmentShader`、`ComputeShader`。RHI 不能 include frame graph。

**固定决定：**

1. 在 `rhi::ResourceBarrierDesc` 增加 `ShaderStageMask shaderReadStages = ShaderStageMask::Fragment`。只在 `after` 或 `before` 为 `ResourceState::ShaderRead` 时被 Vulkan 读取。默认 Fragment，所以不填这个字段的现有调用保持今天的 stage。
2. FrameGraph 在生成 barrier 时，把该次 use 的 `FrameAccessStage` 映射进去：`VertexShader` → `ShaderStageMask::Vertex`，`FragmentShader` → `Fragment`，`ComputeShader` → `Compute`。`Unknown` 和附件/传输阶段不改这个字段，留默认。
3. Vulkan 的 shader-read layout 用这个 mask 合成 `VkPipelineStageFlags2`。mask 为空时仍用片元阶段。
4. D3D12 传统 resource barrier 只有资源状态、没有顶点/片元阶段。本包不把 D3D12 改成 enhanced barriers。D3D12 忽略 `shaderReadStages`。这不是疏忽：传统屏障表达不了这个区别。
5. 不改 `PipelineStageForLayout2` 里其他 layout 的返回值。

**验收：** 现有 Vulkan GPU `-L vulkan` 全部通过，且没有新的 `VUID-`。另有单元测试覆盖：Vertex、Fragment、Compute 三个 mask 映射到对应的 `VK_PIPELINE_STAGE_2_*`，默认 mask 仍是片元。D3D12 GPU `-L d3d12` 里 golden 通过。

**停止条件：** 为了让阶段生效而改 D3D12 屏障模型，或默认 mask 不是 Fragment 导致现有着色器读屏障变了。

## 5. E4 — 拆开 D3D12 调试层和 GPU-based validation

**事实：** `d3d12_validation_diagnostics.cpp` 在 `EnableDebugLayer()` 成功后，只要 `ID3D12Debug1` 查询成功就 `SetEnableGPUBasedValidation(TRUE)`。没有第二个开关。

**固定决定：**

1. 验证策略增加一个独立选择，只表达“GPU-based validation 开或关”。默认与今天相同：调试层开启且 `ID3D12Debug1` 可用时，GPU-based validation 开启。
2. 调试层关闭时，GPU-based validation 必须也关闭。不能出现只开 GBV、没有调试层。
3. 配置来自现有 RHI config / 引擎配置的同一路径，不新造一套文件格式。`config/engine.toml` 的默认内容不改，所以缺省行为不变。
4. 查询 `ID3D12Debug1` 失败时仍只记警告并继续 CPU 验证，与今天相同。

**验收：** 单元测试覆盖三种组合：调试层关则 GBV 关；调试层开且未要求 GBV 则 GBV 关；调试层开且要求 GBV（默认）则与今天一样尝试开启。GPU `-L d3d12` 在默认配置下通过。

**停止条件：** 需要改默认 `config/engine.toml` 才能保持今天的行为。

## 6. E5 — 管线描述能表达多个 color attachment 和采样数

**现在：** `rhi::GraphicsPipelineDesc` 只有一个 `colorAttachmentFormat`，没有 `sampleCount`。注释写明 blend 只服务这一个附件。`PipelineHandle` 同时表示 layout 和 pipeline。

**固定决定：**

1. 先有一个当前产品路径上的真实消费者再改描述。消费者是前向或离屏管线里已经存在的第二次 color 写入，或一处已经写死的采样数。没有这样的调用点就停，不预置字段。
2. 多个 color attachment 用一个序列表达 format 和 blend，长度至少为 1。今天的单附件管线是长度 1 的序列，blend 默认与现在的 `ColorBlendState` 相同。
3. `sampleCount` 默认 1。不等于 1 的值在后端还不能创建 MSAA 管线时返回明确错误，不静默当成 1。
4. `PipelineHandle` 继续同时表示 layout 和 pipeline。拆开句柄类型是另一次身份迁移，不塞进本包。

**停止条件：** 找不到真实的第二附件或采样数消费者。不要用测试里的假管线充当消费者。

## 7. E6 — 补 RHI 还不能表达、但 gpu_runtime 已经在用的绑定

**现在：** `rhi::BindingType` 只有 `UniformBuffer` 和 `CombinedImageSampler`，并且禁止数组。`gpu_runtime::DescriptorKind` 还有 `StorageBuffer`、`SampledTexture`、`StorageTexture`、`Sampler`。`BindlessResourceKind` 另有一套。

**固定决定：**

1. 不把两个枚举合成一个，不给 `DescriptorKind` 改名，不删除数组限制的现有校验。
2. 只有某个 gpu_runtime 生产路径已经要创建一种 `BindingType` 表达不了的绑定，才把那一种加进 `BindingType`，并接上 Vulkan 和 D3D12 的 layout/绑定。一次加一种，带那个消费者的测试。
3. bindless 数组仍然不做，除非那个消费者的合同就是数组。那时单独写数组的边界，不借本包顺手放开。

**停止条件：** 只是两边词不同，没有生产调用失败。词不同本身不构成这一包。

## 8. E7 — 提交模型

**现在：** 公共 API 没有 Queue。每个后端一个图形队列，上传在提交里同步等待。没有 timeline semaphore。

**固定决定：**

1. 本包开始前先写清三件事，写在本文件里再改代码：队列身份谁持有、上传失败时 GPU 资源谁释放、device-lost 发生在等待 timeline 期间如何结束。这三件没有写下来就不动代码。
2. 第一个可观察步骤只做图形队列上的 timeline 等待，替换上传路径里无界的同步空等。不引入计算队列或拷贝队列。
3. 计算/拷贝队列、跨队列所有权转移放到这个第一步被 GPU 测试证明之后。那是后续包，不写进同一次改动。

**停止条件：** 为了让上传返回而忽略提交错误，或在第一步就加第二条队列。

**三件事（2026-09-28 写入，先于任何 E7 代码）：**

1. 队列身份归后端设备实现里的那一条图形队列（D3D12 `FrameExecutor` 的 `commandQueue_`，Vulkan 设备上的图形队列）。这一步不新增公共 Queue 类型。
2. 上传或拷贝等待失败时，调用方传入的 GPU 资源仍归调用方。命令列表已关闭的错误沿现有 `Result` 返回，不在等待失败时把用户的 buffer/texture 释放掉。
3. 等待期间 device-lost：沿现有 fence 等待失败路径返回错误，不把这次等待记成成功。

**第一步核对：** D3D12 `SubmitAndWaitInternalCopy` 在 `ExecuteCommandLists` 之后 `SignalFence`，再 `WaitForFenceValue(刚提交的值)`。Vulkan 拷贝等待的是这一次提交的 `transientFence_`（`vkWaitForFences`，超时 `UINT64_MAX`）。两边都已经是“这一次提交”的等待，不是 `QueueWaitIdle` 那种无界空等。因此本步不引入 timeline semaphore，也不加第二条队列。

## 9. 进度

| 包 | 状态 | 记录 |
|---|---|---|
| E1 | 已取证 | 2026-09-28。`duct_test_d3d12_clear::D3D12ClearIntegration.ClearsMultipleFramesAndHandlesResize`：DLL 在时 Passed。挪走整个 `D3D12/` 或只挪走 `D3D12Core.dll`（留下 `d3d12SDKLayers.dll`）都在 `D3D12CreateDevice` 之前失败：`D3D12GetDebugInterface(ID3D12Debug) failed (HRESULT=0x887E0003)`。必开验证的创建路径是失败，不是退回系统运行时。目录和 Core DLL 已改回 |
| E2 | 已施工 | 存储改为 Device10 / CommandList7。feature level 仍是 11_0。未加 Agility 预检，因为 E1 已是失败。日常 `^duct_test_d3d12_` 109/109。GPU `-L d3d12` 65/65，含 golden 与 real model |
| E3 | 已施工 | 源掩码和目标掩码已经分开。`shaderReadSrcStages` 是资源停在 `ShaderRead` 期间的阶段并集，离开时用这份源掩码；`shaderReadDstStages` 只来自下一跳。默认仍是 Fragment。Vulkan 只在对应那一侧的 shader-read layout 上使用掩码。单元 `ShaderReadStageFollowsMaskAndDefaultsToFragment` 通过。GPU `-L vulkan` 48/48，无新 `VUID-` |
| E4 | 已施工 | `Config::enableGpuBasedValidation` 与 `RenderingConfig::gpuBasedValidation` 默认 true。验证关闭时不开启 GBV。`config/engine.toml` 未改。GPU `-L d3d12` 默认配置 65/65 |
| E5 | 停下 | `GraphicsPipelineDesc` 仍只有一个 `colorAttachmentFormat`。前向/离屏路径没有第二份 color attachment 或正在写入的采样数要这个字段。不预置 |
| E6 | 停下 | 生产绑定只有 `UniformBuffer` 和 `CombinedImageSampler`。没有调用因为缺少 `StorageBuffer` 等类型而失败。不合并 `DescriptorKind` |
| E7 | 停下 | 三件事已写在第 8 节。拷贝路径已经等待这一次提交的 fence / fence value，不是无界 QueueWaitIdle。不新增 Queue，不加第二条队列 |
| D8 | 不单开 | 挂到下一个 `CommandList` 纯虚函数 |
| D7 | 不单开 | 扩展入口仍只有 `SetDebugObjectName` 一处 |
| feature level | 已定 | 保持 `D3D_FEATURE_LEVEL_11_0` |
