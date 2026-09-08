# 执行单：最近日志接口改名

> 已归档：本文件保留当时的执行要求，不再作为任务入口。2026-09-08 收口；log-types 独立任务已并入集中改名，采集任务已被裁定结果取代。

状态：已执行待 Codex 审阅。下一批不转去删 CVar、改 VFS 或改 ECS 调度。
本批必须实际交付命名修改，不再只交候选审计。纯改名，不修改功能、注释措辞或数据结构。
已有未提交修改完整保留；不提交、不 push。

## 确定映射

执行表：`docs/archive/code-maintenance/naming/recent-log.tsv`。七项全部落实：

| 原名 | 新名 | 为什么这样改 |
|---|---|---|
| RecentLogEntry | RecentEntry | log namespace 已说明日志，Recent 区别普通 entry |
| RecentLogSnapshot | RecentSnapshot | 保留快照语义，删重复的 Log |
| RecentLogRevision | RecentRevision | 保留独立 revision 类型，不退化成裸整数 |
| RecentLogDelta | RecentDelta | 保留增量语义，与 snapshot 区分 |
| QueryRecentLogRevision | GetRecentRevision | 实现是读取 atomic revision；Get 与现有 GetHealth 表达一致 |
| ReadRecentLogDelta | ReadRecentDelta | 保留 Read 和 Delta，说明按游标取得增量 |
| SnapshotRecentLogEntries | SnapshotRecentEntries | 保留 Snapshot 的复制语义，删 namespace 已提供的信息 |

实际产品调用：editor_output_log_store.cpp 的 revision 检查和按 lastSequence_ 读取增量。

```cpp
// 修改前
const auto revision = log::QueryRecentLogRevision();
const auto delta = log::ReadRecentLogDelta(lastSequence_);
log::RecentLogRevision sourceRevision_{};

// 修改后
const auto revision = log::GetRecentRevision();
const auto delta = log::ReadRecentDelta(lastSequence_);
log::RecentRevision sourceRevision_{};
```

全量复制调用从 `duct::log::SnapshotRecentLogEntries()` 变为
`duct::log::SnapshotRecentEntries()`。不引入 RecentLog 类，不把函数改为成员函数，
不增加 Get/Read 的转发别名。文件 `recent_log.h` 保留：文件路径仍需要说明 log。
OwnedLogEntry、LogSink 等不在本表，不能顺手扩展。

## 已核实的修改范围

- engine/core/log/recent_log.h、engine/core/log/log.cpp
- editor-app/app/product/diagnostics/editor_output_log_store.h/.cpp
- tests/unit/core/test_log_failure_model.cpp
- tests/unit/editor_app/test_editor_output_log_store.cpp
- tests/unit/editor_app/test_editor_scene_editing_closure_contracts.cpp
- tests/unit/editor_app/test_editor_utility_pane_integration.cpp
- tests/benchmark/core/log/bench_log.cpp
- docs/architecture/01-core/02-core-foundation.md
- docs/architecture/04-editor/11-editor.md
- docs/architecture/05-infrastructure/editor-app.md
- docs/architecture/CODEBASE_REALITY.md

Codex 已搜索这七个新名，在当前生产/测试源码中无冲突。执行时仅复核是否有并发变化。
源码、测试、注释中的符号引用按表替换；不改测试名、消息文案或其他词语。
架构文档只换正文符号，不动 front-matter，不手改生成物，也不触发 archmap 全套生成。
报告、旧计划、命名映射中的历史名字保留，不做全仓旧名清零。

## 执行与证明

先保存本批开始时允许文件内容/指纹到 `build/verification/maintenance-log-naming/`。
比较本批前后应当只有七项 whole-word 替换；已有脏修改不能计作本批变化。
rename-only checker 的 --base 只支持 git ref，不能把已有脏树当 HEAD。
若目标文件已有未提交改动，用保存的本批前快照做同样的标识符替换比较，
不要扩大 --allow 绕过校验，也不要为造干净起点 commit/reset/stash 别人的工作。

重点检查：不改变 atomic memory order、锁范围、sequence/resetRequired、容量、淘汰计数，
不把强类型 revision 或快照所有权删掉。七个旧名在上述有效源码里归零。
不重排、不整文件格式化，不重写 naming baseline。

已核实四个测试目标：`duct_test_log_failure_model`、`duct_test_editor_output_log_store`、
`duct_test_editor_scene_editing_closure_contracts`、`duct_test_editor_utility_pane_integration`。
直接调用缓存 Ninja -n 预览四目标，之后一次增量构建、对应测试一次。
不额外构建 Editor exe、全仓、GPU、WSL，不运行 benchmark；benchmark 源码引用用映射等价证明，
明确记录未构建 benchmark，不能宣称该配置编译通过。
CTest 在各自模块构建目录发现，逐目标过滤确认非零，避免全局 discovery。
本地预算 10 分钟，超预算记录实际影响/未完成项，不删缓存、不重新配置、不反复重跑。

只运行针对性检查、命名 advisory、git diff --check；不为纯改名补镜像测试。
交付七项完成表、准确 diff、命令/结果与未执行项，日志留本地。Codex 审阅后继续下一组命名裁定。

## Codex 验收

通过。独立按七项 whole-word 映射重算 HEAD 中的全部 13 个受影响文件，13/13 与当前内容
逐字符相同（仅统一换行）。未夹带结构/行为变化；前一批变更未在这些文件中造成差异。
读取执行摘要与测试日志，16+4+4+91=115 项通过；本轮未重复构建/测试。
benchmark 配置未编译，保留原验证限制。尚未提交。
下一组为 batch-maintenance-log-types-spec.md，不能把本批检查结果复用于下一组改动后的二进制。
