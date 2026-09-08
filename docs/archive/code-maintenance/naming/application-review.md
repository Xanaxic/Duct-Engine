# Application 改名批次复核

> 已归档：Application 命名试点已随 ca4fbdf6 提交；以下保留当时交付与复核记录，不再执行。

2026-09-08。结论：本批纯改名可以提交；不要求补跑此前被中断的全量构建或全套 CTest。本结论只覆盖 Application 执行表及配套检查器修复，不代表全仓治理完成。当前尚未提交。

## 已核对的证据

- 起点：`ccd4f472dfa1e76dcc7596bad5c2be809ed1dff3`。
- 映射：23 个标识符、5 个文件移动。复核者独立计算 HEAD 经执行表替换后的文本，与 57 个源码、测试、CMake、文档文件对照，未发现表外内容变化；只统一 Git LF/工作树 CRLF。
- 检查器 diff：去掉删除全部空白的比较方式，补字符串空白、注释换行、映射目标缺失及级联替换负例。两份工具源码的当前 hash 与执行者 22 项测试通过时一致，没有重跑。
- 执行者记录：9 个 Application 单元测试程序、138 项通过、0 失败。复核者读取具体程序结果，没有重跑。基线从 1809 减至 1787，新增 0、删除 22。
- 本轮新增核对：`ctest --test-dir build/debug-msvc-ninja/tests/unit/application -N` 成功，发现 138 项，包含 `duct_test_window_resize_coalescer`。
- 本轮对每日构建目录执行 `ninja -n duct_editor`：只列例行图标校验，没有 C++ 编译或链接任务。MSVC wrapper 的同目标 dry-run 结果一致。不需要重新构建 Editor。
- 架构文档三份 front-matter 均未变化；`duct_application` 架构登记 target 未变化；测试 target 改名没有出现在架构登记或生成数据中。

## 验证边界更正

原交接文件要求无 `--target` 的全量构建及全套 CTest，范围过宽。本收尾记录取代其对本批的全量验证要求，不要求执行者继续补跑。

已有成功证据保留。源码未变化时不重复执行同一验证。测试发现只进入本模块目录，不从仓库根目录触发无关 GPU 测试程序发现。

以后同类执行任务必须预先列出构建 target 与测试范围，不能用“相关测试”或“保险起见全量”代替明确清单。工具修改只触发工具测试；纯改名以映射核对、直接消费者编译证据和该模块测试为边界。逻辑、所有权、生命周期修改另列行为验证，不混入纯改名批次。

## 未完成命令与事实限制

- 执行者此前全量构建在 723/800 步附近被 30 分钟 watchdog 中断，并报告后续锁文件故障；全局 CTest discovery 在 Vulkan 测试可执行文件超时。两者不记录为成功，也不以此认定本批改名错误。
- 本轮曾启动 archmap 检查序列；首项耗时异常且尚未完成时停止了本任务自己的进程，后续 generate/generated-check/pytest 未执行。重新核对本批未修改模块 front-matter、架构登记 target 或生成事实后，将该序列排除出本批必要门槛。没有将中断检查写成通过，没有修改生成文件。
- 本轮没有运行引擎构建、重复单元测试、GPU、Linux 或人工视觉验收。未启用的 labs 消费者由映射核对覆盖，本轮不声称这些可执行文件经过构建。
- 检查器的绿色结果不是任意重构的行为等价证明；本结论还依赖执行表、实际 diff 和限定字面量审查。

完整日志：`build/verification/application-naming/`。执行者结果在 `99-report.txt`；本轮结果在 `review-editor-direct-dry-run.txt`、`review-editor-dry-run.txt`、`review-application-direct-discovery.txt`、`review-application-discovery.txt`、`review-archmap-scope.txt`。未运行命令不得继承旧日志为新证据。

本轮没有提交、推送、启动下一模块整理或制定全仓新规则。
