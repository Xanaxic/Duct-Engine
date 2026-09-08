# 执行单：日志基础类型改名

> 已归档：本文件保留当时的执行要求，不再作为任务入口。2026-09-08 收口；log-types 独立任务已并入集中改名，采集任务已被裁定结果取代。

状态：六项映射仍有效，但独立执行/构建安排已取消，合并到全仓命名批次。
若已修改，保留工作树，不回退、不单独验证；遵守 batch-maintenance-repository-naming-spec.md。
前批 recent-log 七项已通过 Codex 复核，不能回退；当前脏树是本批起点。

## 确定映射与实际用途

按 `docs/archive/code-maintenance/naming/log-types.tsv` 完成六项，不另选名字。

| 原名 | 新名 | 实际用途/保留信息 |
|---|---|---|
| log::LogConfig | log::Config | Init 的日志配置；log 已提供领域 |
| log::LogHealth | log::Health | GetHealth 返回的错误/丢失统计，不是配置 |
| log::LogSink | log::Sink | ConsoleSink/FileSink/AsyncLogSink 的输出接口 |
| log::LogEntry | log::Entry | 一条日志；category/file 仍是借用指针，message 仍自有 |
| log::OwnedLogEntry | log::OwnedEntry | category/file/message 全部自有，Owned 不能删除 |
| log::LogSinkFailureSource | log::SinkFailureSource | 区分 Write/Flush 失败，保留失败来源语义 |

调用阅读对照：`log::Init(log::LogConfig{...})` → `log::Init(log::Config{...})`；
`class FileSink : public LogSink` → `class FileSink : public Sink`；
`OwnedLogEntry::From(const LogEntry&)` → `OwnedEntry::From(const Entry&)`。
不把 Entry 改叫 EntryView：它的 message 自有，不能通过名字宣称整个对象都是视图。
Codex 已核对 log namespace 内新名无定义冲突；跨 namespace 的 Config/Entry 不受影响。

## 范围

实际符号引用涉及：

- engine/core/log：log.h/.cpp、log_sinks.h/.cpp、async_log_sink.h/.cpp、
  log_ring_buffer.h/.cpp、recent_log.h。
- editor-app/app/product/diagnostics/editor_output_log_store.cpp。
- tests/unit/core/test_log_failure_model.cpp。
- tests/unit/editor_app/test_project_manager.cpp、test_project_manager_product_session.cpp。
- tests/benchmark/core/log/bench_log.cpp。
- docs/architecture/01-core/02-core-foundation.md、error-policy.md、threading-model.md 的正文。

只替换完整标识符；不改文件名、宏、namespace、测试名称、日志格式、字段、锁、所有权或行为。
LogSink 出现在 AsyncLogSink 中时不是完整词，不替换；ConsoleSink/FileSink 等保留。
不删除已有 sink/ring buffer，不合并类型，不补兼容别名，不扩大到其他模块同义类型。
如果查到额外符号消费者，报告具体位置并做必要引用迁移；不得把它变成其他模块整改。
检查字符串字面量：出现旧名时先确定是否测试源码片段/标识符引用；持久数据键不随表替换。

## 验证边界

先保存允许文件当前内容与指纹到 `build/verification/maintenance-log-types/before/`。
此前 log.cpp/recent_log.h 等已有改名，**不能仅与 HEAD 比较**；本批后文件必须由本批前内容
按六项 whole-word 替换逐字符复现（只规范化换行）。保留所有原注释措辞和格式。
不通过扩大 checker 的 --allow 忽略已有脏修改。映射证明覆盖全部源码/测试/正文引用。

构建与测试只选四个当前存在的目标：
`duct_test_log_failure_model`、`duct_test_editor_output_log_store`、
`duct_test_project_manager`、`duct_test_project_manager_product_session`。
直接调用缓存 Ninja -n 预览，不能借 wrapper 转发 cmake 的 -- -n。
log.h 是公共头，可能有较大依赖重编；先报告预览任务数与两个主要库的影响。
预计超出 10 分钟时不要启动，交 Codex 安排；不能因为这是改名就声称不需编译。
预算内四目标一次增量、按模块 CTest 目录各目标过滤一次，逐组确认非零。
不构建 Editor exe、不跑全仓/GPU/WSL/benchmark；bench 源码仅以映射证明迁移，记录配置未编译。
架构只换正文符号，不动 front-matter，不运行 archmap 生成。
最后命名 advisory 和 git diff --check；不改 baseline，不添加镜像测试，不整文件格式化。

交付六项完成表、逐字符等价检查、构建/测试实际结果与未完成项。原始日志留本地。
Codex 审本批 diff 后再裁定下一组，Grok 不自行扩大改名范围。
