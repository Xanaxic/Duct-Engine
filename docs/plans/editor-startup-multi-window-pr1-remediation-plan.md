# Editor Startup 与 Multi-Window PR #1 修复台账

> 审核时间：2026-07-23
> 项目：Duct Engine
> 审核范围：`main@b2c430e0` → `codex/worktree@6232a303`，原始 `REQUEST CHANGES`
> 核实依据：原始审查记录、当前仓库代码、测试、CI manifest 与验收材料
> 文档性质：活跃 remediation 台账；完成或废弃后移入 `docs/archive/`
> 当前阶段：#1--#6、#8--#12 已完成；仅余 #7 的新鲜 GitHub strict GPU 成功证据

## 使用规则

本文件是 PR #1 后续修复的跨机器交接入口。家中和公司电脑都应从远程
`codex/worktree` 拉取最新版本，以本文件记录的状态继续，不依赖聊天历史。

每次只处理一个问题，并按以下顺序更新：

1. 开始前把该项状态改为 `修复中`，确认基线代码仍与证据一致。
2. 先写清真实入口、状态机、owner、不变量、失败行为和验证门，再修改代码。
3. 修复后填写“修复提交”和“验证记录”，状态改为 `已修复待验证`。
4. 定向测试、相关集成测试和必要的全量验证均通过后，改为 `已验证`。
5. 如果决定不修代码而收缩 PR 声明，记录批准人、收缩内容和 PR 文案变更。
6. 不得在修复某一项时顺手修改相邻问题；相邻发现新增独立编号。

状态只允许：

- `待修复`
- `修复中`
- `已修复待验证`
- `已验证`
- `范围收缩`
- `不采纳`

## 审核结论

- **原始结论**：不通过；PR 保持 `REQUEST CHANGES`。
- **当前分支状态**：#1--#6、#8--#12 已实现修复；#9 通过范围收缩关闭，#10 通过证据分层关闭。
  #7 已补齐 manifest 与防漂移测试，但新鲜 GitHub strict GPU run 尚未执行，因此当前仍不能
  改为通过。
- **汇总**：P0: 3，P1: 7，P2: 2，P3: 0，待证据补充: 0。
- **核实裁决**：
  - 明确属实：#1、#2、#3、#5、#6、#7、#8、#9、#11。
  - 部分属实、原审查表述需收窄：#4、#10。
  - 结构风险属实且已完成 owner 物理拆分：#12。
- **建议修复顺序**：#1 → #2 → #3 → #4 → #5 → #8 → #9 → #6 → #7 → #10 →
  #11 → #12。

## 总览

| ID | 问题 | 级别 | 核实结果 | 当前状态 | 合并前要求 |
|---|---|---:|---|---|---|
| 1 | `BeginRetirement()` 部分成功却返回失败 | P0 | 明确属实 | 已修复 | 提交 `bfc38d9c` |
| 2 | auxiliary callback 错误政策不统一 | P0 | 明确属实 | 已修复 | 提交 `bfc38d9c` |
| 3 | Vulkan `SurfaceLost` 无 owner 策略 | P0 | 明确属实 | 已修复 | 提交 `bfc38d9c` |
| 4 | 正常运行 retirement safe point 缺失 | P1 | 部分属实 | 已修复 | 提交 `a95d55f6` |
| 5 | Splash user-close 语义冲突 | P1 | 明确属实 | 已修复 | 提交 `98fdea51`；S1-11 人工通过 |
| 6 | resize/recreate 使用 device-wide idle | P1 | 明确属实 | 已修复 | 提交 `c98adb76`；自动与双 backend 人工验证通过 |
| 7 | strict GPU gate 漏掉核心测试 | P1 | 明确属实 | 已修复待验证 | 新鲜 GitHub strict GPU run 待执行 |
| 8 | Hidden/Minimized auxiliary 仍参与 present | P1 | 明确属实 | 已修复 | 提交 `a95d55f6` |
| 9 | Editor 不支持 aux-only active batch | P1 | 明确属实 | 已修复（范围收缩） | 本批只声明 foundation/lab；Editor 产品路径明确延期 |
| 10 | 验收证据与当前 head/产品层级未完全对齐 | P1 | 部分属实 | 已修复 | runbook 已按 H0--H3 分层并锚定当前审查基线 |
| 11 | recovered startup diagnostics 只写不读 | P2 | 明确属实 | 已修复 | 提交 `5b0845e4`；针对性自动验证通过 |
| 12 | 三个 presentation/viewport god-file | P2 | 风险属实 | 已修复 | P12-A--P12-E owner 拆分与 closure 验证完成 |

## 本轮 P0 执行与验证记录

- 执行日期：2026-07-23
- 执行基线：`codex/worktree@6232a303`
- 修复提交：`bfc38d9c fix(editor): harden auxiliary viewport failures`
- 已完成：
  - #1：拆分 retirement lifecycle transition 与 native hide diagnostic，消除不可逆迁移后的
    错误重试。
  - #2：统一 owned auxiliary Window operation failure 的 owner-aware local-close 策略；
    identity/cleanup invariant failure 仍保持 sticky fatal。
  - #3：为 auxiliary acquire/present `SurfaceLost` 增加 typed fault、单 viewport close 和正式
    retirement 路径；`OutOfDate`/`Occluded` 等瞬态状态保持非终止语义。
- 构建：
  - `duct_test_sdl3_event_converter` target：成功。
  - `duct_test_imgui_viewport_backend` target：成功。
  - 全量 `debug-msvc-vcpkg-ninja`：**Not complete**。第一次在大型并行链接期间被
    watchdog 的 90 秒 idle timeout 终止；第二次提高到 300 秒后，外层工具达到 10 分钟
    上限并留下孤儿构建进程，人工终止该明确进程树。终止前推进到 127/159 个剩余链接
    action，没有编译诊断；不得记为全量构建通过。
- 测试：
  - SDL3 Platform suite：114/114 passed。
  - Platform public-contract suite：15/15 passed。
  - ImGui viewport suite：24/24 passed。
  - RHI presentation/retirement、Vulkan swapchain status、Application render-path suite：
    87/87 passed。
  - ImGui suite 首轮中既有 physical pointer snapshot 测试出现一次 1 px 采样偏差；
    单独复跑通过，随后整组 24/24 通过，未修改该无关测试。
- 静态检查：
  - `python tools/check_include_boundaries.py`：通过。
  - `git diff --check`：通过。

## 审核主题与场景

- **窗口与 presentation 生命周期**：覆盖 Window registry、ImGui auxiliary owner、RHI target
  retirement 和 Application safe point，防止资源进入无法完成的中间态。
- **故障隔离**：覆盖普通 OS callback、acquire/present、`SurfaceLost` 和 primary/auxiliary
  差异，确保辅助窗口错误不会误杀主 Editor。
- **产品语义**：覆盖 Splash user-close、Editor multi-viewport 开关和 aux-only rendering，防止
  UI、状态机、测试和 PR 声明互相冲突。
- **性能与长期所有权**：覆盖 resize/recreate 同步、target-local retirement 和过度膨胀的实现文件。
- **证据与门禁**：覆盖 strict GPU manifest、当前 head 验收、环境缺口和 recovered diagnostics
  可观察性。

## 问题列表

### 1. `BeginRetirement()` 存在“已进入 Retiring，但 API 返回 Err”的部分成功状态

- **严重级别**：P0
- **核实结果**：明确属实
- **当前状态**：已修复，已验证
- **位置**：
  - 审查记录：原始审查“阻断级问题 #1”
  - 代码：`engine/platform/sdl3/window_sdl3.cpp:758-790`
  - 调用方：`engine/ui/imgui_backend/imgui_viewport_backend.cpp:358-393`
  - 重试路径：`engine/ui/imgui_backend/imgui_viewport_backend.cpp:1652-1665`
- **证据**：
  - `Window::BeginRetirement()` 先调用 registry `BeginRetirement()`，随后才调用
    `SDL_HideWindow()`；hide 失败时返回 `Err`，registry 状态不会回滚。
  - `DestroyPlatformWindow()` 仅在返回 `Ok` 时设置 `retirementBegan = true`。
  - `ServiceRetirements()` 对 `retirementBegan == false` 的记录再次调用
    `Window::BeginRetirement()`；已经 Retiring 的窗口不再满足 Live precondition。
  - 当前测试覆盖 registry 正常迁移和重复调用拒绝，但没有覆盖
    “registry 成功 + `SDL_HideWindow` 失败”的组合。
- **影响**：单次 hide failure 可把 auxiliary window 锁在无法推进的 retirement queue 中，并让
  sticky fatal、target ticket、Window lease 和 retirement budget 无法恢复。
- **建议（最小修正）**：
  - 不得只在调用方吞掉错误或把 `retirementBegan` 强制设为 true。
  - 重做 API，使不可逆 registry transition 与 hide diagnostic 可分别观察；调用方以 registry
    lifecycle state 为事实源。
  - 增加可注入的 hide-failure 回归测试，证明 transition 不重试、target 继续释放、Window lease
    最终销毁且 budget 恢复。
- **修复收益**：消除生命周期部分成功歧义，恢复 exactly-once retirement，并使首个 native
  failure 保持可诊断。
- **关联原则**：合同优先、显式生命周期、无不可恢复中间态
- **真实入口与不变量**：
  - 入口：ImGui `Platform_DestroyWindow` → Duct Window retirement → RHI target retirement。
  - owner：Platform registry 拥有 Window lifecycle；ImGui viewport owner 编排 target/window
    释放。
  - 不变量：registry transition 最多一次；返回结果不得让调用方猜测 transition 是否发生。
- **修复提交**：`bfc38d9c`
- **验证记录**：
  - `duct_test_sdl3_event_converter::SdlWindowRetirement.*`：2/2 passed。
  - SDL3 Platform suite：114/114 passed；Platform public-contract suite：15/15 passed。
  - `duct_test_imgui_viewport_backend::*`：20/20 passed。
  - `duct_test_sdl3_event_converter` 与 `duct_test_imgui_viewport_backend` target 构建成功。
- **处理历史**：
  - 2026-07-23：在 `6232a303` 核实属实，未修改代码。
  - 2026-07-23：确定 typed retirement report 方案并开始实现；外层结果只表达 lifecycle
    transition，native hide failure 作为 transition 后 diagnostic。
  - 2026-07-23：实现完成并通过定向验证，提交为 `bfc38d9c`。

### 2. auxiliary callback 与 presentation fault 使用两套错误政策

- **严重级别**：P0
- **核实结果**：明确属实
- **当前状态**：已修复，已验证
- **位置**：
  - 代码：`engine/ui/imgui_backend/imgui_viewport_backend.cpp:162-190`
  - callback 注册与错误传播：`engine/ui/imgui_backend/imgui_viewport_backend.cpp:659-901`
  - target-local fault：`engine/ui/imgui_backend/imgui_viewport_backend.cpp:1548-1599`
  - Application 后帧传播：`engine/application/render_frame_transaction.cpp:792-820`
- **证据**：
  - `LatchCallbackFailure()` 将任意 `Result<void>::Err` 送入 sticky `fatalError`。
  - position、size、focus、minimized、title、opacity 和 native property callback 广泛使用
    `LatchFatal()`/`LatchCallbackFailure()`。
  - acquire/present 的部分失败则进入有界 `SupplementalPresentationFault` 队列并设置
    `PlatformRequestClose`，只关闭对应 viewport。
  - first-show `Window::Show()` 失败直接从 `ProcessFrameReport()` 返回 Err；Application 将
    supplemental report failure 合并为 frame failure。
- **影响**：等价的辅助窗口 OS 故障会因 callback 不同而得到“关闭单窗”或“整个 Editor
  失败”的不一致结果，破坏 fault isolation。
- **建议（最小修正）**：
  - 集中定义 `SupplementalFaultDisposition` 或等价分类服务。
  - 普通 target-local OS failure：有界诊断 + 请求关闭 viewport + 主窗口继续。
  - 只有 identity/owner corruption、无法 exactly-once terminalize、无法安全回收等不变量破坏
    才允许 sticky fatal。
  - 为 position、size、first-show 和 native-property failure 增加产品级 fault-injection 测试。
- **修复收益**：辅助窗口故障行为可预测，主 Editor 不再被普通 OS callback 误杀。
- **关联原则**：故障域隔离、统一错误政策、以 owner 不变量决定 fatal
- **修复提交**：`bfc38d9c`
- **验证记录**：
  - `duct_test_imgui_viewport_backend::*`：22/22 passed。
  - 新增 platform Window operation 与 first-show fault-injection 回归测试均通过。
  - `duct_test_imgui_viewport_backend` target 构建成功。
- **处理历史**：
  - 2026-07-23：在 `6232a303` 核实属实，未修改代码。
  - 2026-07-23：确定 owner-aware fault disposition；普通 owned auxiliary Window
    operation failure 关闭单窗，identity/cleanup invariant failure 保持 sticky fatal。
  - 2026-07-23：实现完成并通过定向验证，提交为 `bfc38d9c`。

### 3. Vulkan `SurfaceLost` 已分类，但上层没有恢复、退休或终止策略

- **严重级别**：P0
- **核实结果**：明确属实
- **当前状态**：已修复，已验证
- **位置**：
  - backend acquire：`engine/rendering/vulkan/vk_device.cpp:1642-1653`
  - backend present：`engine/rendering/vulkan/vk_device.cpp:851-862`
  - public reason：`engine/rendering/rhi/rhi_presentation.h:95,170`
  - supplemental owner：`engine/ui/imgui_backend/imgui_viewport_backend.cpp:1540-1601`
- **证据**：
  - acquire 将 surface loss 转换为
    `PresentationUnavailableReason::SurfaceLost`。
  - present 将 surface loss 转换为 `NotPresentedReason::SurfaceLost`。
  - supplemental owner 对 unavailable 仅验证 target identity；对
    `NotPresentedTarget` 没有分支处理。
  - 当前只有 Vulkan status classifier 单元测试；没有 ImGui/Application owner 对 acquire/present
    `SurfaceLost` 的状态转换测试。
- **影响**：primary 可能反复进入 unavailable，auxiliary 可能无限请求同一失效 surface，并持续
  占用 target/window/retirement budget。
- **建议（最小修正）**：
  - 先由产品/平台 contract 明确 surface 是否可原位重建。
  - primary：显式 `RebindingSurface`，或立即返回 typed fatal；禁止无限等待。
  - auxiliary：target-local close → release target → Window retirement，主 Editor 继续。
  - 分别覆盖 acquire 和 present 两个 fault-injection 路径。
- **修复收益**：Surface loss 成为有限、可观察、可终结的状态转换。
- **关联原则**：状态机闭合、失败必须有 owner、禁止无限重试
- **修复提交**：`bfc38d9c`
- **验证记录**：
  - `duct_test_imgui_viewport_backend::*` 最终复跑：24/24 passed。
  - 新增 acquire/present `SurfaceLost` 与 transient `OutOfDate/Occluded` 回归覆盖。
  - 首轮整组测试中既有 physical pointer snapshot 测试出现一次 1 px 采样偏差；该测试
    单独复跑通过，随后整组 24/24 通过，未修改该无关测试。
  - `duct_test_imgui_viewport_backend` target 构建成功。
- **处理历史**：
  - 2026-07-23：在 `6232a303` 核实属实，未修改代码。
  - 2026-07-23：确定 supplemental `SurfaceLost` 为 target-local terminal fact；
    acquire/present 分别进入 typed fault，随后关闭 viewport 并走正式 retirement。
  - 2026-07-23：实现完成并通过定向及整组验证，提交为 `bfc38d9c`。

### 4. 普通运行期缺少正式的 presentation retirement drain safe point

- **严重级别**：P1
- **核实结果**：部分属实；“safe point 只存在于 lab”字面上不准确
- **当前状态**：已修复
- **位置**：
  - 常规帧：`engine/application/render_frame_transaction.cpp:352-360,417-423,801-807,873-879`
  - Application shutdown：
    `engine/application/application.cpp:834-872`
  - lab safe point：
    `labs/multi_window_lab/multi_window_lab_render_path.cpp:528-550,974-988`
  - ImGui retirement：
    `engine/ui/imgui_backend/imgui_viewport_backend.cpp:1652-1703`
- **证据**：
  - 常规帧只调用 `PollOnly`，并明确把 `presentQueueDrainRequired` 当作诊断而非阻塞许可。
  - `multi_window_lab` 在 frame/batch 外显式调用 `AllowPresentQueueDrain`。
  - 原审查遗漏了 Application 析构路径：shutdown 在 `WaitIdle()`、render path shutdown 和 primary
    release 后也调用 `AllowPresentQueueDrain`。
  - 缺失的是“产品正常运行期间关闭 auxiliary target”的正式 Application/RenderPath safe point，
    不是整个产品完全没有 drain。
- **影响**：当 Editor 将 multi-viewport 启用后，D3D12 已 Present 的 auxiliary target 可能只能等到
  shutdown 才获得 shared queue drain，正常关闭路径无法及时释放 Window lease 和 ticket。
- **建议（最小修正）**：
  - 把 runtime retirement safe point 提升为 Application/RenderPath 正式阶段，并冻结调用条件：
    无 active batch、无 active lifecycle token、command recording 已结束。
  - 或实现 target-local 可轮询 WSI completion，消除正常运行期 shared drain 需求。
  - 不复制 lab 特殊调用到 Editor；lab 应消费同一正式 contract。
- **修复收益**：产品、lab 和 integration test 使用同一生命周期入口，auxiliary target 可在运行期
  确定退休。
- **关联原则**：Application 统一 owner、labs 只消费生产 contract
- **修复提交**：`a95d55f6`
- **验证记录**：
  - `duct_test_application_render_path::*`：39/39 passed。
  - `duct_test_render_path_factory::*` + `duct_test_event_routing::*`：34/34 passed。
  - `duct_test_application_render_path`、`duct_test_render_path_factory`、
    `duct_test_event_routing`、`multi_window_lab` targets 构建成功。
- **处理历史**：
  - 2026-07-23：确认 runtime safe point 缺口；同时纠正“Application 完全没有 drain”的过度表述。
  - 2026-07-23：Application 在 render transaction 成功返回终态后正式调用 supplemental
    retirement safe point；lab 删除 `Tick()` 私有入口并消费同一 contract，定向验证通过。

### 5. Splash 的非交互产品定义与 user-close/headless 实现冲突

- **严重级别**：P1
- **核实结果**：明确属实；产品裁决已完成
- **当前状态**：已修复，S1-11 人工验收通过
- **位置**：
  - window style：
    `engine/platform/startup_presentation/win32/startup_window_thread_win32.cpp:379-382`
  - reveal：`engine/platform/startup_presentation/win32/startup_window_thread_win32.cpp:545-561`
  - hit-test/close：
    `engine/platform/startup_presentation/win32/startup_window_thread_win32.cpp:194-300`
  - Editor observer：`editor-app/app/startup/editor_startup_session.cpp:310-320`
  - 产品语义测试：`tests/unit/editor_app/test_editor_startup_session.cpp:367-387`
- **修复前证据**：
  - Splash 使用 `WS_POPUP | WS_EX_TOOLWINDOW`，未设置 `WS_EX_NOACTIVATE`。
  - 首次显示使用 `SW_SHOWNOACTIVATE`，但窗口过程没有 `WM_MOUSEACTIVATE → MA_NOACTIVATE`。
  - 背景 hit-test 返回 `HTCAPTION`，支持拖动。
  - 用户来源 `WM_CLOSE` 会销毁窗口并报告 `ClosedByUser`。
  - Editor 收到 `ClosedByUser` 后销毁 presentation，但 startup transaction 继续。
  - 单元测试名称和断言明确锁定“user close 后 headless 继续”。
- **影响**：UI 没有关闭/取消 affordance，但系统级关闭路径具有正式语义；用户关闭窗口后项目仍无
  反馈地继续启动。
- **产品裁决与实现**：
  - Splash 不增加可见关闭按钮，继续使用 `SW_SHOWNOACTIVATE`，背景拖动保持不变。
  - 用户主动聚焦 Splash 后，Alt+F4/`WM_CLOSE` 表示取消整个 Editor 启动，不能只关闭 Splash 后继续
    headless，也不能由 native thread 当场销毁 HWND。
  - platform event sink 只写 first-wins `StartupAbortSignal`；startup writer/Ready 边界返回
    `OperationCancelled`。Application 先完成 render/GPU/RHI/Window 清理，bootstrap coordinator 再
    `Abort(reason)`，terminal observer 最后关闭/join Splash。
  - presentation capability/绘制 failure 仍是 diagnostic + headless continuation；只有明确 user/OS exit
    请求取消真实 startup transaction。
- **修复收益**：UI、输入激活、关闭语义、状态机和测试统一，避免隐藏行为。
- **关联原则**：产品行为必须显式裁决、测试不得发明产品语义
- **修复提交**：`98fdea51`
- **验证记录**：2026-07-24，正式 Editor CLI 项目入口中聚焦 Splash 后按 Alt+F4，进程正常退出；
  未打开 Workspace、未返回 Project Manager，未观察到崩溃、Splash 或后台进程残留。
  MSVC Ninja 全量构建通过，startup transaction/window/editor session/bootstrap/run-outcome
  定向测试 119/119 通过；Linux GCC 与 Clang 同组测试分别 98/98 通过。
- **处理历史**：
  - 2026-07-23：在 `6232a303` 核实冲突存在，未修改代码。
  - 2026-07-23：产品裁决改为“无按钮，但聚焦后 Alt+F4 可取消整个启动”；完成两阶段取消与清理顺序修复。
  - 2026-07-24：S1-11 正式产品人工验收通过。

### 6. D3D12 与 Vulkan resize/recreate 都会执行 device-wide idle

- **严重级别**：P1
- **核实结果**：明确属实
- **当前状态**：已修复，自动与人工验证通过
- **位置**：
  - D3D12：
    `engine/rendering/d3d12/d3d12_device.cpp:2980-3012`、
    `engine/rendering/d3d12/d3d12_device.cpp:4979-5064`
  - Vulkan：
    `engine/rendering/vulkan/vk_device.cpp:676-805`、
    `engine/rendering/vulkan/vk_device.cpp:2264-2300`
- **证据**：
  - D3D12 预扫描所有请求，只要任一非零 target pending resize，就调用
    `impl_->WaitForGpu()`。
  - Vulkan `RecreatePresentationTarget()` 首先调用
    `vkDeviceWaitIdle(device_)`；随后根据 capability 等待 present fence，或回退到
    `vkQueueWaitIdle(presentQueue_)`。
- **影响**：拖动一个 auxiliary window 会阻塞不相关窗口和 device work；多窗口连续 resize 时会
  产生周期性卡顿和全局串行化。
- **建议（最小修正）**：
  - 建立 target-local old-swapchain retirement：记录 last GPU use 和 last WSI use，创建新资源后
    异步销毁旧资源。
  - 正常 resize 不得调用 device-wide idle。
  - 如果当前 PR 不实施，必须在 CODEBASE_REALITY/PR 声明中明确为 milestone limitation，不能宣称
    长期生产级多窗口完成。
- **修复收益**：窗口 resize 不再阻塞整个 device，为真正多窗口交互性能建立可扩展基础。
- **关联原则**：target-local lifetime、禁止正常路径全局 idle
- **修复提交**：`c98adb76`
- **验证记录**：
  - `duct_test_presentation_target_retirement`：9/9 passed。
  - `duct_test_d3d12_hidden_multi_target_presentation` 与
    `duct_test_vulkan_hidden_multi_target_presentation`：8/8 passed；覆盖 repeated follower resize、
    primary 继续 active、旧 generation retirement 与 target release。
  - D3D12 新回归用例在修复前由 debug layer 稳定报告
    `OBJECT_DELETED_WHILE_STILL_IN_USE`；把 common fence 移到本批所有 `Present` 之后，同一用例通过。
  - 提交前重复门禁暴露 Vulkan lifecycle 集成测试把一次非阻塞 present-fence poll 错当成必须
    立即退休；失败证据指向测试等待假设，而非生产状态转换错误。测试 teardown 改为按 ticket
    状态做 5 秒有界条件轮询后，原失败用例连续 20/20 passed，本批 17 项回归 17/17 passed。
  - `debug-msvc-vcpkg-ninja` 全量 build passed；默认 non-benchmark CTest 2968/2968 passed，
    0 failed（另有 1 个测试自声明 skipped）。
  - include-boundary 与 `archmap check` passed。
  - 2026-07-24 双 backend 人工连续 resize/detach/redock 通过：D3D12 全程流畅；Vulkan
    首轮偶发短暂卡顿，但随后两轮无法复现且保持流畅；两者均无累计卡顿、全局冻结或闪退。
  - D3D12 快速连续拉伸时可见上一帧拉伸残影，停止拉伸后立即恢复；根因是
    `DXGI_SCALING_STRETCH` 的显式视觉策略。该现象不影响响应、正确性或回收，裁决为非阻塞
    P2 视觉观察，本批不修改。
- **处理历史**：
  - 2026-07-23：在 `6232a303` 核实属实，未修改代码。
  - 2026-07-24：共享 retirement tracker 泛化为 opaque resource retirement id，并增加
    irreversible transition 前 reservation；Vulkan 改为 active/retired swapchain generation，
    maintenance1 present fence 可轮询、fallback drain 只允许显式 safe point；D3D12 pending resize 改为
    target-local progress gate，common fence 排到所有 `Present` 之后，正常 resize 不再 `WaitForGpu()`。
  - 2026-07-24：双 backend 人工连续 resize/detach/redock 验收通过；D3D12 live-resize 拉伸残影
    记录为非阻塞 P2 视觉观察。

### 7. strict GPU gate manifest 未包含 startup handoff 与 hidden multi-target 测试

- **严重级别**：P1
- **核实结果**：明确属实；当前远程 CI 状态无法从本机认证接口复核
- **当前状态**：已修复待验证
- **位置**：
  - manifest：`tools/ci/rendering_gpu_gate_manifest.json:1-39`
  - workflow：`.github/workflows/ci.yml:291`
  - 已存在目标：
    - `tests/integration/application/CMakeLists.txt:23-40`
    - `tests/integration/rendering/CMakeLists.txt:10-22,125-137`
- **证据**：
  - 下列目标真实存在：
    - `duct_test_application_startup_handoff_gpu`
    - `duct_test_d3d12_hidden_multi_target_presentation`
    - `duct_test_vulkan_hidden_multi_target_presentation`
  - strict manifest 的 `requiredTargets` 已包含这三个目标；checked-in manifest checker 以子集断言
    防止它们再次漂移。
  - 远程 strict GPU run 尚未针对当前未提交修复生成，因此不得把历史或本地结果作为关闭证据。
- **原始影响**：修复前 strict GPU job 即使通过，也没有覆盖本 PR 新增的真实 startup handoff 和
  双 backend hidden multi-target contract。
- **修正方式**：
  - 将三个现有 target 加入 manifest。
  - 更新 manifest/checker 单元测试，防止目标再次漂移。
  - 获得当前修复 head 的新鲜 GitHub GPU run；本地结果不能替代远程 gate。
- **修复收益**：CI 结论真正覆盖 PR 的核心 GPU 契约，减少“gate 绿但关键路径未执行”。
- **关联原则**：证据必须覆盖声明、CI manifest 是强合同
- **修复提交**：`a2b5b74`
- **验证记录**：
  - checked-in manifest 已加入 startup handoff 与 Vulkan/D3D12 hidden multi-target 三个 target；
    checker test 以子集断言锁定这三个 PR #1 核心契约，不复制完整 roster。
  - 本地 checker：通过（2026-07-24，由维护者执行并确认）。
  - `git diff --check`：通过。
  - GitHub strict GPU run：**Not run / pending**；必须针对本次修复提交的新鲜 head 执行，
    本地或历史 GPU 结果不能替代。
  - 修复 #7 时发现的 legacy false-pass、Vulkan/D3D12 validation、failure artifact 与正式 Editor
    产品 GPU E2E 缺口，已独立建账于 `docs/plans/strict-gpu-gate-hardening-plan.md`；它们不改变
    原 #7 的 roster 修复边界，也不得被当前状态误解为已经修复。
- **处理历史**：
  - 2026-07-23：确认 manifest 漏项；远程 CI 实时状态标记为未复核。
  - 2026-07-24：三个现有 GPU target 已加入 strict manifest，并增加 checked-in manifest
    防漂移测试；本地 checker 通过，修复提交为 `a2b5b74`，等待新鲜远程 strict GPU run。
  - 2026-07-24：将后续 strict GPU 可信度与产品 E2E 缺口拆分为独立延期计划，避免扩大原 #7。

### 8. auxiliary presentation eligibility 没有排除普通 Hidden/Minimized 状态

- **严重级别**：P1
- **核实结果**：明确属实
- **当前状态**：已修复
- **位置**：
  - record flags：
    `engine/ui/imgui_backend/imgui_viewport_backend.cpp:96-127`
  - target collection：
    `engine/ui/imgui_backend/imgui_viewport_backend.cpp:1501-1520`
  - first-show：
    `engine/ui/imgui_backend/imgui_viewport_backend.cpp:1567-1594`
- **证据**：
  - record 保存 `showRequested`、`shownAfterPresent`、`lastMinimized` 等独立 bool。
  - `CollectPresentationTargets()` 只检查 `!borrowed && target.IsValid()`。
  - 普通 Hidden/Minimized 状态没有进入 eligibility 判定；唯一特殊语义是 first-show 前隐藏但允许
    首帧 Presented。
- **影响**：非零 extent 的隐藏/最小化窗口仍可能持续 acquire/present，浪费 GPU/WSI 工作并影响
  pacing。
- **建议（最小修正）**：
  - 用显式 `AuxiliaryPresentationState` 或等价不可矛盾状态机替换布尔组合。
  - 只有 `AwaitingFirstPresent` 和 `Visible` 进入 request set；普通 `Hidden`、`Minimized`、
    `Retiring` 排除。
  - 加入 minimize/restore/hide/first-show 的 request-set 测试。
- **修复收益**：presentation request set 与真实窗口状态一致，减少无效提交和 pacing 干扰。
- **关联原则**：用状态机消除无效布尔组合、请求集必须表达真实 eligibility
- **修复提交**：`a95d55f6`
- **验证记录**：
  - `duct_test_imgui_viewport_backend::*`：25/25 passed。
  - `duct_test_imgui_viewport_backend` target 构建成功。
  - 回归覆盖 `Hidden` 排除、`AwaitingFirstPresent` 进入 request set、`NotPresented` 保持等待、
    首次 `Presented` 显示、minimize 排除、restore 恢复以及 retirement 排除。
  - 本批相关 Application/ImGui suites 合计 98/98 passed；完整定向集合 293/293 passed。
  - Vulkan 与 D3D12 scripted detach/redock 各 100/100 passed，最终均为
    `resources=5, auxWindows=0, auxTargets=0, retirementTickets=0`。
  - include-boundary 与 `git diff --check` 通过。
- **处理历史**：
  - 2026-07-23：在 `6232a303` 核实属实，未修改代码。
  - 2026-07-23：用显式 presentation 状态机替换三个独立布尔状态，terminal fault 与
    close/redock 统一进入 `Retiring`，定向验证通过。

### 9. Editor 产品仍禁用 multi-viewport，且 render path 不支持 aux-only active batch

- **严重级别**：P1
- **核实结果**：明确属实
- **当前状态**：已修复（范围收缩）
- **位置**：
  - 产品开关：`editor-app/app/render/editor_product_ui_backend.cpp:77-83`
  - Application request set：
    `engine/application/render_frame_transaction.cpp:134-175`
  - Editor graph：
    `editor-app/app/render/editor_render_path.cpp:835-904`
- **证据**：
  - Editor 初始化明确设置
    `desc.multiViewportPolicy = MultiViewportPolicy::Disabled`。
  - Application 每帧请求 primary 加 supplemental targets，RHI 可返回 primary unavailable 但
    auxiliary acquired 的 active batch。
  - `EditorRenderPath::BuildFrameGraph()` 找不到已 acquire 的 primary target 时立即返回
    `InvalidState`。
- **影响**：foundation/lab 可以证明多 target contract，但正式 Editor 尚不能支持“主窗口最小化、
  detached tool 继续工作”。PR 描述若宣称 Editor tool window 已产品化 detach，属于完成度过报。
- **建议（最小修正）**：
  - 二选一并记录产品裁决：
    1. 当前 PR 收缩为 startup presentation + multi-window foundation/lab，修正 PR body 和架构状态；
    2. 完成 Editor arbitrary acquired target set、aux-only graph、产品 multi-viewport 开关和正式
       人工验收。
  - 不得只把 `MultiViewportPolicy` 改为 `Required`，否则会暴露未闭合 render path。
- **用户范围约束与当前裁决（2026-07-24）**：
  - 正式 Editor 的 UI 与布局将由后续独立任务推翻重做，不属于本 remediation 批次。
  - 本批不得为关闭 #9 临时改造 Editor UI/布局、强开 multi-viewport，或接入随后会被推翻的产品路径。
  - 因此本项采用上述方案 1：当前工作只声明 startup presentation、engine/application
    multi-window foundation 与 lab 证据；正式 Editor detach/aux-only 产品能力不得写入完成声明。
  - `docs/architecture/05-infrastructure/editor-app.md`、`docs/architecture/CODEBASE_REALITY.md` 与
    统一 runbook 已完成相同范围收缩；未来 Editor 重做任务必须重新核实 arbitrary acquired target
    set、aux-only graph 和正式人工验收，不得把本次 lab 证据直接当作产品验收。
- **PR 对外范围声明**：
  - 本 PR 交付 native startup presentation、Platform/RHI/Application/ImGui multi-window
    foundation，以及 engine-only `multi_window_lab` 的双 backend 验收证据。
  - 本 PR 不启用正式 Editor multi-viewport，不交付 detached Editor tool window、aux-only
    Editor frame graph、panel/layout、持久化或产品错误 UX；这些能力属于后续独立 Editor UI/布局任务。
- **修复收益**：产品声明与真实接线一致，避免以 lab 成功冒充 Editor 产品能力。
- **关联原则**：真实产品入口优先、存在模块不等于架构闭环
- **修复提交**：`3c26f147`
- **验证记录**：
  - `editor-app.md` 明确 `EditorRenderPath` 仍要求 acquired primary target，正式 Editor
    multi-viewport/aux-only/panel-layout 产品路径延期。
  - `CODEBASE_REALITY.md` 的 application/imgui-backend 行明确只有 `multi_window_lab` 消费
    aux-capable contract，Editor/Project Manager 继续 Disabled。
  - runbook 将 multi-window 当前 PR 声明限制在 H1 自动 contract 与 H2 engine-only lab；
    H3 Editor multi-window 明确为 `Not enabled` / `Not accepted`。
  - 未修改 `editor-app/**` 或任何产品实现文件。
- **处理历史**：
  - 2026-07-23：确认产品开关和 primary requirement，未修改代码。
  - 2026-07-24：记录用户的 Editor UI/布局独立重做范围；裁决本批收缩声明，不建设临时产品路径。
  - 2026-07-24：architecture、runbook 与 remediation 对外声明完成统一范围收缩。

### 10. 验收材料混合历史 probe、lab、integration 与当前 Editor 产品证据

- **严重级别**：P1
- **核实结果**：部分属实
- **当前状态**：已修复
- **位置**：
  - 当前 runbook：
    `docs/engineering/editor-startup-multi-window-manual-test-runbook.md:183-213,480-608`
  - startup probe baseline：
    `docs/reference/startup-handoff-probe-baseline.md:4,54-66,196-201`
  - multi-window probe baseline：
    `docs/reference/multi-window-presentation-probe-baseline.md:4,76-88,365-374`
- **证据**：
  - 两份 probe admission baseline 分别锚定旧提交 `9a2e3216...` 和 `f7ebf81f...`，并明确说明不等于
    product-path parity。
  - runbook 的汇总表仍写 `codex/worktree / 54d7084a + working-tree fixes`，不是当前
    `6232a303`。
  - 但原审查忽略了 runbook 后续新增的当前 head 正式 Editor 人工结果：四个
    Vulkan/D3D12 × PM/CLI 主入口已复验，完整 Windows non-benchmark CTest 也已在当前修复 head
    通过。
  - 当前材料仍明确保留 S1-03、S1-12、200% DPI、跨显示器、4K 和最终 Linux rerun 等未覆盖边界。
- **影响**：读者可能把旧 probe admission、lab soak、integration 和产品人工结果合并成单一
  “Accepted”判断，无法知道每条声明由哪一层证据支持。
- **建议（最小修正）**：
  - 更新 runbook 顶部/current summary 到精确 head，并增加证据层级和日期列。
  - 分开记录 `probe`、`lab`、`integration`、`Editor product path`，禁止跨层推导。
  - 旧 admission baseline 保持历史锚点，不改写成当前 head；新增当前 head 证据条目。
  - 继续保留所有硬件/时序 Not run，不伪造 Accepted。
- **修复收益**：验收结论可追溯到精确代码和证据层级，跨机器继续工作时不会重复或误判。
- **关联原则**：证据可追溯、历史 baseline 不冒充当前产品验证
- **修复提交**：`3c26f147`
- **验证记录**：
  - runbook 新增 H0 历史 probe、H1 自动 contract、H2 engine-only lab、H3 Editor product 四层
    证据表，逐层规定可证明和不可证明的范围。
  - 当前审查基线锚定 `codex/worktree@0670cab2`；明确其为 docs-only commit，之前最新行为提交为
    `c98adb76`，本批纯文档改动不生成新的可执行证据。
  - 原 `54d7084a + M1 manual working-tree fixes` 汇总改名为历史记录，不再称为当前实测。
  - 当前 head 索引分别列出 S1 正式 Editor、M1 foundation/lab、未启用 Editor multi-window 与
    S1-03/S1-12/S1-09、M1-08 等 `Not run`/未全项签收边界。
- **处理历史**：
  - 2026-07-23：确认 baseline/head 漂移；同时确认当前 runbook 已包含部分最新产品人工证据。
  - 2026-07-24：完成证据分层、当前审查基线和历史记录降级，禁止跨层推导 Accepted。

### 11. recovered startup diagnostics 被保存但没有公开消费路径

- **严重级别**：P2
- **核实结果**：明确属实
- **当前状态**：已修复，针对性验证通过
- **位置**：
  - storage：`engine/application/startup_transaction.cpp:28-44`
  - write：`engine/application/startup_transaction.cpp:377-409`
  - producers：
    - `engine/application/application.cpp:503-510`
    - `editor-app/app/workbench/editor_workbench.cpp:546-568`
- **证据**：
  - `Control` 保存 `std::vector<Error> recoveredDiagnostics`。
  - `RecoverGate()` 将 diagnostic 复制进入 vector。
  - 全仓除 storage/write 外没有 getter、completion report、structured log 或 Diagnostics consumer。
- **影响**：profiler fallback、startup scene recovery 等真实恢复事件在 transaction Ready 后失去
  可观察性，用户和开发者只看到成功结果。
- **建议（最小修正）**：
  - 增加不可变 `StartupCompletionReport` 或等价 terminal snapshot，携带 recovered diagnostics、
    gate/timing 和 terminal state。
  - Ready 后至少写入结构化日志，并由正式 Diagnostics surface 消费。
  - 明确错误复制/所有权和 report 生命周期，不暴露可变 transaction internals。
- **修复收益**：恢复性启动问题可追踪，减少“启动成功但环境已降级”的隐性故障。
- **关联原则**：可观察失败、结构化 completion evidence
- **修复提交**：`5b0845e4`
- **验证记录**：
  - `StartupRecoveredDiagnostic` 现在同时保存稳定 gate ID 与完整 owned `Error`，恢复发生时输出
    的事实由冻结的 terminal report 统一输出 gate-aware structured warning。
  - Ready/Failed/Aborted 在 observer 回调前冻结同一份 `StartupCompletionReport`；报告包含 final
    progress、ordered recovered diagnostics、terminal failure 或 abort facts。
  - `StartupTransaction::GetCompletionReport()` 在终态后返回 owned copy，终态前返回
    `InvalidState`；null/detached/failing observer 不影响报告保留。
  - `duct_test_startup_transaction` 与 `duct_test_editor_startup_session` 共 41 个测试，
    `duct_test_editor_bootstrap` 23 个测试，均于 2026-07-24 通过。
  - 未引入伪 timing：当前 transaction 没有可信的时钟/阶段耗时模型；本修复只关闭已核实的
    diagnostics 消费缺口，真实 timing contract 需另行设计。
- **处理历史**：
  - 2026-07-23：在 `6232a303` 确认字段只写不读，未修改代码。
  - 2026-07-24：建立 gate-aware completion report、终态 observer contract 与结构化日志，完成
    targeted build/test。

### 12. presentation 与 viewport 实现文件已形成高风险责任集中

- **严重级别**：P2
- **核实结果**：结构风险属实；仅凭文件大小不能单独证明必须阻断 foundation PR
- **当前状态**：已修复
- **位置**：
  - 原始审查基线 `engine/rendering/d3d12/d3d12_device.cpp`：5294 行 / 253675 bytes
  - 原始审查基线 `engine/rendering/vulkan/vk_device.cpp`：2740 行 / 133388 bytes
  - 原始审查基线 `engine/ui/imgui_backend/imgui_viewport_backend.cpp`：1706 行 / 77793 bytes
- **证据**：
  - backend device 文件同时包含资源 API、presentation registry、batch acquire、
    submit/present、resize/recreate、retirement 和 backend diagnostics。
  - ImGui viewport 文件同时包含 Platform/Renderer callbacks、window lookup、input、first-show、
    fault queue、retirement、monitor/DPI 和 native property synchronization。
  - #1、#2、#4、#8 的状态与错误政策跨越同一大文件的多个不相邻区段。
- **影响**：owner/state-machine 边界难以局部证明，生命周期修改的 blast radius 过大，review 和
  回归定位成本持续上升。
- **建议（最小修正）**：
  - 先写拆分边界，不做无语义的按行移动。
  - backend 优先提取 presentation batch、registry、retirement、recreate owner。
  - ImGui 优先提取 viewport owner/state、fault policy 和 retirement；callback adapter 只做参数转换。
  - foundation PR 若先收缩范围，可把物理拆分排在 P0/P1 生命周期修复之后；产品正式启用
    multi-window 前完成。
- **修复收益**：缩小生命周期修复的 blast radius，使 owner 和错误政策能够独立测试。
- **关联原则**：单一职责、owner 边界优先于机械拆文件
- **修复提交**：
  - `393353bb refactor(imgui): separate viewport callback adapter`
  - `021d5e18 refactor(imgui): separate viewport state owner`
  - `f2d3bc0b refactor(d3d12): extract presentation owner`
  - `5e453a13 refactor(vulkan): extract presentation owner`
  - 本次 closure 文档提交
- **验证记录**：
  - ImGui viewport backend/callback adapter 定向测试 27/27。
  - D3D12 registry/retirement/status 定向测试 26/26；真实 hidden multi-target GPU 4/4。
  - Vulkan swapchain/fence、command-list、registry/retirement 定向测试 80/80；真实 hidden
    multi-target GPU 4/4、clear-resize GPU 1/1。
  - 最终 HEAD 的 Windows MSVC + Ninja 全量 build 通过；非 benchmark CPU tests 2988/2988，
    0 failed/not-run；GPU tests 按 preset 设计单独执行，不计入该 CPU 数字。
  - 最终 HEAD 的 D3D12 hidden multi-target 4/4、Vulkan hidden multi-target 4/4 和 Vulkan
    clear-resize 1/1 再次真实运行通过；D3D12 debug layer/GPU validation 与 Vulkan validation
    layer 均启用。
  - Linux GCC 全量 build、shader validation、include boundary 和 build-graph audit 通过；
    unit tests 2756/2757。唯一失败是 `duct_py_tools_tests` 中 DrvFS `/mnt/d` 时间戳导致刚写出的
    GTest XML 被判为 `xml_fresh=False`，不涉及本次 owner 代码；因脚本 fail-fast，integration
    suite 未继续执行。Linux clang 的 #12 相关目标构建通过，定向 tests 107/107。
  - include boundary clean；ArchMap check/generate/generated clean，ArchMap tests 9/9；
    `git diff --check` 通过。
- **处理历史**：
  - 2026-07-23：确认责任集中和文件规模；merge-blocking 时点需随 PR 范围裁决。
  - 2026-07-24：新增 `presentation-owner-decomposition-plan.md`，锁定 Device/frame submission、
    backend presentation owner 与 ImGui viewport owner/callback adapter 边界；#12 尚未关闭。
  - 2026-07-24：P12-B 首步已将 18 个 ImGui PlatformIO/Renderer callbacks 抽成只转发的
    private adapter seam，并新增 2 个无窗口依赖的 callback contract tests；viewport state owner、
    D3D12/Vulkan presentation owner 尚未物理拆分。
  - 2026-07-24：P12-B 继续迁入 `ImGuiViewportOwner`，viewport records、fault policy、Window/RHI
    operations 与 retirement state 不再由 public facade 或 callback adapter 持有。
  - 2026-07-25：P12-C/P12-D 分别新增 D3D12/Vulkan presentation owner；两个 Device 均只保留
    frame/submission/public-token 编排，presentation containers 不再留在 Device Impl。
  - 2026-07-25：P12-E 同步架构文档和本台账，完成上述最终 HEAD 验证并关闭 #12。

## 已核对但无需推翻的架构方向

- Startup transaction 由 Startup Session/Application owner 持有，lower owner 使用受限 gate writer；
  没有发现以 UI 状态冒充 transaction terminal state。
- `workspace.complete_startup_handoff` 依赖真实 presented-frame evidence；不是仅凭
  `Result<void>::Ok()` 或 Window visible 推断 Ready。
- `PresentationBatch` 的 exactly-once submit/abort contract 方向正确；不得为修复调用方错误而放宽。
- generation-based `WindowId`、显式 presentation target 和 retirement ticket 是正确基础。
- `multi_window_lab` 消费 Platform/Application/RHI/ImGui backend，没有复制第二套 production
  Vulkan/D3D12 backend。
- D3D12 作为 public backend parity target 的方向正确。

## 审核结论

### 结论

- [ ] **通过** — 无 P0/P1 问题
- [ ] **有条件通过** — 需先修复少量前置条件
- [x] **不通过** — 当前工作区已清除 P0/P2，仍有以下 P1 证据门未闭合：
  1. strict GPU gate #7 已纳入核心 startup/multi-target 测试，但仍缺当前修复 head 的新鲜
     GitHub strict GPU 成功证据。

### 汇总统计

| 级别 | 数量 |
|---|---:|
| P0 Blocker | 3 |
| P1 Major | 7 |
| P2 Minor | 2 |
| P3 Nit | 0 |
| 待证据补充 | 0 |
| **总计** | **12** |

### 建议修复优先级

1. **已完成已提交**：#1、#2、#3、#4、#5、#6、#8、#9、#10、#11、#12。
2. **剩余 P1 验证门**：#7 的新鲜 GitHub strict GPU run。
3. **剩余 P2**：无。

### 变更影响

| 影响范围 | 是否需要 | 说明 |
|---|---|---|
| Demo/Lab 更新 | 是 | retirement safe point 和 auxiliary state contract 统一后，lab 必须改为消费正式入口 |
| 截图更新 | 否 | 当前问题不是受保护 UI 视觉修改 |
| 脚本更新 | 是 | strict GPU manifest 及其 checker tests 需要更新 |
| Changelog | 否 | 合并前修复，不需要单独产品 changelog |
| PR 描述更新 | 是 | 合并前同步 #9 的“PR 对外范围声明”，区分 foundation/lab 与 Editor product integration |
| 对外通知 | 否 | 当前为未合并 PR |

## 每次修复后的统一验证要求

单项修复必须先跑定向测试，再按 blast radius 追加以下验证；不能用后者替代前者：

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --parallel 4
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
python tools\validate_shaders.py --root .
python tools\check_include_boundaries.py
git diff --check
```

按问题追加：

- #1/#4/#8：Window registry、ImGui viewport、hidden multi-target retirement 和双 backend
  create/close soak。
- #2/#3：target-local fault injection；primary/auxiliary 的 acquire/present `SurfaceLost`。
- #5：startup presentation Win32、Editor startup session、PM/CLI 四入口人工验收。
- #6：resize targeted GPU integration、交互卡顿/同步证据和 retirement leak report。
- #7：GPU manifest checker + 新鲜 GitHub strict GPU run。
- #9：primary minimized + auxiliary visible 的正式 Editor 产品路径。
- #10：文档 head/证据层级检查。
- #11：completion report、结构化日志和 Diagnostics consumer tests。
- #12：build graph、include boundaries、架构依赖和全量测试。

## 远程/跨机器交接检查

每次离开一台机器前：

1. `git status --short`：确认只有当前问题相关改动。
2. 更新本文件对应问题的状态、提交、验证记录和处理历史。
3. 使用 Conventional Commit；代码与该项台账更新放在同一原子提交。
4. push 后记录远程 SHA；另一台机器先 fetch，再确认
   `git rev-parse HEAD` 与远程 SHA 一致。
5. 未跑的测试必须明确写 `Not run` 和原因，禁止用旧机器、旧提交或历史 baseline 冒充。
