# Application 命名整理执行任务

> 已归档：Application 命名试点已随 ca4fbdf6 提交；以下保留当时交付与复核记录，不再执行。

状态：交给执行 Agent 的任务，尚未执行。2026-09-08 核对：HEAD 为 `ccd4f472`，命名规则与工具已提交，`docs/plans/naming/` 尚未提交。执行时重新核对；不得覆盖其他任务改动。

## 任务与交付

执行 `docs/archive/code-maintenance/naming/application-execution.tsv` 中的 23 个标识符、5 个文件改名。`application.tsv` 是 Fable 原表，保留供对照，不参与替换。这是全仓整理的第一批，不是全仓完成证明。保持算法、资源所有权、错误处理、帧顺序和产品行为不变。

本任务替代聊天中粘贴的执行命令。阅读当前 AGENTS.md、编码 overrides、naming-contract 和 TSV 注释。本文件明确允许先修复改名工具、补其测试和建立本批执行记录；其他改动不得扩展。

不得 commit、push、reset、clean，不得使用额度重置卡，不使用 `git add -A`。不打断其他 Agent 的内存排查，不启动重叠构建。完整日志存入 `build/verification/application-naming/`，聊天只输出统计和错误片段。

## 先完成工具修复，再改 C++

允许修改 `tools/check_rename_only_diff.py` 和对应测试；不修改命名政策、预算、例外名单。这是独立的准备步骤，记录其 patch 和文件 hash。

当前检查器的 `normalize()` 删除全部空白，会把字符串内容变化、行注释吞掉下一行代码当作等价。先增加失败测试：

- 合法符号改名之外，`"a b"` 变成 `"ab"`，必须拒绝。
- 合法符号改名之外，移动换行让 `//` 吞掉下一条语句，必须拒绝。
- 旧文件列入文件映射但被删后没有对应目标文件，必须拒绝。
- 一次替换必须同时映射，不允许 A→B、B→C 将原 A 连续改成 C。

本批采用简单严格的检查方式：按批准映射计算期望文本，逐字符比较实际文本，不忽略空白。读写须保留原换行；读取 Git 基线时也须保留原换行。相应调整原来允许任意 reformatting 的测试。不要为本批发明 C++ 解析器。

因此本批不运行整文件 clang-format：仅替换名称，不改变其他格式。以后格式整理另开批次，不能混进这次等价改名。

运行：

```powershell
python -m pytest tools/tests/test_check_rename_only_diff.py tools/tests/test_check_naming_budget.py -q
```

先证明旧检查器在新增负例上失败，再证明修复后通过。记录真实退出码。若检查器仍无法拒绝上述负例，停止改名，不以现有绿色测试代替。

## 改名前清点

1. 记录完整起始 SHA、工作树状态、TSV 的 SHA-256；记录准备步骤和计划文件的准确路径与 hash，后续只将这些文件视为准备改动。不要把已有用户改动塞进 `--allow`。
2. 对每个标识符记录声明位置、所属 namespace/类型和全部引用。全词同名不等于同一符号；不同 owner 的同名符号不得直接全仓替换。
3. 确认 5 个源文件存在、目标路径不存在；检查 include、仅文件名形式的 CMake 源列表，以及测试 target 引用。
4. 分类字符串命中。只批准 TSV 已列出的 `AppSceneRenderPathAdapter` 日志类别/debug name；新增持久化 key、配置、shader 入口、外部符号不能按普通标识符修改。
5. 执行表已修正原表两项：`LabOrTestFrameServices → LabTestFrameServices`，保留 lab/test 两种用途；`MountEngineResourcesAndRegisterBuiltinAssets → InitializeEngineResources`，表达实际 mount/register 初始化整体，参数保留 VFS、AssetRegistry 和 root。已检查当前 C++ 范围无新名字冲突。执行者按此落实，不另取名字；实现行为不变。其余 21 行沿用原表，仍须完成上述引用和字面量前检。

## 执行范围和方法

允许更新：`engine/`、`editor-app/`、`runtime-app/`、`tests/`、`labs/`、`shaders/` 的实际引用，各级 CMakeLists.txt/相关 .cmake，以及当前架构文档和活动文档中的引用。

不改：`docs/archive/`、`docs/plans/evidence/`、已接受 ADR、本任务及原始 TSV、第三方代码、构建目录中的产物。架构生成文件只通过 archmap 生成。

使用 PowerShell。可将 Python 脚本放入本批 build/verification 目录后执行，不使用 Bash 的 `python - <<'EOF'`。替换脚本必须满足：

- 使用明确文件列表；`rg` 输出用 `-0` 或逐行读取，不能用 `.split()` 拆路径。
- 候选文件同时搜索旧标识符、旧完整路径和旧文件名；仅写着 `app_scene_render_path_adapter.cpp` 的 CMake 列表也必须找到。
- 用 `open(path, encoding="utf-8", newline="")` 保留换行；当前 Python 3.11 不支持 `Path.read_text(newline=...)`。
- 标识符使用一次联合匹配完成替换，禁止顺序替换产生级联。
- 执行前列出变更计划；执行后按相同批准规则从基线独立计算期望文件，检查内容和文件集合，不能只检查还有没有旧名字。
- `rg` 退出 1 表示无匹配；大于 1 是搜索错误，不能把错误当作无匹配。

执行表中的文件移动用 `git mv`，随后同步引用。不得修算法、顺手清理错误处理、调整声明顺序或改注释措辞。旧标识符在注释中的等价替换属于范围内。

## 验证与收尾

所有命令检查退出码。构建失败先区分漏改引用与原有故障；仅修表内漏改。无法由表解释的错误停止相应批次，保留工作树与日志。

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --parallel 2
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark -N
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error
python tools/check_naming_budget.py --root . --write-baseline
python tools/check_naming_budget.py --root .
python tools/check_include_boundaries.py --root .
python tools/check_error_policy.py --root .
git diff --check
```

额外验收：

- 运行修复后的 rename checker，显式传起始 SHA、执行表和准确准备文件名单。allowed 文件逐一核对之前记录的 hash；不是免审区。
- 核对基线的 `(category, identifier)` 集合只能减少，不能新增。`git diff --stat` 不能证明这一点。若生成器更新剩余条目的定位行号，应单独列明；不能把行号变化当成新债务。
- CTest discovery 中改名后的测试 target/case 必须存在，enabled 数量不能因改名减少；不能只看总退出码。
- 原名字扫描排除两张表、交接文件、历史证据与 ADR。其他命中逐项解释，不能用排除整个模块消除结果。
- CMake target/架构事实变化时，运行 `archmap check`、`archmap generate`、`archmap check --generated` 和 archmap pytest；无命令入口时使用仓库模块入口。生成物不必是文本替换，必须单独由生成器结果验证，不能为过 rename checker 手改生成物。
- `archmap check --generated` 若受未提交文件限制，准确记录退出原因；不提交、不伪报通过。不要为了获得绿色结果扩大权限。
- 不声称运行了 GPU、Linux 或人工验收。纯改名不沿用旧证据数量冒充本轮运行；如发现修改触及这些行为，停止并报告范围变化。

交付一份短报告，包含：

1. 起始 SHA、实际执行的映射、完成/待裁决项、文件数量。
2. 实际 diff 和准备工具 patch 的路径。
3. 命令、退出码、测试数、失败/skip 数。
4. 独立期望文本检查结果、字面量清单、基线集合差异。
5. 失败、未运行项和日志路径。

原始日志留在磁盘，不粘贴整段构建输出。不自行删除原始 TSV，不提交。复核必须查看实际 diff 与上述证据，不能只凭几项绿色摘要批准。

## 后续全仓批次

本批复核后继续按模块生成执行表，覆盖全部项目自有代码，保留已完成/待执行/需设计裁决清单。每张表必须有声明、调用者、冲突与字面量检查，不只列旧名新名。

命名、错误传播简化、局部控制流整理分别成批；所有权、状态机和接口合并单列设计批次。执行者可以调查和生成候选表，但未审定的表不能自动应用。全仓目标不变，不以 Application 改完宣称代码治理完成。
