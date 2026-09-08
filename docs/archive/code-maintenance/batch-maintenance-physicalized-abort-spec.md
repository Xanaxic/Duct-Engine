# 执行单：删除未使用的 physicalized abort reason

> 已归档：本文件保留当时的执行要求，不再作为任务入口。2026-09-08 收口；log-types 独立任务已并入集中改名，采集任务已被裁定结果取代。

状态：已执行待 Codex 复核。只改本单范围，不提交、不 push。
前置：保留当前未提交的治理、命名检查、Application 启动整理成果。

## 已定结论

删除 `PhysicalizedFrameAbortReason`，不向 runtime 补传，不用另一个 enum/bool 替代。
应用层当前两个产品实现丢弃该值，runtime 接口只接收 frame 与 retirement token。
回滚条件由事务 phase 产生的 AbortPlan 和真实 physicalization 内容共同决定。
根错误与清理错误继续走现有 Error 链；保留真正被 lifecycle 消费的 RenderFrameAbortReason。

Codex 已核对 render_frame_transaction.cpp：四个携带 reason 的调用均在 ResourcesReady 之后；
更早的 AbortUnsubmitted 和唯一的 CompleteRecoverableUnsubmitted 位于 ResourcesReady 之前。
因此可删去 optional 的 has_value 开关，保留现有 phase 判定，不增加回滚路径。

| 失败位置/阶段 | physicalized 回滚 |
|---|---|
| Tick、构图、compile、physicalize 失败；尚未 ResourcesReady | 不调用；由原 owner 处理失败准备 |
| Execute / CommandList::End / lifecycle Prepare 失败；ResourcesReady | 有 transient resources 才调用一次 |
| SubmitAndPresent 返回失败且未提交 GPU 工作；SubmissionAttemptedNoGpuWork | 有 transient resources 才调用一次 |
| 上述阶段没有 transient resources | 不调用 |
| 已提交的 trackable/untrackable 路径 | 保持原提交后处理，不接入未提交回滚 |

## 修改表

仅允许以下七个源码文件，以及本单和 findings.tsv 的结果记录：

1. `engine/application/render_path.h`：删 PhysicalizedFrameAbortReason 定义；
   IFramePhysicalizationPath::AbortPhysicalizedFrame 保留 frameResource、token 两参数。
2. `engine/application/scene_render_path_adapter.h/.cpp`：同步 override 签名，删 `(void)reason`。
   下游两参数调用不变。
3. `editor-app/app/render/editor_render_path.h/.cpp`：同上，只跟随接口，不整理 Editor 实现。
4. `engine/application/render_frame_transaction.cpp`：
   - 四个 AbortUnsubmitted 调用只删枚举实参，保留各自的 physicalizedAbortContext 字符串原文。
   - AbortUnsubmitted 改为 `(Error root, RenderFrameAbortReason lifecycleReason,
     std::string_view physicalizedAbortContext = {})`，按现有限定 namespace 写。
   - CleanupUnsubmitted 删除 optional reason 参数，保留 context 参数。
   - CompleteRecoverableUnsubmitted 的 cleanup 调用删除 `std::nullopt`，仍传空 context。
   - physicalized 分支条件为 `abortPlan.abortPhysicalizedResources &&
     HasPhysicalizedTransientResources(physicalization)`。调用 `AbortPhysicalized()`。
   - 私有 AbortPhysicalized 删 reason 参数，下游调用保留 frame 和原 rollback token。
   - 保留 token 校验、RHI batch→physicalized→lifecycle→retirement 的清理顺序，
     所有 WithContext/WithRelated 文案和排列、cleanupFailed、phase 赋值不变。
5. `tests/unit/application/test_application_render_path_lifecycle.cpp`：删 using，fake 同步签名；
   保留计数和所有错误断言。补下节尚未覆盖的回滚分支断言。

不改 runtime/Forward、RHI、GPU retire token、AbortPlan 或 HasPhysicalizedTransientResources。
不删仍被其他字段使用的 optional include。不改格式、CMake、生成文件或 ADR。
按当前源码核对允许文件；发现额外真实实现先报告位置，不能遗漏也不能扩展为全仓整理。

## 验证与测试

这是控制参数删除，不能只用编译证明。先读现有 ApplicationRenderPathLifecycle 用例，
已有下面断言则复用，不为同一行为重复造测试：

- physicalize 失败和 recoverable Tick 路径 physicalized abort 次数为零；
- Execute、End、lifecycle Prepare、未提交 Submit 失败，有 transient resources 时各回滚一次；
- 不含 transient resources 时不调用该回滚；
- `EarlyFailurePreservesPhysicalizedAndLifecycleCleanupFailureOrder` 继续证明根错误、
  related error 文案、次序和尝试次数保持；
- 已提交工作仍走原清理路径，不转入未提交回滚。

缺的断言在现有 fake/mock 能力内补足；需要新增注入点时仅增加相应失败开关，
不新增测试库或完整 mock 框架。每个用例一个行为。新增失败注入测试可先在删除前跑，
它证明原合同，不冒充旧实现应失败的 bug 测试。

构建目标仅 `duct_test_application_render_path` 和 `duct_editor_app`（后者是静态库，
已由 editor-app/app/CMakeLists.txt 确认）。它们会带上 duct_application 依赖，
不额外重复构建 duct_application，不默认链接 duct_editor.exe。

先读取已有 `build/debug-msvc-ninja/CMakeCache.txt` 的 CMAKE_MAKE_PROGRAM，直接调用：
`<该 Ninja> -C build/debug-msvc-ninja -n duct_test_application_render_path duct_editor_app`。
不得通过 wrapper 传 `cmake --build ... -- -n`。若预览要大范围重编，先报告任务数量与目标，
不盲启动。实际构建使用 canonical preset、上述两个具名目标、watchdog，增量一次。

测试只在 `build/debug-msvc-ninja/tests/unit/application` 做 discovery，
用 `^duct_test_application_render_path(::|$)` 过滤，确认非零并报告实际数量。
最后检查七个源码范围内旧 enum/参数引用已清除，以及 `git diff --check`。
findings 和历史记录中的旧名字无需删除；源码中不加“去掉旧 reason”类历史注释。

预算 10 分钟；超出交 Codex 安排，不重建缓存或扩大测试。
本批不改变 GPU 算法/后端/retirement 合同，不触发 GPU/WSL/archmap 或全量测试。
若实际发现回滚条件无法等价保持，停止该删除并报具体路径，不靠改 golden 或扩大功能收尾。

## 交付给 Codex

diff、分支覆盖对应的用例名、构建/测试结果与未完成项。
日志存 `build/verification/maintenance-physicalized-abort/`。
更新 findings A-01 为已执行待复核；Codex 核对七文件与上述失败矩阵后验收。

## 执行结果

Ninja dry-run（CMAKE_MAKE_PROGRAM 直调 `-n`）：175 步，叶子为 `duct_editor_app.lib` 与 `duct_test_application_render_path.exe`。`render_path.h` 引起 editor_app 依赖扇出，不是全仓/GPU 重编。实际构建 exit 0，约 4m25s。

CTest `--test-dir build/debug-msvc-ninja/tests/unit/application -R '^duct_test_application_render_path(::|$)'`：47 passed / 0 failed（discovery 同目录 47 条匹配）。

失败矩阵用例：

| 合同 | 用例 |
|---|---|
| physicalize 失败 abort=0 | `PhysicalizeFailureDoesNotAbortPhysicalizedResources`（新增） |
| recoverable Tick abort=0 | `RecoverableFrameFailureAbortsUnsubmittedFrameAndRunsTheNextFrame`（补次数） |
| Execute + transients abort=1 | `ExecuteFailureAbortsPhysicalizedResourcesOnce`（新增） |
| End + transients abort=1 | `CommandEndFailureAbortsRhiPhysicalizationAndLifecycleOnce` |
| lifecycle Prepare + transients abort=1；错误链次序 | `EarlyFailurePreservesPhysicalizedAndLifecycleCleanupFailureOrder`（补 prepare context 文案） |
| 未提交 Submit + transients abort=1 | `ProductDriverNotSubmittedFailureCancelsPreparedFrame` |
| 无 transients 不回滚 | `CommandEndFailureWithoutTransientResourcesSkipsPhysicalizedAbort`（新增） |
| 已提交不走未提交回滚 | `SubmittedConfirmationFailureEntersDeviceLostWithoutUnsubmittedCleanup`；`PhysicalizedSubmitTrackingFailureEntersDeviceLostWithoutRollback`；`ProductDriverUntrackableSubmissionConfirmsBeforeDeviceLost` |

源码 `*.h/*.cpp` 已无 `PhysicalizedFrameAbortReason`。`git diff --check` 通过。未提交。
## Codex 验收

通过。已检查七个源码文件的实际 diff：只有枚举/参数删除、原回滚条件去掉冗余 optional 开关，
以及对应测试补充。ResourcesReady 之前的路径不启用 physicalized 回滚；之后四个失败路径保持原处理。
原 token 校验、四句 context、WithRelated 顺序、retirement 与 phase 更新未变。
新增 Execute 注入由实际 FrameGraph 执行回调返回错误，断言命中其根消息和一次回滚；
physicalize 失败与无 transient 的测试明确断言不回滚，不是只断言最终返回失败。
已读取构建参数/日志和 CTest 日志：目标为 duct_editor_app 与 duct_test_application_render_path，
均完成链接；47 项通过。本轮复用执行证据，未重新构建或运行测试。
本次结论限于该控制参数删除，不是新增 GPU 算法或所有后端的运行时验收。
