# 内存观测与基线计划

修订日期：2026-09-10。适用仓库：`D:\project\Duct Engine`。

**状态：已按实现同步。** M1 GPU 读数与 staging 修复随 `bcc6380f` 提交、待用户验收；M2b/M2c 收尾合同与实现 `af4c58e2` 已提交并验收，F1/F4 审查修正已进入 `20d20642`；M3 采样接线（`45c02807`/`148f67e9`）、R15.3 有界诊断与回归（`737c7318`/`03ddd701`）、R15.4a 撤销预算与淘汰策略（`d73fe125`/`c37698b5`，条件通过）、R15.4b 预算查询与淘汰采样（`5f634e73`/`f2370a68`）均已提交。M5 其余归因、M6 持续 CI 接线仍未完成。2026-09-21 已补后端级受控失效与 D3D12 原生移除证据；Vulkan 原生 GPU fault 和用户人工签收仍缺，详见翻新计划 B6/B9。本文是内存专题的唯一活跃计划。[翻新总计划](codebase-renovation-plan.md)只保留入口和总进度。

本文替代初稿中的风险定级、批次顺序和“必须先提交才能测基线”等要求。不是全仓零泄漏证明，也不是所有批次均已具备施工条件的声明。

## 1. 执行者从这里开始

1. 本轮用户授权的是文档修订，不自动启动代码、进程采样、提交或推送。后续收到“执行 M1”等明确任务时，按本文对应批次直接完成，不另做一轮泛化全仓审计或重复请求开工许可。
2. 按角色分工：执行者完成已固定的实现、测试和事实记录；把关者负责尚未闭合的跨 owner 合同与验收；用户保留缓存/历史预算、功能支持、UI 等产品决定。析构顺序、私有 helper 落点、测试接线等常规实现选择不逐个推给用户。
3. 修订核对起点为 `252a2adfffb057814b64b1cfcd700f75b712b326`。当时 C++/CMake 无未提交差异，工作树有治理文档、此计划及其他会话材料。开工检查实际 HEAD 和相关 diff，保留 Result 工作、`.workbuddy/` 与其他任务修改，不 reset/clean/stash，不提交无关内容。
4. 本专题不使用 skill，不因初稿写过“六路”自行开启子 agent。遵守根 AGENTS、[维护规则](../engineering/code-maintenance.md) §2/§3/§4/§5、[错误策略](../architecture/01-core/error-policy.md)及所改模块合同。
5. 明确边界：不改渲染算法或既有画面，不做设备恢复，不新增监控面板，不全仓换 allocator，不 hook 全局 new/delete，不新增通用指标框架；不靠清空缓存、截断撤销历史、每帧 WaitIdle 或提前释放 pending 资源消除增长。
6. 构建、测试、原生平台、GPU、采样、人工验收和独立复核分别记录。静态分析确认的控制流错误仍要有回归；测试不存在或环境缺失时明确记缺口。

本文维护风险、实施范围、依赖、验证与进度。长期规则归维护规则，操作手册归 `docs/engineering/memory-checks.md`，实际基线归 `docs/reference/memory/`，完整日志归忽略的 `build/verification/memory-observation/`。后三处在产生实际内容时才创建。

## 2. 已核实事实及初稿更正

本节是源码复核，未进行新的编译、运行或堆采样。位置以函数为准，行号会随其他任务移动。风险级别与证据强度分开：P1 表示应优先处理的正确性或持续增长问题；P2 表示观测、覆盖或需归因的问题；产品保留策略不冒充已确认缺陷。本次没有证据支持初稿的三条统一 P0 定级。

### 2.1 已核实风险

| ID / 类型 | 触发与当前结论 | 实际管理者、证据与缺口 |
|---|---|---|
| MEM-01 / P1 / 对象失效 | Editor 已绑定 lifecycle 后，启动 gate completion 或 Workbench 初始化失败，默认析构使 lifecycle 先于 scene 结束；scene 的 Shutdown 随后访问已销毁的订阅发布者。静态调用链成立，尚未运行复现 | `editor-app/app/render/editor_render_path.cpp` 的 Impl 声明、Create、默认析构；`render_runtime_instance.cpp` 的析构/Shutdown；`transient_resource_pool.cpp` 的 Destroy/UnsubscribeFrom |
| MEM-02 / P1 / 元数据增长 | `StageUpload` 的 StagingCopy 分支每次追加 `stagingRingRecords`；修复前记录从不删除（`active` 位创建后不再变化），连续上传会扩大 CPU 记录及扫描工作，不代表 GPU staging 字节不释放。M1 已改为证明后于完成/失败边界 erase | `gpu_runtime_upload.cpp` 的 StageUpload、MarkUploadResident、FailUpload；`gpu_runtime_retirement.cpp` 的 CollectRetired；`gpu_runtime_internal.h` 的 StagingRingInFlightBytes/范围分配扫描。已提交（`bcc6380f`）、待用户验收；JobSystem slots/freeSlots 只读计数见 R15.3（`737c7318`） |
| MEM-03 / P1 / 设备失效收尾 | residency 的失效通知没有生产调用点，Vulkan 已 lost 时拒绝完成退休 token，仍持有资源的清理可走 Fatal。FrameTargetManager 等也有同类清理；不是已证实的 UAF，不能只修 residency。**现状：** M2c 已接 Shutdown abandon；2026-09-16 审查修正补 Open-transaction 回滚入口。真机 lost 仍 B6 | `render_residency_manager.cpp` 的 InvalidateForDeviceLost/RetireOrFatal，`forward_frame_target_manager.cpp` 的 RetireTextureOrFatal，`vk_frame_executor.cpp` 的 IssueCompletedRetirementToken。完整终止政策见 §4.3，已随 `af4c58e2` 实施 |
| MEM-04 / P2 / 退出验证缺口 | Application 没有直接写 CollectRetired，但调用的销毁链会执行；“最后一帧永远收不掉”的初稿结论撤销。应检查全部 owner 结束后的剩余项及检查点 | `application.cpp` 析构 → render path Shutdown → Forward DestroyOwners；`gpu_runtime_retirement.cpp` 的 RetireWithToken 会 CollectRetired，`postprocess/tonemap_pass.cpp` 的 DestroyTonemapPassResources 也会调用。尚未证明最终各域均已结束 |
| MEM-05 / P2 / 观测口径不足 | `runtimeAllocationCount` 合并 Live/Retiring；staging 修复前仅有 in-flight bytes 读数，记录增长而读数归零。M1 已补 allocation Live/Retiring 与 staging 记录数/容器容量分项 | `gpu_runtime_diagnostics.cpp` 的 CaptureLedgerSnapshot。条数/容量是新增字段，既有字段含义未改；现有函数持锁扫描，并非 O(1) |
| MEM-06 / 产品保留策略 | 撤销栈已有显式预算上限（R15.4a，`d73fe125`）；删除命令保留子树快照，有 merge 和清除 redo 分支，不是所有操作都只增不减。是否为最大 CPU 来源尚未测量 | `editor_command_stack.h/.cpp`、`delete_entity_command.h`、`scene_subtree_snapshot.h`。ICommand 和 ErasedComponentBlob 没有深层字节接口，不能声称只读一个现成数就能算完整内存 |
| MEM-07 / 潜在增长，当前无产品接线 | ResourceLoadQueue 的请求和 ticket 索引保留已完成/失败/取消记录；当前未找到 engine/editor/runtime 产品实例调用 | `resource_load_queue.h/.cpp`。记录为设施风险；不为测试先把它接入产品，不算真实 Editor 已观察到的增长 |
| MEM-08 / P2 / 部分观测缺失 | residency 的 Metrics 统计 Resident，符合这些字段名称；缺其他状态总览不等于现有字段错误。GetLoadedCount 只有资源个数，不能证明引用平衡或字节有界 | `RenderResidencyManager::RecomputeMetrics`；`ResourceRegistry::GetLoadedCount`、Load/AddRef/Unload。同一资源反复 Load 可能只增引用而不增 loaded count，必须单独验证 |

表中短文件名按以下已核实模块定位：GPU runtime 在 `engine/rendering/gpu_runtime/`，residency 在 `engine/rendering/render_residency/`，Forward 在 `engine/rendering/pipelines/forward/`，render runtime 在 `engine/rendering/render_runtime/`，transient pool 在 `engine/rendering/render_transient_runtime/`；命令栈在 `engine/ui/editor_framework/`，删除命令在 `engine/ui/editor_documents/`，资源在 `engine/resource/`，场景快照在 `engine/scene/`。

### 2.2 调研候选：保留范围，不能当已完成审计

| 范围 | 需要补的证据 | 本次处置 |
|---|---|---|
| residency 各缓存与 ResourceRegistry 引用 | 固定资源 A/B 和持续新增资源分别测试；按获取者核对成功、失败、替换、销毁的引用配对及保留策略 | M5。不能写“所有 Load 都到进程退出才释放”：ForwardEnvironment、Scene source lease、EditorDomainSession 均存在 Unload |
| OutputLogStore channel、全局日志 category、FrameLifecycle diagnostics | 固定类别/错误重复与持续新增类别分别检查；条目、容量、消费者、清空/去重时机 | M5。不直接增加上限或丢弃用户日志；FrameLifecycle diagnostics 的 Add 确实追加，但产品可重复触发频率仍需核对 |
| JobSystem 失败 slot、取消和完成消费 | 实际调用者是否总是 Wait，owner 销毁后的任务和回调是否仍可运行 | 未完成调查，不把轮询假设写成当前产品事故 |
| 原生窗口 slot/tombstone、非 owner 线程析构、presentation retirement | 确定峰值复用与每次操作增长的区别；关闭、平台销毁、暂停/无新帧时的服务入口 | M4/M5 的真实窗口场景；帧驱动调用存在不证明无新帧时仍运行 |
| ImGui、普通 STL、第三方堆 | allocator 路由与外部分配栈；进程变化和已覆盖 owner 变化的差额 | 明确覆盖盲区；不得因加了几个 owner 计数就标 CPU 内存全覆盖 |
| 静态注册、日志全局对象、窗口类、库加载 | 实际存活报告、重复初始化行为、释放配对、进程生命周期合同 | 仅作为排查线索，不是 suppression 清单；DxcLibrary 已有 FreeLibrary RAII，移出“未配对库加载”嫌疑 |

后续每项记录：生产接入状态、触发操作、证据类型、owner、结论及剩余范围。未测不排名“最大内存来源”，没有覆盖表和对应证据不标“全仓风险排清”。

### 2.3 禁止沿用的推论

- 初次复核时，`GpuRuntime::CaptureLeakReport`、`GpuRuntime::CaptureLedgerSnapshot`、`RenderResidencyManager::CapturePressureSignal` 未找到直接产品调用点，不能据此推广成“所有诊断 API 零调用”。2026-09-20 修正：residency 的候选 pressure 接口及专属计数已删除；GPU runtime 的同名能力有不同合同，予以保留。`InvalidateForDeviceLost` 是改变资源状态的入口，不归只读采样。
- 初稿“关闭时从不收集退休资源”已被间接调用链推翻，不据此先加析构兜底。健康 GPU 完成与 device lost 的终止依据必须区分；WaitIdle 返回也不能在设备失败时被当作完成证明。
- [CI](../../.github/workflows/ci.yml) 的 ASan unit 步骤为 `-L unit -LE tools`；`-LE "gpu|window|vulkan"` 作用于 integration 步骤。不能说该目录所有代码进不了 ASan，也不能用计数测试代替 UAF 检测。Windows ASan preset 已接入（§9，R08.4），但 MSVC 无 LSan：UAF/越界可查，泄漏需 WSL ASan+LSan（已裁定走 headless 驱动，不加 SDL X11 suppression）。
- 静态对象、COM/ComPtr/RAII 和没有 detach 都不能单独证明无泄漏或无悬空回调。suppression 仅针对实测、定位后确认的来源，精确限制范围，不屏蔽整个 Duct 模块。
- 未提交源码可作可复现测量；只有 HEAD 而没有对应构建产物也不够。版本规则见 §7。

## 3. 批次顺序与授权边界

| 批次 | 内容 | 当前可执行程度与依赖 |
|---|---|---|
| M0 | 修订合同、总计划引用、共享夹具位置 | 本轮文档工作；完成状态见 §9 |
| M1 | GPU 分项读数、staging 记录回收及回归 | 合同已固定；获得该批实现任务即可执行。先用新增读数观察旧错误，再修记录管理，集中验证 |
| M2a | Editor 启动失败的 lifecycle 存活期 | 合同已固定；可独立于 M1 实施，实际共享构建树不得并发 Ninja |
| M2b / M2c | 健康退出证明 / device lost 全链收尾 | 合同已补并实施（§4.3，2026-09-16），已验收（`af4c58e2`）；Open-transaction lost 回滚与 Application WaitIdle 政策为 2026-09-16 审查修正（未提交）。后端级受控失效与 D3D12 原生移除已补证；Vulkan 原生 fault 仍缺（翻新计划 B6） |
| M3 | owner 计数与日常采样接线 | 按 §4.4 的最小口径实施；采样的正式 GPU 读数依赖 M1，退出结论依赖对应 M2 子项 |
| M4 | 现状测量与验收基线 | 现状测量在版本可对应、指标可解释时即可开始，不要求先修完；受影响场景修复后在同配置复测，才能标对应约束通过 |
| M5 | 其余增长与保留策略归因 | 分 owner 推进 §2.2；已确认的引用/清理错误可交回把关者形成明确修复，不以“风格冻结”搁置，也不扩成任意淘汰策略 |
| M6 | 持续回归与 CI 分类接线 | 已稳定的计数、失败清理、内存安全回归可随修复加入；不必等 M5 全部结束，不自动新建周期任务 |

这些是责任边界，不要求七次交接或七次构建。已授权且依赖满足的项可合成一个施工波次；每个发现保留自己的结果和未完成项。

## 4. 执行合同

### 4.1 M1：GPU 读数与 staging 记录回收

**范围。** `engine/rendering/gpu_runtime/`、`tests/unit/rendering/runtime/test_gpu_runtime_targets.cpp`；residency 只读状态补充可同波处理，限定其现有模块与 `test_render_residency.cpp`。不改 RHI 上传算法、排队顺序、ticket 身份或设备完成语义。

**固定步骤。**

1. 在现有 GpuRuntimeLedgerSnapshot 中增加 allocation 的 Live/Retiring 分项，以及 staging 记录总数、容器容量。保持 `runtimeAllocationCount` 等现有字段含义；不把逻辑字节、后端分配和进程字节相加。
2. 先用旧记录管理跑同一 runtime 的多轮 Stage → Submit/完成 → Consume/Collect，证明 in-flight 字节已下降但历史记录仍按次数增长。不能只检查原有 `stagingRingInFlightBytes == 0`。
3. 回收或复用已获完成证明的 staging 记录。允许在既有安全完成/失败清理边界删除记录（本实现为证明后立即 erase，无 inactive 中间态），或使用私有空闲槽复用；执行者可选较直接的写法，但必须检查全部扫描、ticket generation 和失败回滚消费者。禁止清除仍未完成或未证完成的范围，不能把容量改成累计上传次数。
4. 回归包括：固定并发量重复多个等长循环后存储有界；未完成的上传仍占用范围；完成后可复用；失败/取消/重复终结；旧 ticket 不能命中新代记录。沿真实 UploadBuffer/UploadTexture2D 路径补至少一种实际消费者验证，不能仅调计数 accessor。
5. 同输入记录修复前后总记录数、容量与阶段耗时；不虚构 FPS 改善。记录历史扫描消除情况，相关 benchmark 只在需要耗时结论时执行。

**诊断边界。** 本批允许完整快照继续按需扫描，记录复杂度和锁范围；不把它直接放到每帧。resident 与其他状态可在单独只读快照分项，保持原 Metrics 的 Resident 含义，不为制造中间态修改资源状态机。

**停止条件。** 如必须改变 ticket 的公开身份、提交/退休合同或上传失败语义，停止依赖部分交回把关者；不通过重置 generation 或删测试强行回收。

### 4.2 M2a：启动失败的生命周期顺序

**范围。** `editor-app/app/render/editor_render_path.cpp` 的 Impl/Create/清理，必要的同模块私有支持及现有 editor_app 测试接线；runtime/pool 的现有注销合同原则上保留。

**固定方向。** lifecycle 及其 waiter 必须活得比所有借用者更久。优先修正实际成员和局部对象的生存顺序，使 scene/uiHost 在 lifecycle 仍存活时结束；核对正常 Shutdown 与失败默认析构均满足。不要增加另一个全局订阅管理器，也不能在对象不完整时硬调用需要完整 EngineContext 的正常 Shutdown。

**必须证明。** 实际 EditorRenderPath::Create 已绑定后，在后续 startup completion 或 Workbench 初始化失败时析构安全；绑定前失败也安全；正常退出和重复显式清理符合已有幂等合同；原错误保留。优先利用现有可失败配置或启动 gate，确需测试接缝时限本模块私有入口，不增加公共故障开关。

当前没有已核实的独立 `duct_test_editor_render_path` target。允许在既有 `duct_test_editor_startup_session` 中接入一份按行为命名的测试源，沿其现有 `duct_editor_app` 链接；该 target 原测试不自动证明 Create 失败路径已覆盖。若真实构造所需平台/着色器 fixture 尚不可用，提交明确的接线缺口给把关者，不用另造一套“模拟相同成员顺序”的测试宣称产品修复完成。

相关 runtime/pool 测试可验证注销协议；支持环境下的 ASan 用于验证真实悬空访问，普通测试成功不能冒称运行了 ASan。未修改后端/GPU 合同时，不仅因路径名字含 render 就扩大到整套 GPU gate。

### 4.3 M2b / M2c：先补齐收尾合同，再按裁定施工

**共同调查范围。** Application 析构、Editor/Scene render path、runtime/Forward、transient pool、residency、postprocess、frame targets、UI host、GPU runtime，以及对应后端和 presentation retirement。沿实际调用写清“停止新工作 → 处理当前帧/上传/回调 → 结束借用者 → 退休/终止资源 → 销毁 runtime/device”的真实顺序。重点检查哪些步骤可失败，不能把这句话直接当实现已有顺序。

**M2b 健康退出固定目标。** 保留已有间接 CollectRetired；在最后一个 GPU runtime 使用者完成清理之后、runtime 销毁之前形成可核对的最终状态。由 Application 的现有生命周期组织收尾，具体资源释放留在其管理者；不先给 GpuRuntime 析构加入隐式 WaitIdle。只有回归证明有遗漏，才补相应清理/最后收集。检查本次应结束的 runtime 记录、上传/描述符/资源，以及独立的主/浮动 presentation 退休；runtime 一个 retiring 计数为零不等于全部资源结束。

**M2c device lost 固定目标。** 保留现有渲染失败退出工作循环的产品行为；不引入设备恢复。追踪失效状态如何传到所有仍拥有 GPU 资源的 owner、谁停止提交、谁注销 CPU 回调、谁承担底层终止释放。`InvalidateForDeviceLost` 只是其中一项；不能只接该方法就结案。lost 时不得伪造 GPU completion、请求“已完成 token”绕过检查，或把记录清零宣称健康退休通过。

**把关者在施工前补齐的决定。** 各 owner 的正常/失效终止入口、错误保留与 fatal 政策、未完成工作如何终止、后端原生对象如何释放、实际测试接线和需要的 GPU 门禁。调查者先提交一份紧凑调用顺序及缺口，写回本节；不为每个 owner 新建文档。若现有层间合同不足，由把关者统一补齐，不让各执行者私加状态或相互调用私有成员。

**M2b/M2c 闭合合同（2026-09-16 裁定，负责判断者）。**

- **M2b 终态**：在既有退出链路上补一个可核对的终态，不为析构新增隐式工作。`Application` 析构在 `Path().Shutdown` 完成、`WaitIdle` 已按现政策尝试之后、`gpuRuntime.reset()` 之前调用一次最终 `CollectRetired()`，并记录一份终态 `LedgerSnapshot`（allocations live/retiring、staging/upload/readback/descriptor 计数）与主呈现退休结果；浮动呈现退休结果由 UI 浮动视口 owner 在自身关闭时记录（成功/放弃）。不要求全为零，要求每一项差异可解释。runtime retiring 为零不当作全资源结束证明；`WaitIdle` 不进入 `~Runtime`。仅当回归证明有遗漏才补清理。
- **M2c 原则**：设备失效后 completion 不可得也不需要伪造。owner 一律走「放弃」语义：不请求 completed token、不在 lost 设备上调用 `Destroy*`、不清零冒充已退休；只丢弃本代记录并保留 DeviceLost 事实（一次明确日志/诊断，含 owner 与记录数）。失效事实源统一为 `rhi::Device::IsDeviceLost()`；不接线 `DeviceLostObserverRegistry`（保持零生产订阅者），不新增 observer 架构。
- **M2c 路径级**：editor/PM `Shutdown` 与 scene adapter `Shutdown` 在 `IsDeviceLost()` 时：若 lifecycle 尚未进入 DeviceLost，先经现有 `NotifyDeviceLost` 使其进入该态，再调 `lifecycle->AbandonDeviceLostFrames()`（该方法仅在 DeviceLost 态合法；现有语义：Destroyed、清 slot、不发 retired/canceled），跳过 `DrainUiFramesForTransition` 的等待与 Idle 要求（CPU 侧 UI discard 与 owner 关闭保留），不再以 drain 失败 terminate。**不放宽 drain 的 Idle 公共合同**（健康路径的 Idle 保证与 Fatal 政策不变），(a) Abandon 为选定语义，(b) 放宽 Idle 不采纳。
- **M2c owner 级**：销毁辅助（residency `RetireOrFatal`、`MaterialBindings`、`PostChain`/tonemap、`FrameTargetManager`、UI 浮动视口 owner）在 lost 时进入同一 abandon 分支：不 Fatal、不发 token、不调 lost 设备的销毁。residency 以现有 `InvalidateForDeviceLost()` 作为生产入口（由 lost 关闭路径调用）；其余 owner 在各自 `Retire*OrFatal` 内先查 `device.IsDeviceLost()` 走同一语义。Transient pool 在 lost 时跳过 `WaitIdle` 与 completed token，走既有失败回退（unsubscribe + reset，不 Destroy、不 abort）。**边界**：禁止的是等待/伪造完成证明与 Fatal，不是一切 `Destroy*`；对 lost 设备调用无记账的即时句柄销毁（pass 的 pipeline/layout/shader、UI 后端的 font atlas/texture assets/registry/renderer 等）合法且不依赖完成证明，这些 owner 不强制加 lost 门控；持有 retirement/完成证明记账的 owner 才必须走 abandon 分支。
- **Application 与错误政策**：lost 时走同一 lost 关闭路径；`WaitIdle` 保持只记日志；最终 collect 在 lost 下不强推（进度不可推进），记录 abandoned 计数；不引入设备恢复。lost 关闭路径保留一个明确的 DeviceLost 结果/日志（不是成功，也不是 Fatal）；健康路径失败政策不变。C17 的 terminate 由本路径消除，而非改 drain。
- **验证与门禁**：Mock/后端可控 DeviceLost 覆盖路径与各 owner（不 Fatal、不发出 token、不调用 lost 设备 Destroy、lifecycle 进入 Destroyed）。健康退出 GPU 门沿用现有 editor GPU 冒烟与波次 A 整链用例；lost 的真实后端注入接缝当前不存在，登记为阻塞项（未具备前明确写“阻塞认证”，不伪造）。

**2026-09-16 审查修正（F1/F4，不改 Abandon 选定语义，不重写上方历史条款）。** residency 打开上传事务的失败回滚（Submit / Abort / 析构与各 `Destroy*Record`）在销毁已登记资源前必须按 `Device::IsDeviceLost()` 进入既有 abandon；不能只靠 Shutdown 的 `InvalidateForDeviceLost`。普通失败仍走完成证明退休，不伪造 completed token。Application 析构仅在后端尚未报告 lost 时 `WaitIdle`，随后重读；`FrameLifecycleState::DeviceLost` 只结束 CPU 帧跟踪，不替代后端查询，健康终态仍收集。

**本子项的停止边界。** 上述跨 owner 合同未定时只完成调查，不执行“一次 Collect”或“一次通知”补丁。其余已定批次继续。无需询问用户析构函数怎么写；只有引入恢复功能、改变保存/退出交互或产品预算等才需用户决定。

### 4.4 M3：最小 owner 计数与日常采样

**范围。** 现有 allocator、CommandStack、ResourceRegistry/residency 的必要只读计数，Application/Editor 所有者的采样接线；外部进程脚本放 `tools/memory/`，测试放 `tools/tests/`。首批不新增平台公共 API；后端预算 provider 未接通时标 unavailable，不伪填零。

**口径固定。**

- allocator：复用 current/peak/live count，明确只覆盖该 allocator；完整 ReportLeaks 仅按需。
- CommandStack：普通历史条目、undo/redo 数及正在进行的 merge 中暂存 redo 条目分别计数；初批不新增 ICommand 深层字节接口。子树实体/组件数量只作为已覆盖类型的补充，不能叫精确堆字节；未知字节标 unavailable。
- ResourceRegistry：loaded count、slot count 可复用；对相关 Load/Unload 场景还须检查所持引用是否配对。一个 loaded count 不代替 refcount 或字节统计。
- GPU：采用 M1 的分项读数；待退休进度按实际 queue/时间线解释，不能把不同队列 token 整数直接比较“最旧”。必要进度从现有 device 接口读取，不制造完成信号。
- 进程：外部读取 private bytes、working set、句柄/线程数及时间/PID；不支持/读取失败显式标注。监控进程自身与 Editor 分开。

**接线固定。** 在 owner 合法线程和生存期内取值，再将数值副本交给输出；不保存被观测对象强引用，不从后台线程遍历业务 vector。每秒一次只是低成本计数的初始采样频率；完整 ledger/堆报告在场景边界或按需读取。退出、暂停/无新帧和读取失败都要有明确样本状态；没有采到不能生成假零值。

**有界输出。** 开发配置具备可关闭的轻量模式；发行配置不自动打开。2026-09-20 已在现有 Sampler 内改为单写出线程：Submit 只复制、盖时间戳并入队，不等待写盘。队列最多 600 条紧凑样本（包括写出中的批次），落盘最多保留两个各 8 MiB 的轮转文件；析构排空并 join 后写场景摘要。若现有日志出口能提供同等上限则复用，不再造一套日志服务。队列满或写盘失败可丢采样并报告缺样计数，不能阻塞渲染或递归打印每次失败。

**验证。** 采样启停、owner 销毁、错误退出、写盘失败、缓冲/磁盘上限；相同场景比较开关前后采样耗时、锁等待、附加分配和输出体积。发现采样扰动先改采样成本，不把扰动归因给引擎。完成后将真实命令和判读写入 memory-checks.md，并引用维护规则，不把批次进度复制成第二份规则。

### 4.5 M4 / M5 / M6：测量、归因与持续回归

M4 按 §6/§7 运行。每项保留对照版本和失败事实；修复后复用同场景，不能重录初始结果掩盖差异。

M5 按 §2.2 的 owner 和产品入口逐项归因，结果为“确认缺陷”“按现有策略保留”“待产品策略决定”“证据/工具不足”。确认缺陷先形成可复现回归，由把关者限定修复范围；不得把未经确认的缓存保留改成自动 Unload/LRU。ResourceLoadQueue 等没有产品接线的设施单列，不为本轮测量建立产品依赖。

M6 将稳定回归接入现有目标和 CI 变更分类：引用平衡、资源存活、失败清理、UAF 等按实际问题选择证据。核对 ASan unit 的实际目标覆盖、平台条件和分类触发；真实窗口/GPU 与 Windows 原生缺口独立列出。没有 Windows preset 不代表不能提出定向 sanitizer 配置，但新增配置须由把关者先定成本和接线。进程曲线校准前只报告，不新增任意 MB 阈值，也不创建周期自动化。

## 5. 验证范围与成本

下表 target 名已经从当前 CMake 接线读取，**本轮没有执行 CTest discovery**；开工仍须在 canonical tree 按模块 `-N` 核对每个选中前缀非零。只选本批涉及的行，不把表当“每批全跑”。

| 改动 | 已有目标 / CTest 模块目录（相对 build/debug-msvc-ninja/tests/unit） |
|---|---|
| M1 GPU runtime | `duct_test_gpu_runtime` / `rendering` |
| M1 residency 只读口径（若实施） | `duct_test_render_residency_unit` / `rendering` |
| M2a Editor 失败路径 | `duct_test_editor_startup_session` / `editor_app`，需按 §4.2 实际增加覆盖；`duct_editor_app` 库随消费者构建 |
| M2 涉及 pipeline/runtime/pool | `duct_test_forward_pipeline`、`duct_test_render_runtime`、`duct_test_frame_graph_physicalize`、`duct_test_render_core` / `rendering`，按修改选择 |
| M2 产品帧、postprocess | `duct_test_application_render_path` / `application`；`duct_test_postprocess` / `rendering`，按修改选择 |
| M3 命令栈 / 资源 | `duct_test_editor_command_stack` / `editor_framework`；`duct_test_resource_registry` / `resource` |
| 场景/删除命令场景 | `duct_test_editor_scene_document_controller` / `editor_app`；`duct_test_delete_entity_command` / `editor_documents` |
| M5 ResourceLoadQueue（若批准实施） | `duct_test_resource_load_queue` / `resource`，不能冒称产品覆盖 |
| 采样和比较脚本 | `tools/tests/` 中实际新建或复用的脚本用例；不触发引擎全量构建 |

执行方式沿维护规则 §2：具名目标一次 Ninja dry-run，再在批末集中增量构建、集中定向回归。为复现旧错误允许一次最小 red 检查；不在每个源文件、每个指标后重编。长命令使用 watchdog，不并发操作同一构建树，不清 cache。预计任务量明显超出选中模块时先定位扇出/重配置原因，不扩大成全仓。

```powershell
# <目标列表> 用上表实际选中的目标替换，不包含未改模块。
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target <目标列表>
# 每个目标单独核对发现数，不能由一个大 regex 掩盖零匹配。
ctest --test-dir build/debug-msvc-ninja/tests/unit/rendering -N -R '^duct_test_gpu_runtime(::|$)'
ctest --test-dir build/debug-msvc-ninja/tests/unit/rendering -R '^duct_test_gpu_runtime(::|$)' --output-on-failure --no-tests=error
```

仅诊断字段、CPU 记录复用不自动触发全套 GPU gate。若实际修改上传、RHI 同步、设备失效或原生销毁合同，按对应模块要求执行两后端相关用例及已要求的严格闸；复用 `tools/ci/rendering_gpu_gate_manifest.json`，新行为必须有实际用例覆盖，不能用旧 case 总数代替。M2b/c 的具体后端矩阵在其合同补齐时锁定。真实 Editor 采样前仅增量重链实际需要的 Editor，不能用旧 exe 测新修复。

预算按“必要轮次和场景”约束：每个合并施工组一次具名构建与定向回归，失败只补受影响项；真实 Editor 首轮先做三组各 20 次等价缩放与有界空闲采样，有信号再扩大。不要先运行整夜、全量 CTest、双编译器 WSL 或长堆栈采集。正式平台门禁若未运行，记录未完成，不以节省时间为由改成通过。

文档仅检查内容、路径、引用及 diff；架构可见 target、front-matter、依赖/标准变更才按根 AGENTS 触发 archmap。给已有 target 增加真实测试源不等于新建架构模块。

## 6. 场景与判定

每条场景固定项目/资源、视口与后端，预热后在同一实例执行多个等长循环，回到等价结束状态再比较。保留运行轨迹、pending 和完成进度；等待有超时，不能通过额外 WaitIdle 或手动全清掩盖产品漏服务。专门的健康退出按已定义关闭合同等待。

| 场景 | 必查内容 | 不得误判 |
|---|---|---|
| 连续帧、暂停/最小化/无新工作 | 实际帧/事件等待入口是否仍服务完成退休，pending 是否推进 | 没有进入帧函数不能说“每帧已有 Collect，所以覆盖” |
| staging 固定并发量反复上传 | total/capacity、in-flight bytes、旧 ticket 拒绝、完成后复用 | in-flight bytes 归零不证明历史记录被回收 |
| 固定资源 A/B 与持续新增资源 | refcount、loaded count、residency 大小、策略与释放边界 | 两种工作负载不共用“内存应相等”判据 |
| 同控制器切换空/固定实体场景，加载失败 | 旧场景保留、失败候选清理、文档/资源引用与任务结束 | 换一个新进程不能代替同一会话循环 |
| 缩放恢复原尺寸、浮动窗口开关 | 主/浮动 presentation 退休、原生句柄、slot/tombstone | 峰值容量保留不自动是泄漏，重复同峰值仍增长需归因 |
| 固定命令 undo/redo、删除快照、新命令 | 历史/redo/merge 暂存规模及实际资源释放 | 单纯 undo/redo 不增加新历史；持续新编辑可按现有策略增长 |
| 固定日志类别与持续新类别/错误 | 条目、类别、容量及清理/去重边界 | 不偷偷砍历史或动态类别来通过 |
| 健康有序退出 | 全部使用者结束后的各域状态、完成进度、正常窗口关闭 | 在 owner 结束前要求全部为零会错杀合法存活资源 |
| device lost 终止 | 新提交停止、CPU 回调解除、底层终止释放与错误保留 | 不要求伪造健康 completion 或用清零冒充回收 |
| lifecycle 绑定后启动失败 | 真实 Create 失败和析构顺序、注销、原错误 | 模仿成员顺序的测试不等于真实 Create 路径覆盖 |

首轮只运行已经具备可重复入口的代表性场景，其余逐项列缺口。资产浏览扫描/取消等只覆盖产品已有路径；不为场景搭建尚未实现的功能。使用可丢弃且能正常关闭的项目，未保存对话框需要按既有交互处理；强杀只记中断，不能证明有序退出。

## 7. 版本、数据和工具证据

- 区分三种记录：现状测量（允许存在已知缺陷）、修复前后对照、验收基线（仅对已通过的场景/约束负责）。不写“全仓绝对无泄漏”。
- 固定受测源码、构建配置与实际二进制。干净提交优先；未提交源码可以用明确基点加保存的相关 patch/必要文件 hash 对应，测试期间相关源码变化则分开记录。不要每次打包全仓。
- 记录实际 exe/PDB 或所需产物、build 目录、工具链、后端/驱动、资源集、尺寸、采样模式和命令结果。只有 HEAD 不证明 exe 最新；无关文档修改不使源码证据失效。无法对应的结果可留调查线索，不作为正式对照。
- 比较同监控模式的数据；UST/ASan 开关不同的绝对数值不直接比较。进程字节变化先归因，缺字段、缺样、超时和不支持记 unavailable/未完成，不填零。
- Windows 进程/堆差分、支持环境的 ASan/LSan、GPU/原生验证层各有覆盖。实施前核对本机工具、选项和测试入口；本计划没有证明任一专项工具已运行。
- 深度工具限定专用测试进程和可丢弃项目，保留匹配符号。需变更 UST/gflags 时记录并恢复该专用进程的原配置；不得改用户正在运行的 Editor 或清零全局设置。
- 固定输入下的持续增长、应释放对象残留与退出前后配对分别判断。抖动/吞吐属于性能，缓存保留属于策略，悬空访问属于内存安全，证据不能互相代替。
- suppression 要有实际分配栈/对象来源和配对分析，记录范围与复核条件；初稿静态对象列表不能作为预先白名单。
- 精简可复现数据与结论进入 `docs/reference/memory/`；完整日志、采样序列和堆快照留忽略目录。不可比较/失败的历史不改写成一直成功，不自动提高阈值。

## 8. 落位与需保留的决定

代码、测试、工具按[维护规则 §5](../engineering/code-maintenance.md#5-内容归属与增量整理)分类。跨模块共用夹具沿已有 `tests/shared/`，渲染夹具优先 `tests/shared/rendering/`；现有 `tests/support/ui_layout_scale_test_support.h` 保持使用，不作为本批搬迁目标。只用一次的夹具留在本模块。

总计划不再维护本专题的风险副本；memory-checks.md 只写已验证操作和判读并引用规则；不额外产生同内容的交接表、风险表和三份汇总。执行者更新本文 §9 的状态和必要证据入口，完整日志不贴进计划或聊天。

用户仍保留：撤销历史预算、缓存淘汰/自动卸载、日志类别保留、设备恢复功能、支持平台和可见 UI 改动。首批不改这些。诊断字段、私有回收结构、成员声明顺序等在固定合同内由执行者决定；M2b/c 的跨 owner 新合同由把关者补齐，不把架构缺口伪装成执行细节。

## 9. 状态与本次修订

| 项目 | 状态 |
|---|---|
| 初稿及关键断言复核 | 已完成本文列明的静态核对；不是完整全仓动态审计，§2.2 明示剩余范围 |
| M0 文档修订 | 已完成：内容、已有路径/链接、CMake 目标接线与差异检查；未执行构建、测试或采样，不代表实现授权 |
| M1 GPU 读数与 staging 修复 | 已实现、已提交（`bcc6380f`）、待用户验收：`LedgerSnapshot` 增加 allocation live/retiring 与 staging 记录数/容器容量分项；staging 记录在同步完成或 retired GPU progress 证明后于完成/失败边界回收（证明后 erase，无 inactive 中间态）。回归红→绿证据（修复前 5 项失败：16 轮×4 并发后记录数 64、容器容量 94；修复后 36/36 通过）见 `build/verification/m1-staging-release/`。JobSystem slots/freeSlots 只读计数见 R15.3（`737c7318`） |
| M2a 启动失败清理 | 成员序修复已完成并提交（R06.2，`8164e8f9`）；两条 bind 后失败路径已在 GPU 演练（A1：坏 defaultScene / 缺 engine 资源，走默认析构且 validation clean）；Application 侧丢弃窗口与 ASan 未覆盖 |
| M2b / M2c | 合同已补并实施（2026-09-16，§4.3）；已提交并验收（`af4c58e2`）；F1/F4 审查修正已进入 `20d20642`；后端级受控失效与 D3D12 原生移除已补证；Vulkan 原生 fault 仍缺（翻新计划 B6） |
| M3 计数与采样 | 已实现并提交：采样接线与 count 读数 `45c02807`/`148f67e9`（R15.2），有界诊断/失败槽/Job slots `737c7318`/`03ddd701`（R15.3），撤销预算与淘汰计数 `d73fe125`/`c37698b5`（R15.4a），预算查询与淘汰采样 `5f634e73`/`f2370a68`（R15.4b）；GPU 淘汰门并入 B9 统一收尾 |
| M4 测量与基线 | 已运行：R08.4 首扫 Windows ASan 199/199 无地址错误、WSL ASan+UBSan+LSan 第一方无泄漏（证据 `build/wsl-verification/`）；R15.2 工作区测量与 R15.3/R15.4a 定向回归已记录；本轮 GPU 证据见翻新计划 B6/B9；Vulkan 原生 fault 及人工签收仍缺 |
| M5 其他风险归因 | §2.2 范围待完成 |
| M6 持续防护 | 部分接入：R15.3 有界诊断、job-slot 回归与 WSL LSan 门（`f8722a3c`/`44002d3e`）已提交；持续 CI 分类与周期回归仍待后续。R08.4 WSL 扫暴露：skip 正则掩盖 27 例泄漏、unit 失败中止 integration、`.cmd` stub 在 Linux 不可执行；第三方泄漏已裁定走 headless 驱动、不加 suppression |

初稿的关闭绝对断言、统一 P0、ASan 全排除、全局诊断零调用、CPU 两大来源排名、静态 suppression 和提交前禁测已撤销；staging 与启动失败事实保留。M1 合并必要观测与 staging 修复，避免原方案把同一问题拆成多轮构建。未实施结果不填入已完成栏。

每次交付只报告：本批真实 diff、关键回归与版本/产物对应、未覆盖项、下一步及一行摩擦/缺口。真实 device-lost 注入、M5 归因与 M6 持续接线没有闭合前，不标整个内存专题“可直接一口气施工完成”。
