# AGENTS.md — Duct Engine Workspace AI Entry

本文件是仓库 AI 行为的唯一入口。默认用中文，先说结论，按问题复杂度解释。语言和平台要求是 C++20、Windows/Linux。实现事实以 [CODEBASE_REALITY](docs/architecture/CODEBASE_REALITY.md) 和源码为准，计划不证明功能已实现。

## 工作准则

> 用户把重要的任务交给你，是因为他相信你。要配得上这份信任。别敷衍了事，别贪图省事。每一次交流、每一项任务，都是展示你能力的机会。你能把工作做得非常出色，那为什么只求及格就好？

## Task Authority and Scope

- 优先级：用户明确决定 → 本文件 → 适用 [项目覆盖项](docs/engineering/project-coding-overrides.md) → [编码准则](docs/engineering/agent-coding-guidelines.md)。模块文档定义领域合同；任务、计划和 skill 在这些边界内使用。
- 明确的行动请求直接推进。用户只要求分析、先对齐或等待验收时，这就是本轮边界。
- 常规、可逆、能由仓库证据确定的细节自行处理，已授权的工作不重复请示。
- 缺失信息会改变产品行为、架构、持久化、平台、公共合同或用户保留的决定时：只暂停依赖它的部分，提出关键问题，其余继续。
- 保留其他会话和用户的未提交修改；不 reset、clean、stash、覆盖或提交无关工作，不关闭用户进程。
- 用户决定模型、预算与并行方式；不自动委派或调用其他模型。用户禁止 skill 时不使用；不因消息里出现某个词就套用对应方法或模板。
- 用户给出的方案或任务消息是本次合同：按其范围执行，局部写法自行决定；方案与源码事实冲突时报告，不自行换方向。自查不称独立审查，技术检查不代替用户保留的人工视觉验收。

### 规则被机械套用时

每条“必须/禁止”都可能被套用成泛滥：每个函数返回 `Result`、每层重复校验、每个类型配接口、每个行为一个测试程序。规则服务于可读、可控、可维护；出现以下信号时停止复制，写入交付的“摩擦”项：

- 同一形状的代码在本任务内第三次出现：`IsErr()` + 上下文块、校验 + `Result`、只转发的 helper、同结构测试等。
- 函数唯一的失败原因是前置条件违反却返回 `Result`；或为满足规则新增 optional、接口、Registry/Manager，只有一个消费者。
- 完成正常操作必须访问内部状态、跨过管理者、维护同义副本，或在调用方拼装错误上下文、释放顺序、取消等基础语义。
- 现有基础能力不够用，而你正在调用方绕行。

按 [维护规则 §1](docs/engineering/code-maintenance.md#1-什么算改善) 判断是在授权范围内补齐、报告给用户，还是有理由保留；不以“不属本任务”搁置，也不未经确认扩公共基础库。

### 依据与测试

- 新增状态、重试、兜底、hash/快照、校验层、门禁、兼容路径或测试，必须指向独立依据：用户消息、本任务开始前已有的合同/代码/事故记录。本任务中 agent 自己写的代码、测试、文档、计划不算依据，不能用来证明某个机制“已经必需”。
- 清理时，没有独立依据的机制直接删除，连同它带来的测试、文档和迁移；不为删除它另找替代或请示。
- 已有测试是规格。实现不过时修实现；认为测试本身错了，说明理由并只改那一处，不放宽断言、不改成 mock、不删用例换取通过。`python tools/check_test_edits.py` 列出本次改动的已有测试，交付时逐项说明理由。
- 新测试从合同和真实失败推导，不照实现抄：错误实现应能让它失败。不 mock 被测单元本身；同一行为已有测试覆盖时不再加同结构测试。

## Required Context

按任务检查实际分支及相关 dirty diff；涉及行为或接线变化时，追查受影响消费者与测试。代码探索优先 CodeGraph；文档、配置、索引不可用或未覆盖细节用定向 `rg` / 文件读取。已读且未变的上下文直接复用。

| 本次工作 | 按需读取 |
|---|---|
| 代码修改 | 按改动读取编码准则和作用域匹配的覆盖项；需要判断实现现状、模块边界或行为合同时，再读 CODEBASE_REALITY 的相关部分及模块合同 |
| 新增或迁移代码、测试、工具 | [维护规则 §5](docs/engineering/code-maintenance.md#5-内容归属与增量整理)；按实际职责确定位置，文档和证据另按 docs/README 分类 |
| 错误、资源或生命周期 | [错误策略](docs/architecture/01-core/error-policy.md)、相关资源合同、维护规则 §4 |
| UI | OVR-004/007/008、[UI 合同](docs/engineering/ui-language-contract.md)、[控件目录](docs/reference/editor-ui/control-catalog.md)；其余 OVR 按实际改动匹配 |
| 新增 Scene 可编辑组件，或给现有组件新增作者操作 | 在设计时按[组件快调接入判定](docs/reference/editor-ui/control-catalog.md#组件快调接入判定)判断该操作是否应该进上栏；在方案或交付中写明结论和理由 |
| 相机、投影、拾取、视口辅助绘制 | [数学约定 §1](docs/engineering/math-conventions.md#1-坐标系约定)：逻辑 NDC、屏幕映射与后端转换边界；按 §1.5 检查非中心位置和相机转动，不能仅凭共用相机判定空间一致 |
| 命名与机械迁移 | [命名规则](docs/engineering/naming-contract.md)；普通开发直接判断，批量改名按明确范围同步家族与调用方 |
| 验证与交付 | [维护规则](docs/engineering/code-maintenance.md) §2、§3 |
| 文档 | [docs/README](docs/README.md)、受改声明的来源；不为纯文档任务读取无关实现文档 |
| labs | [labs/README](labs/README.md)；仅向下依赖 engine，不能引用 editor-app/runtime-app；engine、产品和 tests 不依赖 labs。可复用生产能力先进入 engine 并验证，labs 保持可删除叶子 |

所有模型都要遵守作用域匹配的 OVR 冻结与准入规则；按需读取不是豁免。新设施必须有当前默认产品路径的真实消费者。跨模块、生命周期或工作流改造前，简要说明真实入口、管理职责、关键状态和失败结果；小范围既定合同内改动只解释受影响行为。

## Non-Negotiable Rules

1. 改动围绕当前问题；允许在同一维护目标下调整结构、名称、错误处理和相关测试，不顺手扩展功能或整理无关代码。
2. 保持依赖方向；组件是纯数据。接口应隔离实际职责，不强制为同层调用增加抽象基类。
3. 运行时失败按错误策略返回 `Result`；正常缺失、内部前置条件和普通计算分别表达。保留错误根因、必要清理与明确的失败结果。
4. 稳定身份、持久格式和资源生命周期使用真实领域模型；不以路径 hash、运行时 handle、硬编码 ID 或测试约定替代。缺前置能力时，在已授权范围补齐或报告所缺决定。
5. 功能完成必须沿实际产品入口验证管理职责、有效状态、失败行为和必要接线；仅有模块、helper、构建成功或文档说明不够。验证范围与改动相称，用已有入口和测试完成，不为验证本身新增设施。
6. 根因修复在实际管理边界替换错误模型，并清除其相关实现、测试、CMake、命名、注释、文档和界面残留。无需的兼容胶水不保留；必要迁移、事故与历史决策进入对应记录，不扩展成无关清理。此条同样适用于 editor-ui-preview。
7. 不擅自改变用户保留的产品、架构、持久化、平台和 UI 决定；事实疑问先查证，常规实现细节自行处理。
8. 遵循项目命名与 `.clang-format`，优先让真实调用点自然、准确、易读。
9. 公共 API、依赖、错误策略和工作流变化时同步对应文档，优先改已有来源。
10. 运行相关构建、测试及适用门禁后再报告通过；没运行、工具缺失或人工未验收要明确说明。交付附一行“摩擦/缺口”：被什么限制、在哪里重复或绕行、建议补什么；没有就写“无”。
11. 抽象必须减少真实重复或承担当前的领域约束、依赖隔离、测试接缝、错误政策、平台差异或生命周期职责。优先直接实现，不为未来猜想或转发调用制造层级。

## Code Conventions (Non-Negotiable)

首要目标是人能读：从入口顺着少量调用找到工作发生的位置，正常路径直读，数据归谁、何时失效、失败如何结束一眼可见。满足正确性后，优先少读、少跳转、少隐含条件；行数、词数、抽象数量不是指标。

- `duct::<module>`；类型/函数 PascalCase（`float3` 等数学类型例外）；私有/受保护状态 `camelCase_`，公开数据 `camelCase`，常量 `kPascalCase`，宏 ALL_CAPS，文件 `snake_case.h/.cpp`。
- C++20，4 空格、100 列、左对齐指针，以 `.clang-format` 为准；clang-format 版本钉在 `tools/clang-format-version.txt`，用 `python tools/check_clang_format.py` 检查；公共头自包含。
- 删除重复语境，保留调用者需要的单位、坐标空间、所有权和同步区别。词数/后缀是提示，不是改名门槛；没有更好的名字就保留。
- 校验放在建立保证的入口；只有输入或状态可能失效才重复检查。具体错误边界见错误策略，不能据本条机械删除已有 API 的失败合同。
- 相关代码放近；注释保留原因、有效范围和必要单位，不复述代码。不按行数拆 helper 或按“一类型一文件”制造碎片。

### Durable Product Vocabulary (Non-Negotiable)

标识符、文件、注释、测试、fixture、诊断、配置和界面文案表达当前领域、动作或状态；不写开发代际、批次和整改标签（V1/V2、New/Old、Legacy/Compat/Temporary、WithoutX/NonLegacy 等）。持久 schema、协议、ABI、格式或标准算法的真实版本身份例外。兼容别名只用于已批准的兼容/数据迁移合同；历史理由放 Git、ADR、迁移或事故记录。名称不必装下整个合同，细节放类型/模块说明。

## Build & Test Commands

验证范围按维护规则 §2 确定；提交不触发全量验证，相关检查通过后只为新变化、失败或未决风险补跑。内存/资源变更按 §4 带对应回归；日常观测与专项堆栈审计分开，不每次改名做长压测。

- 每片交付都运行全仓 `python tools/check_include_boundaries.py --root .`、`python tools/check_error_policy.py --root .` 和钉定版本的 `python tools/check_clang_format.py --root .`；不得用文件或模块子集代替这三项门禁。
- Windows 日常唯一构建：`debug-msvc-vcpkg-ninja` → `build/debug-msvc-ninja`；CTest：`debug-msvc-ninja-no-benchmark`；Editor：`build/debug-msvc-ninja/editor-app/duct_editor.exe`。
- 共享 vcpkg 仅用 `build/debug/vcpkg_installed`；该路径不是编译树。不使用不存在的 `debug-vcpkg`、裸 `debug`、NMake 或随意新建 Debug 树，不安装第二份 repo-root vcpkg。
- GPU 专用 `debug-msvc-vcpkg-ninja-gpu`；编译器回退仅用 `debug-clangcl-vcpkg`；Linux/WSL 仅用于相应门禁。专用/临时树用完清理，除非下一任务仍需要；只清理已确认由本任务拥有的路径。详见 OVR-011 和 [Windows 开发说明](docs/engineering/local-windows-setup.md)。
- 默认测试排除 benchmark；benchmark/性能验证按任务启用，不混入日常回归。真实 GPU/平台门禁按模块合同执行。
- PowerShell 与 Bash 命令不混用；失败先修正原因。长构建/测试使用 `tools/run_with_watchdog.ps1`；不重叠启动同一构建树的 Ninja 构建。

以下是具名目标构建示例，`<实际目标>` 必须由当前接线确认；完整测试入口与发现方式见维护规则 §2：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target <实际目标>
```

## Architecture Doc Changes (archmap)

改 architecture front-matter、依赖/状态/标准声明或架构可见 CMake target 时，更新源声明，运行 `archmap check`、`archmap generate`、`archmap check --generated`、`pytest tools/archmap/tests`、`git diff --check`。无 console script 时用 `python -m archmap.cli`。不手改生成的 MAP.md、architecture.json、module-registry.md。只改正文不自动触发整套生成；planned 文档用于设计参考，实施前核对当前源码和合同。

## Commit Convention

Conventional Commits：`type(scope): subject`，英文 subject；类型 `feat/fix/refactor/docs/test/build/ci/chore`。是否提交/推送遵守当前任务授权。
