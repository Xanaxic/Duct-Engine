# 首批执行单：命名检查只报告候选

> 已归档：本文件保留当时的执行要求，不再作为任务入口。2026-09-08 收口；log-types 独立任务已并入集中改名，采集任务已被裁定结果取代。

状态：已执行，待 Codex 验收。裁定/复核：当前 Codex 任务。
起点：`ca4fbdf6` 之后的当前工作树；现有治理文档是本任务未提交成果，不覆盖、不回退。

## 固定决定

词数、连接词、namespace 回声和后缀不能证明名字好坏。保留扫描能力，
将日常/CI 命名入口改为报告候选。不是禁用脚本或吞掉错误：脚本异常仍失败，
错误策略、include、架构、编译与测试门槛不动。不得改任何 C++ 名字。

已核实的定位：`tools/check_naming_budget.py` 的 main 当前会因新增/过期 baseline 返回 1；
`--report` 已能列候选并返回 0，但会输出全部候选。`.github/workflows/ci.yml` 的
Check naming budget 步骤目前直接调用默认模式。现有测试在 `tools/tests/test_check_naming_budget.py`。

## 只修改这些内容

1. 在现有脚本添加 `--advisory` 模式，不新建第二个扫描器。
   使用现有 collect/dedupe 结果；输出各类别数量与总数，最多十条带位置的候选。
   新增/过期 baseline 均不使该模式失败；扫描异常不得 catch 后返回成功。
   保留现有默认模式、`--report` 和 `--write-baseline` 行为，不重写基线或词形算法。
   advisory 不写文件；与 report/write-baseline 同时指定时用 argparse 拒绝，不静默选模式。
2. CI 的该单一步骤改名为 Report naming candidates，调用追加 `--advisory`。
   不加 continue-on-error，不修改其他步骤。根 AGENTS 的命名诊断参考命令同步追加该参数。
3. 在现有测试文件补行为测试：有候选仍返回 0；摘要计数正确且样例最多十条；
   无候选成功；旧/新基线不阻断且不被修改；扫描异常不成功；冲突参数失败。
   保留现有严格模式测试，不能把所有 return 1 改成 return 0 来实现。
4. 将 naming-contract 与 code-maintenance 中“迁移待执行”的文字改为真实已实现入口，
   仅在上述验证完成后更新本执行单状态与结果。

允许文件：上述脚本、对应测试、CI YAML、AGENTS、两份工程文档、本执行单。
其余文件不动。不得借此开始全仓改名、基线清零或修改持久化标识符。

## 验证与预算

本批没有 C++/链接变更，不 configure、不 build、不 CTest、不 GPU、不 WSL、不 archmap。

```powershell
python -m pytest tools/tests/test_check_naming_budget.py -q
python tools/check_naming_budget.py --root . --advisory engine/application
git diff --check
```

测试默认 2 分钟预算；命名实跑默认 1 分钟。日志放 `build/verification/maintenance-naming/`。
另核对 CI diff 只有该命名步骤变化、文档本地链接存在、基线与 allowlist 的 diff 为空。
若环境缺 pytest，报告实际缺项，不改用引擎构建。必要的重跑只针对修正过的问题。

## 给 Codex 的交付

提供 diff、实际测试数/退出码、advisory 实跑摘要、日志路径和未完成项。
不提交、不 push；保留可复核工作树。Codex 检查实现是否真正只改变命名检查的阻断策略，
异常是否保留、有没有诱导硬缩名字，然后决定返修或验收并衔接 Application 审计。
不要求用户裁定函数名或自己检查测试日志。

## 已核实的命名处置

- `InitializeEngineResources`：当前在 application.cpp 挂载 /engine 并注册启动所需内置资产，
  application 启动路径与 engine builtin resource 测试共用。暂保留，不作为全仓命名模板。
- `LabTestFrameServices`：当前是 RenderFrameServices variant 的空标签，由 CreateLabOrTest 构造，
  对应 labs/tests 路径。没有改变任何职责，只删 Or 不足以证明改善。暂保留，Application 审计中
  连同另外两个 profile 与实际消费分支一起裁定；本批不得猜一个替代名再次迁移。

这些决定来自当前源码读取；CodeGraph 本次排队超时，使用定向文件读取补充。
此处未声称 Application 已全模块审计。

## 执行结果

- `--advisory` 已接入脚本；CI 步骤改为 `Report naming candidates` 并追加该参数；AGENTS 参考命令同步。
- `python -m pytest tools/tests/test_check_naming_budget.py -q`：18 passed，退出码 0。
- `python tools/check_naming_budget.py --root . --advisory engine/application`：退出码 0；`total=5, namespace-echo=5`。
- `git diff --check`：退出码 0。CI 仅该命名步骤变化；`tools/naming_budget_baseline.txt` 与 allowlist 无 diff。
- 日志：`build/verification/maintenance-naming/`。未提交。Application 审计不在本批。

## Codex 复核

实际检查了脚本、测试和 CI diff：advisory 在读取 baseline 前返回；使用原扫描结果，
未捕获扫描异常；输出最多十条；互斥参数由 argparse 拒绝。CI 只更改命名步骤，
baseline/allowlist 无修改。结论：本批通过代码复核，可以进入 Application 审计。
已有 pytest 日志记录 18 passed（0.13 秒），本轮复用执行证据，未重新运行测试或构建。
此结论只覆盖本批，不代表整个治理文档或 Application 代码已验收；未提交。
