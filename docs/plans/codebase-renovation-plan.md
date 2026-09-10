# Duct Engine 仓库翻新方案

记录日期：2026-09-09。

状态：**开发规则已重写；Result 首批能力升级和代表性调用迁移已完成并验证。内存基线、布局试点与后续结构翻新尚未开始。**

本文由用户明确要求保存，用于对话压缩和跨会话接续。它记录目标、当前证据、建议路线、未定合同和进度，不把助手的建议或用户转贴的第三方意见自动转成已批准决定。

## 1. 接续时先读这里

- 用户已经明确：仓库需要翻新，目标是去掉妨碍人阅读和维护的 AI 式冗余，不能只停留在命名整理。
- 用户追加明确需求：**内存监控纳入日常开发；本轮维护性处理还要覆盖已有内存泄漏的挖掘，以及防止未来开发引入内存问题。需要认真设计，不能只加一句检查要求。** 具体设计见第 11 节；监控与排查尚未实施。
- 用户要求：**本轮及后续这项规则制定工作不使用任何 skill。直接理解仓库、读取代码、形成判断。** 助手此前使用过 `duct-engine-plan`，用户明确否定该做法；不得因为恢复上下文再次启用它或其他 skill。
- 其他会话可能同时工作；执行前重新核对工作树，不覆盖、撤销、暂存搬走或擅自提交其修改。本次 Result 开工前工作树干净，本任务未操作其他会话。
- 用户先要求保存方案，随后追加内存设计，并明确授权先重写开发规则：GPT-6 负责判断时减少流程束缚，Grok 等按方案执行时保留明确约束。规则批次当时仅修改规则。随后用户明确授权首个代码任务：升级 Result，见 §5.2.1；未授权提交、推送或自动开始后续批次。
- 内存设计与实施进度继续更新本文件；尚未启动长期监控或修改 CI。Result 批次包含代表性产品调用修改；文末另记了其他会话此前提交讨论稿的事实。
- 不再另建同内容的“规则草案”“翻新交接”“审查证据”文件。后续讨论和进度在本文更新；正式规则落到已有规则文件。
- [现有可维护性整改计划](codebase-maintainability-plan.md)正在承载另一项命名工作。本文承载结构、错误处理和日常开发规则的翻新，不改写该会话的执行状态，也不成为其命名映射来源。
- 接续位置：Result 纯传播原清单 **B1～B8 全部验收，8/8**，累计转换 **423 处**（含 DGUI 试点 12 处）、按规则保留 **20 处**。当前 HEAD `133f33bd`。组合迁移 **140/140 已施工并完成代码复核**；Codex 修正了批准表导致的 3 处 residency 上传失败分支丢失，复现 3 项失败后恢复清理，相关 56 项回归通过，见 §16.11。6 个 labs 修改文件通过 MSVC 语法/类型检查，未链接或运行；GPU 未实跑。11 保留与 287 `needs_evidence` 不变，全仓盘点仍未闭合。未提交、未推送。下一步只补 287 条既有定位的语义证据，不重扫全仓、不构建；内存基线与布局试点尚未开始。

## 2. 目标与成功标准

用户指出的主要问题是：命名冗长、规则诱导 Result 滥用、Result 使用能力不足、代码和治理流程都有明显的 AI 冗余，规模已经大到影响人的接手能力。

目标是让维护者更容易理解和修改代码：

1. 从产品入口沿少量必要调用就能找到真正做事的位置。
2. 正常路径容易辨认，不被重复校验、取值、传播、转换和转发淹没。
3. 修改一个行为时，需要同步修改的无关位置更少。
4. 状态与资源的管理职责明确，减少半初始化状态和同义状态副本。
5. 名称自然且准确，不要求读者辨认一串共同前缀之后的细微差别。
6. 验证能发现行为、生命周期和失败路径的错误，交付材料与实际风险相称。
7. 日常开发能及时看到异常内存增长；与生命周期有关的变更有可重复的释放与增长回归，已发现的内存问题在真实管理边界修复并防止复发。

不以改名数量、删除行数、文件长度、接口数量、扫描分数或文档比例作为完成标准。不要为了让统计好看删除必要边界，也不要只靠原则正确就保留读起来困难的实现。

## 3. 已核实事实与证据边界

### 3.1 当前工作区

- 路径：`D:\project\Duct Engine`。
- 记录时分支：`main`。
- 记录时 HEAD：`79361bd030d33d2e6cd1a0f57c7377733a46bcbc`。
- 保存本文前，`git status --porcelain` 返回 503 个状态条目；这是包括其他会话工作的瞬时记录，不是本任务修改数。
- 该 HEAD 不能代表全部当前源码，因为大量修改尚未提交。后续执行必须重新查看相关路径的真实状态。
- 本轮检查使用 CodeGraph 与针对性的文件读取，没有修改产品代码，没有运行构建、CTest、GPU 或人工 UI 验收。

### 3.2 关键代码和规则

| 已核实内容 | 来源 | 对方案的影响 |
|---|---|---|
| `ResolveProjectManagerTemplatePreviewHeight(float)` 检查有限值和正数后，只返回宽度除以固定比例，返回类型为 `Result<float>` | [布局实现](../../engine/ui/editor_surfaces/project_manager_surface_layout.cpp)，本轮读取时约 350 行 | 适合追踪输入保证、移除内部重复校验的第一个样本；还不能仅凭函数体确定全部调用者都保证有效输入 |
| `SideDelta` 检查非有限 delta，并对 Left/Right 之外的 edge 返回错误 | [工作区状态实现](../../editor-app/app/workspace/editor_workspace_session.cpp)，约 501 行 | 要追踪 edge 和 delta 的来源，判断入口验证与内部前置条件，不直接批量改成 assert |
| `Canvas::AddRectFilled` 调用 `ValidateActiveCanvas`，后者检查活动帧、原生上下文/窗口、帧序号、绑定窗口和绘制目标 | [Canvas 实现](../../engine/ui/dgui/dgui_canvas.cpp)，约 364、660 行 | 普通绘图 API 可向 `void` 收缩，但必须先解决 Canvas 有效作用域；仅在 BeginFrame 检查一次不足以覆盖窗口/目标切换 |
| Result 原有传播、错误链和消费检查；本批新增 `Map`、`AndThen`、`UnwrapOr` 及宏的可选上下文 | [Result 实现](../../engine/core/error/result.h) | 组合与上下文能力已补齐；不必要 Result 的使用边界迁移仍待试点 |
| 错误策略已经区分 Programmer error 与 Runtime failure；同时明确列出不提供 `UnwrapOr / UnwrapOrElse` | [错误策略](../architecture/01-core/error-policy.md)，约 47、129 行 | 需要落实并澄清边界，修改过宽的默认值禁令，而非仅在 AGENTS 再加一句相似规则 |
| UI 合同描述 theme、DGUI primitive、editor recipe、surface composition 的职责，并保留 ImGui backend 等基础边界 | [UI 表达层合同](../engineering/ui-language-contract.md)，约 31 行 | 不能把几个目录直接视为互斥 UI 系统；应查重复实现和重复状态管理 |
| 当前命名合同已经将词数作为提示、采用 advisory，并要求看真实调用点 | [命名合同](../engineering/naming-contract.md) | 不需要再发明四词硬门槛；要减少治理开销并执行现有合理取舍 |

以上行号只用于定位本轮样本，其他会话修改后可能变化。后续以当前符号和实际源码为准。

### 3.3 尚未完成的调查

第三方评论中的全仓统计和比例未在本轮独立复核，包括：接口的生产实现数量、Intent 数量、文件粒度分布、测试程序数量、手写错误传播的构成、错误消息断言数量、堆快照规模和构建耗时。

这些数字可以作为调查线索，不能直接作为删除接口、合并测试、迁移目录或扩大 Result API 的依据。尤其：

- `duct_add_gtest` 文本出现次数不直接等于最终独立测试程序数量。
- `IsErr()` 次数不能证明其中绝大多数只是补充上下文。
- 文件位于 `engine/` 或 namespace 含 `editor`，不能单独证明错误依赖。
- 文件很大、接口只有一个实现、类型带 Registry/Context 后缀，均不是直接删除依据。
- 历史测试通过次数、其他会话验证和文档中的阶段状态，不是本次翻新已通过验证的证据。

## 4. 已落地的日常开发规则

用户已授权规则重写。本节的日常原则及按职责分流已写入正式文件；它不代表后续 API/结构方案全部批准或模型行为效果已验证。

### 4.1 六条核心规则

1. **优先写直白的实现。** 能在当前函数清楚表达的逻辑，不为形式完整增加接口、对象、上下文或转发层。
2. **抽象解决已经出现的问题。** 复用、依赖隔离、资源管理和重要测试可以构成理由；仅有未来可能性不构成理由。
3. **正常路径应容易辨认。** 校验、转换和错误传播不无理由地逐层重复；条件需要重新验证时，必须有状态失效或信任边界的实际原因。
4. **名称只表达调用者需要知道的信息。** 删除重复上下文，保留单位、坐标空间、所有权和同步区别，不设词数硬门槛，不靠缩写凑预算。
5. **相关代码放在一起。** 不按“一种类型一个文件”拆碎，也不把一个产品区域全部行为塞入同一个文件；按真实职责组织。
6. **默认交付是代码、简短说明和相关验证。** 普通维护不要求另写计划、逐项裁定表、审查 JSON 或证据包。确实影响长期合同的决定保留在相应文档中。

应增加明确取舍：满足当前正确性要求后，优先选择让维护者少读、少跳转、少记忆隐含条件的实现。增加的复杂度必须有当前收益。

### 4.2 规则文件怎样处理

- [AGENTS.md](../../AGENTS.md)：保留协作方式、基本编码约定、关键工程边界和必要构建入口。减少重复修辞、重复条款和不分任务大小的流程要求。
- [编码指南](../engineering/agent-coding-guidelines.md)：同步修正“可失败”“缺失”“默认值”“包装与抽象”的表达，与入口规则一致。
- [错误策略](../architecture/01-core/error-policy.md)：明确 Result、正常缺失、程序错误和默认值处理的边界；随 Result 实现更新真实 API 合同。
- [维护规则](../engineering/code-maintenance.md)：保留按影响选择验证的要求，去除普通维护不需要的固定账本和交付手续。
- 内存要求随规则替换一起落地：日常具备轻量观测，资源与生命周期变更运行对应重复操作和失败清理测试；完整堆栈采集按需启用。具体方法见第 11 节，不要求每次改名都跑完整泄漏审计。
- [命名合同](../engineering/naming-contract.md)：保留调用点语义与 advisory，后续模块翻新不机械套用逐标识符迁移流程。
- [项目覆盖规则](../engineering/project-coding-overrides.md)：只处理与本次规则替换直接冲突的条款。不能借减量擅自取消用户的视觉裁决、持久化、平台和资源约束。

执行方式是替换并消除冲突，不是把六条再叠到现有规则之后。文件长度可以作为阅读负担提示，不承诺机械压成 60 行。模块细节回到已有对应文档，不再新建另一套规范体系。

### 4.3 GPT-6 与执行模型的分工落地（2026-09-09）

用户明确提出：很多细约束用于 Grok 等执行模型；GPT-6 承担判断时应减少流程负担，但受成本限制不能把所有工作都交给 GPT-6。本次不使用 skill，不调用其他模型，不修改任何模型配置。

已落实的规则：

- 根 AGENTS 说明常用分工与任务指定优先：GPT-6 可负责判断/设计/复杂修复/验收，Grok 等执行已定方案；用户可以改分工。模型名不使执行者获得改合同权，也不自动触发委派。
- 负责判断时提供目标、约束、证据与完成标准，方法自主；取消每个任务都写计划、逐项命名表、固定交接表和统一十分钟停测的要求。
- 按方案执行必须读维护规则 §3：起点/允许范围、固定决定、步骤、实现裁量、验证/预算、停止条件、交付/验收。普通任务消息或已有计划即可承载，不额外强制建文件。
- 执行者必须核对现实、保留失败清理/资源/持久合同、保护已有修改、确认测试非零并报告实际结果。发生改约需求交回判断者，不用“简化”掩盖范围变化。
- OVR 的架构、UI、身份、平台和准入合同继续适用；增加范围索引，避免把不相关条目的流程搬进当前任务。
- 只对明确的 rename-only 施工保留逐项映射/等价检查；已授权模块翻新可同时处理结构、名称、错误处理和测试。
- 默认值的通用政策已修正；现有 Result 方法清单仍按实现记录。Canvas 生命周期、目录归属等后续改变不在此次实现中。
- 日常内存要求已写入维护规则，但基线、监控接入与专项排查尚未运行。后续测试真实验证这些要求，不把规则文本当完成证据。

官方依据在 2026-09-09 查阅：[OpenAI GPT-6 Astra 提示指南](https://developers.openai.com/api/docs/guides/latest-model#prompting-best-practices)。官方指出模型更敏感于 AGENTS/skill、可能出现额外澄清与超出小任务需求的验证，建议明确优先级、持续推进和测试范围；并未建议取消工程合同。将“判断者轻流程、执行者明确施工合同”应用到 Grok 是本项目的工作设计，不是 OpenAI 对 Grok 的实测结论。

本次验证仅限规则文本：链接/锚点、保留合同、跨文件一致性、diff 与架构 front-matter 未改变；没有跨模型 A/B 试验。后续用实际的局部修改、严格映射施工和资源改动观察是否减少无用停顿/越界，并在本文记录真实偏差，不预先宣称质量或 token 成本已经改善。

### 4.4 局部任务暴露基础设施不足时（2026-09-09）

用户指出：Agent 常因“不属于任务范围”忽略基础设施不足，导致局部实现完美、系统持续积累绕行。Result 只是例子，该要求适用于全部实际依赖。

用户进一步明确架构指挥也必须考虑这件事。规则已将其设为方案制定者的首要责任：制定架构和拆分任务前检查相关基础能否支撑完整需求，不能只等执行者反馈。共同缺口统一安排补齐位置、依赖顺序和验收，不拆成多个调用方补丁，也不因任务分小就让它无人负责。比较方案时考虑消费者维护与运行成本；组合验收检查实际接入。实施证据推翻前提时，由指挥者修订方案及受影响交接。

已补入根 AGENTS、编码准则与维护规则 §1/§3：

- 范围约束改动，不阻止调查和报告相关基础缺口。出现重复基础语义、绕过管理者、同义状态或持续转换/分配/同步负担时，检查实际基础 API 和代表性调用。
- 先区分已有能力未使用、合理领域差异和真正缺口；不把几行分支或单一消费者自动解释为要建通用框架。
- 能在授权范围内保持既有合同的最小共享补齐，由负责判断者直接纳入当前任务；超出范围或改变合同则明确提出前置工作。执行者不能自行扩展，但必须报告，不能继续堆本地补丁。
- 缺口必须有处理结果并写回现有任务：本批补齐、前置任务，或说明合理延后的条件；不能只留下“以后优化”。已有决定在条件未变时复用。
- 当前消费者必须使用补齐的能力，相关重复绕行要移除；检查既有消费者兼容性，不默认全仓迁移，也不保留破坏共同合同的遗漏。

本次仍只修改规则与方案，没有扩展 Result 或其他基础库。后续真实任务中观察这条规则是否及时发现系统性负担，避免它退化为每个小任务都要全仓分析的新流程。

### 4.5 规则复审：同一套规则要同时放开 SOTA、约束次级执行者（2026-09-09）

用户复审 e09a00b4 后指出：规则不能限制 Fable/GPT-6 这类模型，又要约束住 Grok 等执行模型；核心风险是规则被机械套用（Result 泛滥只是例子）而基础不足长期没人发现。本次复审做了四处修正，均是同一机制的不同入口：

- **角色由任务授予，不由模型名决定。** 原文“GPT-6 负责判断、Grok 执行”会让模型按自认能力选宽松路径。现改为：要求设计/取舍/审查/根因修复的任务自带判断权，给了方案/映射/步骤的是执行；未明确或不确定时默认按执行者工作，用户消息就是合同。同一个模型在不同任务里是不同角色。
- **“规则被机械套用时”成为根 AGENTS 的正式条目。** 列出四个具体红旗（同形状代码第三次出现、唯一失败是前置条件却返回 Result、单消费者的 optional/接口/Registry、调用方拼装基础语义或绕行），要求执行者停止复制并报告，判断者给出决定，验收者看 diff 的单调重复。这把“基础不足”从原则变成可触发的信号。
- **每次交付附一行“摩擦/缺口”。** 写进 Non-Negotiable Rule 10、DoD 与 §3.2/§3.3。单个执行者只看到一个实例，重复形状只有验收者跨批看得见；没有这一行，基础不足只会以“每批都通过”的形式消失。
- **执行者不确定时的默认。** 保留现有行为、取更小范围、`-N`/源码核实名字、同一疑问只问一次；不发明 target 名、测试名、路径或语义。交接表改为“必须能回答的七个问题”，小任务几行即可，减少判断者的仪式负担但不降低执行者拿到的信息。

编码准则 §6 同时补了“先回答函数因什么失败，再选返回形状”的三行决策和四个正反样本；根 AGENTS 的 Code Conventions 首句改为可读性目标，让“人能读”成为所有条款的解释依据。

未做：没有跨模型试验，没有修改 OVR 正文、错误策略与命名合同（它们与本次机制无冲突），没有扩展 Result。后续用真实任务的“摩擦/缺口”行是否产生有用信号来检验；若执行者普遍写“无”而验收仍发现重复形状，问题在红旗描述不够具体，改红旗而不是加禁令。

## 5. Result 整顿

这项工程包含两个交付，两者都要完成：让必要的 Result 好用，同时让不必要的 Result 退出正常路径。

### 5.1 使用边界

| 情况 | 建议表达 | 注意事项 |
|---|---|---|
| 满足前置条件即可完成的内部计算 | 直接返回值 | 前置条件必须在真实调用路径成立，不是靠一句注释假定 |
| 正常情况下允许不存在 | `optional` 或符合项目约定的查找接口 | 不把读取失败或损坏数据混成“未找到” |
| 调用者需要处理的运行时失败 | `Result` | 可由上层传播、拒绝操作或恢复，不要求当前函数能自行恢复 |
| 内部约定被程序错误破坏 | 断言；必须在发布版终止时采用明确 Fatal 策略 | 不把只在 Debug 生效的断言当作所有发布版安全保证 |
| 已在入口验证且期间保持成立的条件 | 内部不重复验证 | 外部输入、异步变化、句柄失效和跨帧借用等情况不能机械删除检查 |

不要按“IO 才能失败”“纯计算绝不能失败”分类。矩阵不可逆等可能属于纯计算的正常失败，具体取决于 API 接受的输入域和约定。

### 5.2 能力扩展的首批上限

首批建议仅覆盖：

- `Map`：成功值转换。
- `AndThen`：成功后执行下一项可失败操作。
- `UnwrapOr`：使用调用方明确允许的默认值。
- 一个带领域上下文的错误传播入口；`DUCT_TRY_CTX(expr, context)` 是候选写法，不是已经存在或已确认适用所有调用的 API。

先抽取真实调用，区分纯传播、取值传播、补上下文、清理、状态更新和次级错误聚合。现有 `DUCT_TRY`、`DUCT_TRY_ASSIGN`、`PropagateError` 应一起考虑，不能凭宏名字宣布覆盖所有场景。

返回值类别、移动语义、move-only 值、`void` 与源位置/错误链保持等必要细节属于实现正确性工作，不算新增功能。其他组合方法不在首批扩展。

如果候选上下文入口不能覆盖首批目标调用，先说明具体缺口并选择一个清晰形状，不顺手补成整套 monad 工具库，也不把直白分支强制变成多层 lambda。

### 5.2.1 首批实施（2026-09-09）

用户授权先升级 Result，并要求判断是否采用开源实现。选择参考 Rust / tl::expected 的接口语义，
保留 Duct 现有错误存储、完整诊断与消费态；不复制通用库、不引入依赖、不变更 C++20 基线。

- 新增消费式 `Map`、`AndThen`、`UnwrapOr`，含 void、move-only 值/回调与消费后检查。
- `DUCT_TRY(expr, context)` 和 `DUCT_TRY_ASSIGN(lhs, expr, context)` 扩展现有宏，旧写法兼容；
  上下文仅失败时构造，保留宏调用位置。无需新增 `DUCT_TRY_CTX` 同义入口。
- 接入 `ParseAssetId`、CVar 的解析/赋值与加载上下文；诊断类型名查找使用明确允许的 `unknown` 默认。
  保留原有错误分类、状态更新与序列化拒绝行为，没有全仓机械替换。
- 验证：上述五个 MSVC 目标构建通过；Result 42、CVar 1、AssetId 7、SceneSerializer 43，
  合计 93/93 GoogleTest 通过，宏合同可执行程序 exit 0；错误策略工具测试 16/16、全仓错误策略检查与 diff check 通过。
  GCC / Clang 以 C++20、`-Wall -Wextra -Werror -fsyntax-only` 编译 Result 测试与宏合同源码通过；
  这是公共模板的 Linux 编译证据，未运行 Linux 引擎或 GPU 测试。新接口不改错误存储/分类，未执行全仓构建、全量 CTest 或性能 benchmark。
  Windows 测试需使用 CTest 启动器的共享 DLL 路径 `build/debug/vcpkg_installed/x64-windows/debug/bin`。
  构建日志：`build/watchdog-logs/20260909-164833-with_msvc_env.out.log`；格式化后增量构建为
  `20260909-165231-with_msvc_env.out.log`。Result 释放回归覆盖 128 次交替成功/失败和消费后访问。
- 摩擦/缺口：调用方补错误上下文的重复已由宏解决；全仓使用边界迁移属于后续布局/模块批次。
- 后续独立工作：布局试点去除不必要 Result，以及日常内存监控/泄漏调查；本批资源释放回归不代替这两项。

### 5.3 默认值规则

> 默认值必须是调用方明确允许的业务结果。不能用它把读取失败、数据损坏、设备故障伪装成正常结果。

“仅限查找与配置”不足以准确表达边界：配置文件不存在可能允许默认，配置损坏通常需要报错；正常查找缺失也可能更适合 `optional`。

允许合理默认值不等于要求每种错误都支持降级。保留真正错误的根因、上下文以及必要清理和失败状态。

### 5.4 交付和验证

- 每项新增能力有真实生产调用；展示代表性的前后代码，不只交付基础库方法和测试。
- 测试成功、错误、move-only、必要的 `void`、上下文保留和回调调用次数等真实行为。
- 错误语义变化时，验证拒绝操作后的状态和资源收尾；不只看返回类型。
- 不机械替换执行清理、状态更新或聚合错误的手工分支。
- 构建受影响基础目标及有区别的消费者；执行前核实真实 CMake/test 接线，本文不编造目标名和过滤器。

## 6. 布局试点与 Canvas 合同

### 6.1 首个完整试点

范围以 [Project Manager 布局实现](../../engine/ui/editor_surfaces/project_manager_surface_layout.cpp)和[头文件](../../engine/ui/editor_surfaces/project_manager_surface_layout.h)为中心，包括必要调用方与相关测试。

允许为同一个阅读问题同时调整函数签名、局部命名、helper 组织、错误处理和测试。该批不是 rename-only 迁移，不套用仅允许标识符替换的证明流程。

具体步骤：

1. 追踪宽度、尺寸和 responsive 状态的来源，找出实际验证入口与后续失效可能。
2. 在入口建立需要的保证；内部计算直接表达公式和布局关系。
3. 移除对同一保证的重复检查、纯转发 helper、重复命名语境和复述代码的注释。
4. 保留会正常发生的失败；对改成内部前置条件的情况，同步更新测试所验证的合同。
5. 保持当前布局结果、用户操作和已接受的视觉表现。

验收重点：调用代码明显更直白；原有正常布局结果保持；检查有明确归属；失败后状态正确。相关构建/测试与实际界面检查分开报告。

本轮尚未完整追踪上述输入来源或列出真实测试目标。这是实施前的局部调查工作，不需要重做全仓盘点。

### 6.2 Canvas 推荐目标

> 有效 Canvas 上的普通几何绘制返回 `void`；获取 Canvas 和涉及真实资源失败的操作保留必要的失败表达。

目标可以在布局试点前确定，实施单独作为生命周期/API 改造批次。布局试点不必为了内部计算整理等待全仓绘图 API 一次性迁完。

不能采用“BeginFrame 检查一次，后面所有绘图必定有效”的假设。当前检查覆盖的窗口、绘制目标和帧序号在帧开始后仍可能变化。

实施前需要查明并写清：

- Canvas 从哪个实际入口取得，谁拥有 Frame、Window 和 DrawList。
- Canvas 有效范围如何绑定到具体帧与窗口作用域。
- 嵌套窗口、目标切换、结束窗口、结束帧后，旧 Canvas 如何失效。
- 哪些失败属于获取/资源解析失败，哪些只是内部误用。
- 发布版中的误用处理是什么，不能仅用会被编译掉的 assert 代替所需保护。

生命周期重构必须覆盖跨窗口/跨帧误用、窗口结束、正常绘图和失败清理。不要在布局试点中只把 `.Unwrap()` 去掉，就声称该工程完成。

## 7. 后续结构翻新的推荐目标

下表是助手建议，尚未由用户逐项批准，也不是现有目录迁移授权。

| 问题 | 推荐目标 | 开工前需要核实 |
|---|---|---|
| 编辑器与 engine 的物理归属 | 产品工作流、页面、工作区和编辑器状态归 `editor-app`；通用绘制、平台与渲染支撑留在 `engine` | 真实消费者、依赖图、其他工具/labs 消费、测试接线；不能造成 engine/labs 对产品反向依赖 |
| DGUI 与 ImGui 的关系 | 保留 ImGui 作为底层实现；DGUI 收缩到有实际边界价值的接口，删除重复控件与无意义转发 | 哪些能力属于 backend、哪些是 Duct 语义、哪些实现重复；不开展替换 ImGui 工程 |
| 产品 UI 表达层 | 产品控件组合保留在现有 `editor_widgets` 中；冻结新增框架/层级，合并重复实现，保留用户既有视觉规范 | 与上一行和目录迁移形成一致边界；如迁移 editor 专属库，其相对组织保留，但物理路径按真实依赖确定 |
| Intent 数量与分派 | 无负载、同处理路径、仅动作或方向不同的类型优先合并；负载与前置条件不同的操作保留独立类型 | 合并后是否反而增加非法字段组合，是否保持分派与提交原子性 |
| 接口与 pimpl | 删除只有转发、没有现实收益的间接层；保留真实依赖隔离、编译隔离、资源边界和重要测试接缝 | 查生产/平台/条件编译消费者，不能仅看实现数量或有无 ABI 需求 |
| optional 和重复状态 | 必需对象尽量构造后有效；有关联的状态放在能表达有效组合的位置；可推导数据不重复持久保存 | 正常缺失、异步过渡和缓存是否真实需要；不为消除 optional 数量增加更复杂类型体系 |

`editor_widgets` 的控件组合职责可以保留，不意味着它的当前物理路径永久冻结。先定职责，再依据消费者和依赖确定迁移顺序，不用 namespace 数量决定搬家。

### 推荐推进顺序

在开始代码翻新前，先按第 11 节建立最小可重复内存场景与基线；已有覆盖可以复用，不能把完整全仓泄漏审计变成开工前提。各代码批次带对应内存回归，在本轮翻新集成后安排专项泄漏挖掘。

1. 日常规则替换，处理 Result 使用边界与默认值策略冲突。
2. Result 的有限能力扩展与真实调用迁移；完成布局试点。
3. Canvas 有效作用域与普通绘图 API 收缩，保持已接受视觉和交互。
4. `editor_surfaces`：布局、控件组合、重复绘制和错误传播。
5. `editor_product_surface.cpp`：按真实产品区域和交互职责拆分，让组合入口保持简洁。
6. `editor_workspace_session.cpp`：状态表示、Intent、操作处理与提交过程。
7. `application` 和渲染协调层：转发链、重复上下文、可选状态与无收益接口。
8. 平台与后端内部：按实际维护问题推进，保留同步、资源与平台合同。

目录归属和 UI 分层的推荐目标应在第 4 步之前定清楚；不能到拆大文件时再各自发明目标形状。具体文件的搬迁不必在所有代码整理之前一次完成。

## 8. 批次大小、职责与交付

### 8.1 批次边界

建议采用：**一个主要职责，一份可独立验收和回退的改动；默认人工维护的代码增删不超过 3000 行，预计一天内能完成验证。**

- 该数值是建议的工作量边界，不是已加入仓库的自动门禁，也不是当前已验证的工期承诺。
- 调用方和测试可以跨目录同步修改；“一个目录”不能作为公共 API 改造的硬限制。
- 预计超过上限就先拆出可独立成立的步骤；不能靠隐藏删除量、排除逻辑修改或宣称全是机械改动绕过边界。
- 必要的机械引用同步可以单列说明，但不能混入无关改名和重构。
- 同一维护问题允许同时改结构、命名、错误处理和相关测试，不再拆成四次全仓运动反复阅读同一代码。

### 8.2 验证与阅读验收

- 开始前明确当前行为、要消除的具体障碍和需要保持的合同，用简短说明即可，不要求每批创建新文件。
- 执行受影响构建目标和相关测试；命令、匹配范围在当前接线中确认。
- 错误处理、异步、资源、事务等变化增加对应失败和生命周期场景。
- 涉及可见 UI 时保留用户人工视觉验收，不把自动测试或成功链接当成视觉通过。
- 一组变更集成时再按共享合同和风险安排更广回归；不因每次提交或文件数多自动全量重跑。
- 人工阅读关注：入口是否易找、正常路径是否直白、修改一个行为是否少碰无关位置；不能只看行数下降。

“用户每批看十分钟”可以作为阅读体验检查的目标，不是技术验证替代品。构建、回归和失败路径由执行者负责完成。

### 8.3 分工与模型

建议由当前助手负责规则替换、Result 合同和首个试点；试点通过后，后续执行者参照用户认可的真实样本完成限定范围，审查者检查具体 diff 与证据。

用户选择执行模型和预算。当前未授权开启多代理、创建新任务或给其他会话发送指令；本文不自动触发这些操作。实际没有独立审查时，不宣称独立审查通过。

样本只在相近职责中作为参考：布局计算的好写法不能强套到 GPU 资源退休或工作区事务。尽量使用少量真实生产文件，不再制作无人消费的“标准示范模块”。

## 9. 命名工作、文档与检查工具

### 9.1 与当前命名会话的关系

推荐停止扩大逐标识符裁定，把剩余命名问题放入后续对应模块翻新，不为旧账本的完成率另开一轮工程。

但是：

- 第三方建议中的“直接扔掉 48 条”不是用户取消另一会话任务的命令。
- 剩余条目数来自此前讨论和计划快照，恢复时要核对另一会话的实际进度。
- 已发生的修改必须保留，并明确哪些验证完成、哪些未完成。
- 不擅自删除映射、归档进行中的计划、撤销代码或改写 Git 历史。

后续是否终止剩余独立裁定由用户协调；本方案不等待旧表全部清零才允许开始自身已授权范围。

### 9.2 文档和测试表达

- 已完成计划退出日常阅读入口，真正长期有效的决定回到对应模块文档。
- 普通维护默认不提交完整编译日志、堆快照或整仓证据包；原始输出存本地忽略路径。
- 需要长期保留的诊断复现样本单独识别，不把一切 log/json 都认定为可删垃圾。
- 错误测试默认验证分类、关键上下文、失败后的状态和清理效果，不冻结无关措辞。
- 用户可见诊断、明确要求的关键信息、消息格式本身的测试可以验证文本，不一刀切删除所有消息断言。
- 不为了“人类代码有 TODO”添加 TODO；真实已知缺口可以在相关代码附近简要标明，并说明条件或对应工作，避免只藏在远处账本。

### 9.3 检查工具

- 保留能抓真实错误的 include boundary、必要架构/平台/UI 检查及相关测试工具。
- 命名词数与后缀保持提示性质，不为扫描通过生成缩写或例外表。
- 仅用于维持退出流程的表格、重放或账本工具，在确认没有活跃消费者后随该流程退出；不凭 `check_*` 命名批量删除。
- 纯改名批次仍按其现有授权合同交付；不能把结构翻新与 rename-only 的证明混为一谈。

## 10. 测试拓扑与迭代速度

提前调查，先优化试点相关目标，不在翻新之前自动插入一次全仓测试重构。

1. 查看实际 CMake helper 和生成目标，确认独立测试程序及发现方式。
2. 测量代表性增量修改的编译、链接、测试发现与运行时间。
3. 若多个小测试程序的重复链接是主要成本，合并这一组，并保留测试名、过滤能力与失败定位。
4. 检查全局状态、初始化、death tests、GPU/平台环境等是否需要进程隔离；合并后确认没有测试串扰。
5. 在同配置、可比较输入下记录前后耗时；有真实收益再推广。

本轮没有完成以上测量，也没有确认“339 个独立测试程序”的说法。测试拓扑调整是否先于布局试点，取决于局部测量结果。

## 11. 内存监控、泄漏挖掘与长期防护

### 11.1 需求与范围

这是用户明确追加的翻新目标。要同时解决三件事：日常开发及时发现异常、本轮翻新前后能比较内存行为、已知和未来问题能通过回归防止复发。

不能只做一个显示内存数字的面板，也不能只在进程退出时检查一次。范围包括 CPU 存活分配、仍可达但无界增长的记录、缓存和队列、GPU 资源与延迟退休，以及窗口/线程/订阅等关联资源。

内存安全也纳入相关验证：越界、释放后使用、重复释放与泄漏是不同问题，需要不同证据。日常监控负责发现信号，场景回归验证约束，专项工具定位分配栈和错误访问。

### 11.2 当前已经有什么

以下为本次补充时实际读取的源码/配置；工具存在和测试存在不等于本轮已经运行通过。

| 现有能力 | 来源与已核实事实 | 覆盖限制 |
|---|---|---|
| 分配域与存活分配报告 | [allocation_report.h](../../engine/core/memory/allocation_report.h)有 domain、当前/峰值 bytes、存活分配数及记录；[DefaultAllocator](../../engine/core/memory/default_allocator.cpp)维护统计并实现 `ReportLeaks()` | 只统计经过该 allocator 的分配，不自动覆盖普通 STL、第三方、原生/GPU 分配；运行中存活记录不自动等于泄漏 |
| 轻量读取与完整报告 | DefaultAllocator 有总量/峰值/数量读取；`ReportLeaks()` 在锁内遍历记录并复制到 vector | 完整报告有遍历、锁和分配开销，不能每帧或高频调用当轻量采样 |
| GPU 统计与泄漏查询 | [gpu_runtime.h](../../engine/rendering/gpu_runtime/gpu_runtime.h)已有 `CaptureMemoryBudgetSnapshot()`、`CaptureLeakReport()` 及退休相关统计；[驻留管理](../../engine/rendering/render_residency/render_residency_manager.h)已有 Metrics | 需继续确认采样成本、字段含义和底层后端覆盖；声明本身不证明产品已展示这些数据 |
| 正常产品帧服务退休 | [product_render_frame_driver.cpp](../../engine/application/product_render_frame_driver.cpp)的 `RunFrame` 在帧事务 Begin 前、device 未 lost 且 gpuRuntime 存在时调用 `CollectRetired()` | 这是当前调用路径证据；暂停、最小化、无新帧和不同失败路径是否持续服务，仍需场景验证 |
| 完成进度控制回收 | [gpu_runtime_retirement.cpp](../../engine/rendering/gpu_runtime/gpu_runtime_retirement.cpp)仅在 GPU progress 已完成时回收或复用对应退休记录 | pending 不能为了计数好看被提前清掉；CPU 记录容量与 GPU 实际分配必须分开统计 |
| 产品帧重复回归 | [Application 生命周期测试](../../tests/unit/application/test_application_render_path_lifecycle.cpp)已有 `ProductFramesReuseCompletedGpuRuntimeAllocationRecords`，包含 1000 帧循环 | 本轮未执行；还不能替代真实 Editor 的窗口、GPU 和有序退出检查 |
| Sanitizer 配置 | [CMakePresets.json](../../CMakePresets.json)有 `linux-clang-asan-ubsan`；[CI](../../.github/workflows/ci.yml)按 `requires_sanitizers` 运行 unit 与排除 GPU/window/vulkan 的 integration | 需要确认变更分类、运行环境、泄漏检测选项与覆盖；不能说 Windows Editor 或 GPU 已被这条 job 完整验证 |
| Profiler 基础 | [profiler.h](../../engine/core/profiler/profiler.h)在 profiling 模式接入 Tracy scope/frame 标记 | 本次所读入口没有证明完整 alloc/free 事件已接入，不能把“有 Tracy”当“已追踪所有内存” |
| 维护要求与旧问题证据 | [code-maintenance.md](../engineering/code-maintenance.md)第 4 节已有按资源路径验证的原则；[旧排查](evidence/editor-memory-check/report.md)与[修复复测](evidence/editor-memory-repair/report.md)记录了退休账本积压 | 历史报告中的通过次数与内存数值属于当时源码、二进制和场景，本轮没有复跑 |

旧报告最有价值的案例是：GPU allocation ledger 中 Retiring 记录持续保留，CPU vector 扩大；记录仍然可达，进程退出时也可能释放。这不等于每帧泄漏 GPU 纹理，却会造成运行期内存与扫描成本增长。因此退出式泄漏检测必须与持续运行的对象计数检查互补。

### 11.3 分清要发现的问题

| 现象 | 主要证据 | 处理方向 |
|---|---|---|
| 应释放对象/分配在结束边界仍存活 | owner 计数、分配栈、清理配对、支持平台的 leak detector | 修复所有权、失败清理或引用关系 |
| 可达的容器、任务、订阅、日志分类持续增加 | 多轮相同操作后的 live/size/capacity 与对应对象来源 | 删除过期记录、结束任务/订阅、修正重复登记 |
| GPU 退休积压 | pending 数量、对应已提交/已完成进度、最旧待退休记录和后续服务情况 | 修复退休服务；pending 期间仍须保活 |
| 缓存、池或撤销历史有意保留 | 数据集、保留策略、逻辑占用与底层预留容量 | 验证是否有界或符合产品语义；策略缺失单独形成产品决定 |
| 高峰后进程内存不立即下降 | allocator/堆预留、碎片、进程提交与对象计数对照 | 不能单凭工作集不回落就报泄漏，也不能未经归因就称正常缓存 |
| 每帧大量分配后又释放 | 分配次数/bytes 的增量、帧时间 | 归类为分配抖动和性能问题，不冒充存活泄漏 |
| CPU 堆正常但句柄或显存增加 | 原生句柄/窗口/线程计数、后端资源数与 GPU 分配 | 在实际平台/RHI 管理处排查，CPU allocator 报告不能代替 |

### 11.4 日常观测如何接入

建议沿现有职责提供数据，不新增全局 MemoryManager、服务定位器、通用指标注册框架或第二套资源管理者。

- allocator 提供自身统计；resource/residency/GpuRuntime 提供自己的存活和退休统计；平台提供进程及原生资源观测。
- Application 与 Editor 在各自合法生命周期点读取所属对象的数据。engine 不引用 editor-app 的类型；采集器不保存对象的强引用以延长被观察对象寿命。
- 由已有诊断/日志出口或局部测试工具读取紧凑快照。仅当现有指标无法说明问题时，在真实管理处补必要计数；具体挂点随实施核对，不假定已有统一快照 API。
- 不从后台线程无锁遍历业务 vector。尽量在所属线程取得数值快照，再异步写出；跨线程快照记录时间/帧或完成进度，不能声称所有域是瞬时原子总量。

建议采样内容：

| 观测层 | 日常保留什么 | 怎样解释 |
|---|---|---|
| 进程 | 时间、进程身份、Private Bytes/commit、working set、句柄与线程数 | 宏观异常信号，不直接判定归因；缺失或不支持字段标记 unavailable，不填 0 |
| CPU allocator | 已覆盖 allocator 的当前 bytes、live 数；必要时记录域统计 | 标清覆盖范围，不为扩大统计而全仓替换 allocator 或重载全局 new/delete |
| 产品资源 | 当前文档/实体、资源缓存、任务、订阅和日志/历史的实际规模，按改动范围选择 | 不要求每个 struct 都加计数器；缓存逻辑 size 和预留 capacity 分开 |
| GPU | 逻辑资源 live/retiring 数、可复用记录与容量、已完成进度、后端预算/占用 | 多层统计可能描述同一资源，不相加成“总内存”；驱动预算与引擎逻辑 bytes 分开 |

轻量模式建议在开发配置中默认可用、随进程启动和正常关闭结束，发行配置按实际诊断需求关闭或裁剪。初始建议约每秒采样一次；只有 O(1) 或已维护好的汇总值适合该频率，重遍历改为低频/按需快照。

高频路径不抓调用栈、不逐分配打印、不逐帧写文件、不为采样调用 WaitIdle。输出使用固定容量缓冲和有上限的日志轮转；遥测本身也必须有停止、释放和错误退出测试。

采样开销要在相同配置下比较开关前后帧时间、采样耗时、锁等待、附加分配与日志体积。出现明显扰动先降低采样成本，不把监控造成的增长归给产品。

首批输出采用摘要和本地有界序列，不新增用户可见的 Profiler 面板或 HUD。以后需要 UI 时再按用户的视觉裁决进入对应工作，不让新面板成为监控接入的前置条件。

### 11.5 三档开发验证

| 档位 | 何时运行 | 内容与成本边界 |
|---|---|---|
| 日常轻量观测 | 普通开发运行和相关测试 | 读取已有低成本计数、记录场景标记与异常摘要；不抓全堆、不延长每次构建 |
| 变更相关回归 | 新增或修改获取/释放、缓存、容器增长、任务/订阅、窗口/场景、GPU 退休路径 | 同一实例重复操作、失败/取消、清空与 Shutdown 检查；加入现有相关目标，初始争取单场景秒级至几十秒，实际预算由运行测量确定 |
| 专项定位与集成检查 | 翻新前后代表性版本、发现持续增长、本轮集成后的泄漏挖掘 | UMDH/堆栈差分、sanitizer、真实 GPU/窗口长循环与有序退出；单列时间和覆盖，不要求每次改名运行 |

规则应写成“资源与生命周期变更携带对应内存回归”，而非“所有任务必须跑完整内存套件”。仅改文案、命名且没有相关行为变化时复用有效证据。

CI 优先复用现有 sanitizer job 和相关目标，核对修改分类能触发需要的检查。可重复、噪声低的对象存活约束可以作为阻断；进程曲线在校准前先报告，不能凭任意 MB 阈值制造随机红灯。固定机器长循环可作为后续集成任务设计，本次不创建自动化或修改 CI。

### 11.6 可重复场景与比较方法

建议首批复用产品帧退休与场景替换回归，再加一条可自动有序关闭的真实 Editor 场景。不要只建立一个退出后什么都销毁的短命测试进程来替代同一 Editor 的长期使用。

每条场景采用同一结构：

1. 固定项目、资源集、视口尺寸、后端、构建配置和操作序列，保留可识别的源码/二进制版本。
2. 预热到相同资源集和稳定状态；明确结束条件，预热不能无限持续以隐藏增长。
3. 同一个 Application/Session/资源管理对象执行 N 轮，再执行等量循环，比较多个相同结束点。N 按循环耗时选择；没有必要所有场景写死 1000 次。
4. 每轮回到等价业务状态，等待任务完成或取消、正常退休服务处理已经完成的 GPU 工作，再采样。等待有超时，并保留等待前后的 pending 计数。
5. 同时保留运行中的轨迹与结束点快照。持续帧场景不能强制 WaitIdle 或手动收集来掩盖产品漏服务；专门的 Shutdown 检查可以执行合同要求的有序等待。
6. 检查正常、失败、取消、替换和最终关闭；强杀/超时退出标记为未完成，不能作为退出释放通过。

优先场景：

- 空场景连续帧：正常渲染、暂停/最小化或停止产生新工作后的退休服务。
- 同一控制器切换空场景与固定实体场景，加载失败后保持旧场景并释放失败候选。
- 固定资源 A/B 交替请求、替换和卸载，异步完成/取消与 owner 销毁。
- 主窗口反复缩放并回到相同尺寸；浮动窗口创建/关闭与对应 presentation retirement。
- Asset Browser 重复扫描/取消、预览资源替换；只有当前产品已具备的路径才纳入自动场景。
- 日志、撤销/重做和历史：固定操作集合与不断增加新内容分别测试，不能混为一个“应归零”合同。
- 最后按真实产品入口有序关闭，检查应终结的域。未保存对话框等必须按场景处理，不能以强杀替代。

不同后端和平台单独记录结果：Vulkan 通过不代表 D3D12，Linux 无窗口测试通过不代表 Windows Editor。未来尚未实现的功能不为内存测试先行搭建。

### 11.7 判定与基线

每次结果分成：通过已覆盖约束、确认违规、需要归因的增长、未完成/不可比较。采样失败、缺指标、场景中断或待完成 GPU 进度超时都不能当作 0 泄漏。

- 有确定边界的 owner 用语义约束：文档关闭后文档专属对象释放；任务取消并 join/完成后清除订阅；健康设备确认完成且服务运行后，不保留该批已完成退休记录。
- 资源池和缓存允许预留容量及预热增长，但固定资源集重复使用后应符合其明确的复用/保留策略。必须同时看 live、retiring、逻辑规模和 capacity，避免一个稳定内存大块掩盖记录数持续增长。
- 进程 bytes 看预热后多个窗口的趋势和每轮增量，并在可比较运行中复现；增长是调查信号，不单凭一次差值宣称泄漏。
- 比较基线必须包含资源集/后端/配置和监控模式；开启 UST、ASan 与普通运行的绝对内存值不能直接互比。
- 基线记录现状，不豁免已经确认的错误。不能自动提高阈值来通过回归；合理容量变化应由对应产品变更解释。
- 撤销历史、缓存淘汰、日志类别上限会改变产品行为，先暴露规模与增长原因，确实需要预算/淘汰时单独确定策略，不能在监控接入中暗中裁剪。

### 11.8 定位工具与覆盖边界

- Windows 日常使用进程指标、owner 计数与必要的 Debug CRT 快照；定位分配栈时使用 UMDH 等现成工具。UMDH 依赖用户栈追踪和匹配符号，采集自身有开销，不能声称覆盖所有原生/GPU 分配。[Microsoft UMDH 文档](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/using-umdh-to-find-a-user-mode-memory-leak)
- Windows MSVC ASan 用于内存安全错误，不把它当作完整 LeakSanitizer。微软列出的覆盖包括越界、重复释放和释放后使用；`/fsanitize=leak` 不属于该页所述现有支持能力。[Microsoft ASan 文档](https://learn.microsoft.com/en-us/cpp/sanitizers/asan?view=msvc-170)
- Linux Clang ASan/LSan 用于相应平台的内存安全与泄漏检查；LSan 文档说明它可与 ASan 集成，但仍需核对本项目实际选项、退出路径和 suppression。它不能替代可达容器增长、GPU 与 Windows 原生路径检查。[Clang LeakSanitizer 文档](https://clang.llvm.org/docs/LeakSanitizer.html)
- GPU 工具与后端验证用于原生对象/显存诊断，保持与 CPU allocation ledger 计数分离。先确认仓库已有后端入口，不在本轮臆造统一的全平台 GPU 泄漏 API。
- 深度工具优先作用于隔离的测试进程和可丢弃项目，保留匹配 PDB/二进制。不得为观测修改用户正在运行的 Editor；如需 UST/gflags，限定专用进程名并记录、恢复原设置，不能直接清零覆盖原配置。
- 工具不可用时标明该覆盖缺失，可继续其他观测，但不声称等价通过。工具 suppression 仅用于已确认的外部来源，限定匹配范围并保留复核条件，不整库屏蔽 Duct 错误。

### 11.9 发现问题后的修复与防复发

1. 从增长对象/分配栈追到实际获取、保存、释放、退休和最终管理者，区分泄漏、积压、容量政策和工具盲区。
2. 用同一实例的最小重复场景或失败序列稳定复现。回归应能够使错误实现失败，而非只验证计数 API 返回数字。
3. 在实际管理边界修复；不通过定时清空所有容器、每帧 WaitIdle、提前释放 pending 资源或降低历史上限隐藏问题。
4. 保留失败回归，并在真实产品路径复测；正常用例、局部 CPU 测试和真实 GPU 证据分开报告。
5. 新开发在评审时检查获取与释放、异步捕获与取消、连接与断开、缓存保留条件。已有管理对象可以承担职责时不另包一层“防泄漏服务”。

测试不仅要证明计数下降，也要验证资源仍被使用时不会提前释放，避免修泄漏引入 use-after-free。根因修复不被“保持旧行为”的风格整理限制挡住，但应作为清楚可复核的修复交付，不偷偷混入改名差异。

### 11.10 实施顺序与首批完成条件

| 顺序 | 交付 | 完成条件 |
|---|---|---|
| 翻新前建立基线 | 复用产品帧退休和场景替换测试；确定一条真实 Editor 的等价状态循环与有序退出 | 当前版本真实运行，记录覆盖/盲区和样本；不把历史报告当新基线 |
| 接通轻量观测 | 复用现有统计，在必要管理处补最少计数，输出有界摘要/序列 | 可以看到进程、CPU 覆盖域、GPU live/retiring 的差异；记录采样失败；采集开销和自身增长受验证 |
| 纳入各翻新批次 | 修改哪个资源/生命周期路径，就带哪个重复/失败/取消回归 | 有真实匹配测试并执行；无需每批另建证据目录、独立可执行程序或大报告 |
| 本轮翻新集成后专项挖掘 | 比较基线，在真实 Editor 和相关 owner 上做更长循环与分配栈归因，补齐有序退出 | 每个异常有归因状态；确认缺陷修复并留回归，未覆盖平台明确列出，不承诺全仓绝对零泄漏 |
| 持续防护 | 将稳定回归纳入现有测试/CI 分类入口，维护必要基线与窄范围外部 suppression | 以后引入相同生命周期错误能被阻断；监控和测试不会造成新的无限日志、内存或构建成本 |

这条线贯穿翻新过程：先有最小基线和观测，再伴随修改做回归，集成后集中挖掘剩余问题。发现正在复现的严重问题就先修，不等待全部维护性工作结束。

日常只输出短摘要：场景、版本/配置、关键前后计数、结果、未覆盖项与必要原始日志路径。完整堆转储按需放本地忽略目录或有期限的 CI artifact；确需留版本库的仅保留精简复现与结论，不重新向 docs 堆积海量快照。

## 12. 仍待确定的合同与实施前调查

### 需要用户确认的推荐方向

- 六条规则、按职责分流和合理默认值边界已获授权并落到规则文件，不重复要求批准。
- Result 新方法及上下文入口的具体实现范围仍需在代码批次确定；规则允许合理默认值不代表方法已经存在。
- Canvas 普通几何绘制向 `void` 收缩的目标，以及内部误用在发布版中的处理要求。
- 编辑器目录归属、DGUI/ImGui 分工和产品控件层的目标；这些涉及现有架构合同调整。
- 当前命名会话是否停止新增裁定、哪些已发生工作保留并收口。
- 后续执行模型、分工，以及是否需要另开任务或并行。
- 内存目标已经由用户明确，不需要再次确认“要不要做”。采样频率和测试轮数通过测量确定；真正改变缓存/撤销/淘汰、平台支持或用户 UI 的策略另行确定。

已有明确授权的局部工作不应反复请求批准。常规实现细节通过代码证据解决，不让用户逐个选择名称、宏内部写法或测试命令。

### 可以直接通过调查解决的事项

- 布局输入来源、保证成立的位置以及可达失败。
- Result 常见传播形态和候选 API 的真实消费者。
- Canvas 获取、窗口/帧切换和失效路径。
- UI 模块真实依赖、生产消费者与可迁移边界。
- Intent、接口、optional 的具体负担，不能只做数量盘点。
- 相关构建/测试目标和实际迭代耗时。
- 内存指标真实覆盖与采样成本、可重复的等价状态场景、正常退出和暂停时的退休服务、sanitizer 变更分类及本机工具可用性。

调查应围绕下一批进行，不把这张清单变成“全仓审完才可动手”的前置手续。

## 13. 当前进度与下一步

| 项目 | 状态 |
|---|---|
| 明确需要翻新与维护性目标 | 用户已明确 |
| 明确本任务不用 skill | 用户已明确 |
| 内存监控纳入日常开发、排查已有泄漏并防止复发 | 用户已明确，详细设计写入第 11 节 |
| 核对现有分配统计、GPU 退休入口、旧排查和 sanitizer CI 配置 | 已完成局部核对；本轮未执行内存测试或采样 |
| 内存基线、轻量监控接入、专项泄漏挖掘与回归门禁 | 尚未实施 |
| 核对 Result、布局、SideDelta、Canvas 与 UI 合同样本 | 已完成局部核对，见第 3 节 |
| 全仓统计、接口消费者、测试拓扑与耗时调查 | 未完成，按下一批需要进行 |
| 保存详细方案 | 本文件已创建 |
| 正式规则重写 | 已完成：入口按职责分流、通用编码准则、执行交接、命名适用范围、错误/内存政策同步；尚未用后续模型任务验证效果 |
| Result 能力扩展与代表性迁移 | 已完成并验证，见 §5.2.1；更广泛的使用边界清理未开始 |
| 布局试点 | 未开始 |
| Canvas 生命周期/API 改造 | 未开始 |
| 编辑器目录及结构翻新 | 未开始 |
| 验证 | Result 批次具名构建、93 项 GoogleTest、宏程序、16 项工具测试与 GCC/Clang 编译检查通过；未运行全量 CTest、GPU 或人工 UI 验收 |
| 修改或取消另一个会话任务 | 未执行 |
| 提交、推送 | 未执行 |

开发规则和 Result 首批已直接落到现有文件。后续产物是最小内存基线与布局试点，依据用户安排进入执行。用户若先继续讨论具体合同，则更新相应结论，不提前执行依赖该决定的代码变化。

内存线的下一步是确定并运行最小代表性基线，同时核实轻量采样入口；它应在相应代码翻新前具备，不要求先完成全仓内存审计。

后续更新只记录改变的决定、实际完成的批次、验证结果和下一步。保持“建议、已决定、已实现、已验证”之间的区别，避免恢复上下文后误把方案当完成事实。

## 讨论记录归档到 Git（2026-09-09）

用户在命名任务中授权整理工作区并提交现有成果。本文件作为另一会话已保存的讨论稿单独提交；这不批准执行上文尚未决定的规则、Result 或结构改造。原记录中的未提交状态保留为当时事实。


## 14. Application 错误传播施工任务

状态：已制定、未派发、未施工。用户自行交给普通 agent；完成后把实际 diff 和验证结果带回本任务验收。
本批只处理下列 16 处已裁定位置和直接受影响测试。后续 game_loop、文档控制器和资源访问职责另行安排。

以下内容可直接作为执行 prompt；其中路径相对于开头指定的仓库根目录。

### 可直接转交的 prompt

你负责按已定方案施工，不承担本批之外的架构决策。不使用 skill、不启动子 agent。
仓库是 `D:\project\Duct Engine`，PowerShell。先核对实际分支、工作树与下列源码位置，再执行；
本消息已授权本批实现及验证，不需要再请求开工许可。完成后停止，不提交、不推送、不开始下一批。

**目标与边界**

把 Application 的 15 处纯上下文传播改成现有宏，并修复 Platform 创建失败时丢失错误链的 1 处调用。
只有两个文件允许修改：

- `engine/application/application.cpp`
- `tests/unit/application/test_application_resource_root.cpp`

预计净 diff 小于 400 行；若增加与删除合计超过 600 行，停止扩展并报告原因。
不修改其他代码、Result 基础库、宏、CMake、文档、脚本或测试跳过规则的适用范围。
交接复核时，上一批 Result 升级已在 HEAD `89e7a43d`；当前只有本计划文件未提交。
执行前重新核对状态，保留届时所有其他会话改动；不 reset/clean/stash、不覆盖或提交它们。
若使用另一工作树，起点必须包含 `89e7a43d` 的 Result 能力；本计划仍需从当前仓库读取，
不能因新工作树没有未提交计划就自行复制/重做基础库。

读根 AGENTS、维护规则 §2/§3、编码准则、错误策略及 application 模块合同的相关部分；
适用 OVR-000、OVR-006、OVR-011。沿现有 `Application::Create` 初始化顺序修改：
project/config → platform/window → RHI → runtime services。管理职责、创建/销毁顺序、启动 gate、
条件分支、资源身份、持久格式和 UI 都不调整。

**已固定的替换清单**

行号是 2026-09-09 的定位提示，实际以函数和变量定位。清单外的判断全部保留。
所有已有上下文字符串原样保留，不润色错误消息。

| 函数 / 原变量 | 固定动作 |
|---|---|
| `InitializeEngineResources`：`mountResult`、`registerBrdfResult`、`registerEnvironmentResult`、`registerPreviewMeshResult`、`registerPreviewTextureResult`、`registerPreviewMaterialResult`、`registerEditorBoxMeshResult`、`registerEditorBoxMaterialResult`（约 141–201 行） | 共 8 处，用 `DUCT_TRY(原调用表达式, 原上下文)` 替代结果变量及纯返回分支。注册参数与调用顺序逐项保持 |
| `Application::Create`：`projectResult`（约 416 行） | `DUCT_TRY_ASSIGN(project, config::LoadProject(*desc.projectPath), 原上下文)`；删除原取值赋值 |
| `Application::Create`：`windowResult`（约 545 行） | `DUCT_TRY_ASSIGN(auto window, (plat.CreateWindow(原 WindowDesc)), 原上下文)`；描述符字段全部保持 |
| `Application::Create`：`primaryTargetInfo`（约 594 行） | `DUCT_TRY_ASSIGN(auto primaryTargetInfo, 原调用, 原上下文)`；后面的 `primaryTargetInfo.Unwrap().windowId` 改为 `primaryTargetInfo.windowId` |
| `Application::Create`：project mount 的 `mountResult`（约 643 行） | `DUCT_TRY(runtimeState->vfs.Mount(mountDesc), 原上下文)` |
| `Application::Create`：`jobInitResult`（约 653 行） | `DUCT_TRY(原 Initialize 调用, 原上下文)` |
| `Application::Create`：if-init 的 `buildResult`（约 671 行） | `DUCT_TRY(runtimeState->simulationDomain->Build(), 原上下文)` |
| `Application::Create`：`runtimeResult`（约 682 行） | `DUCT_TRY_ASSIGN(auto createdRuntime, (原 GpuRuntime::Create 调用), 原上下文)`；后续 make_unique 传 `std::move(createdRuntime)` |
| `Application::Create`：`platformResult`（约 529 行） | 特别修复：`DUCT_TRY_ASSIGN(auto plat, (原 Platform::Create 调用), "Failed to create platform")`。保留整个原 Error，原来的 Message、Subsystem、Origin、NativeCode、已有 contexts/related 不得丢失；新增一个 Application 上下文帧 |

含花括号初始化器或模板逗号的宏实参，用括号包住完整调用表达式，不能让预处理器把逗号识别成新参数。
不要添加函数、描述符 helper 或另一套宏来解决逗号问题。

前 15 处保留原本的一帧上下文，位置随源码移动正常变化，不额外叠加 `PropagateError`。
Platform 是本批唯一有意修正的诊断行为：顶层 "Failed to create platform" 从 root message 移到 context；
根错误仍由 Platform 提供。成功行为不变。

明确保留：`configResult` / `deviceResult` / `pathResult` 的日志分支，Profiler 的恢复与 related error，
所有不带上下文的 `Result::Err(TakeError())` 分支，所有验证/状态更新、gate、清理与资源释放。
它们不是本批遗漏项；不得为了消灭 IsErr 扩展清单。

**相关测试修改已定**

在 `test_application_resource_root.cpp` 添加
`TEST(ApplicationCreateError, PreservesPlatformFailureOrigin)`，通过真正的 `Application::Create` 测试：

1. 使用 `static_cast<duct::platform::WindowSystemPreference>(255)` 构造非法偏好。
   当前 `ResolveSdlVideoDriverHint` 会在 SDL video 初始化和创建窗口前返回 InvalidData/Platform；
   不通过关闭桌面、修改环境变量、mock 或新增生产注入接口制造失败。
2. 先直接调用 `Platform::Create(PlatformInitDesc{.windowSystemPreference = invalidPreference})`
   获得对照 Error。确认失败；该失败释放局部 SDL ownership，不保留活 Platform。
3. 复用现有 TempDir helper，令 `ApplicationDesc::configPath` 指向其中不存在的配置文件，
   配置默认值是现有允许行为；字符串变量必须活过 Create 调用。
   设置 `enableRendering = false`、`windowSystemPreference = invalidPreference`，调用 Application::Create。
4. 断言失败，Code 为 InvalidData，Subsystem 为 Platform；根 Message 与对照相同（不硬编码措辞），
   Origin 的文件名、行号、函数名与对照相同。上下文数量比对照多 1，最后一帧是
   "Failed to create platform"，调用点来自 application.cpp。该测试不得 skip。
   修复前应因 root subsystem/message/origin 丢失而失败；无需为观察失败另造测试设施。

同文件现有 4 处无显示环境 skip 分支把 "Failed to create platform" 当 root Message 查找。
把这 4 个 Platform 子条件改为在 `Error::Contexts()` 中查找相同上下文文本，
可用文件内一个小的 `HasErrorContext(const duct::Error&, std::string_view)` helper 去掉重复。
保留外层 IsErr 检查、原 window 子条件、其余 skip 条件和测试名；不得改成“任意 Err 就 skip”。
这是适配 root/context 所属位置，不是扩大允许跳过的失败种类。
使用明确的 GTest 比较断言；新测试一个可命名行为。格式化只限修改范围。

**验证范围和操作**

前置 Result 首批已验证：42 项 Result 测试、宏合同程序和 GCC/Clang 公共模板编译。
若这些源码未变，复用这份证据，本批不重跑全仓、Result、GPU、benchmark 或 Linux 全构建。
本批不修改资源持有/释放；运行既有 Application 顺序创建销毁测试作为生命周期回归，
不把通过该测试宣称为全仓内存泄漏检查。

已经核实存在的构建目标：
`duct_test_application_resource_root`、`duct_test_engine_builtin_resources`、`duct_test_startup_transaction`。
前两个覆盖实际 Application/资源入口，第三个验证启动 gate 合同；它们均链接 duct_application。
当前具名 Ninja dry-run 约 182 步，主要是 Result 公共头变更引起的待重编，执行前重新核对。
检查是否有其他任务占用同一 Ninja 构建树；不并发 Ninja，不终止其他任务/用户进程。

```powershell
# 先从现有 cache 读取 Ninja 的准确路径，再预览这些具名目标。
$taskNinja = ((Select-String -Path build/debug-msvc-ninja/CMakeCache.txt -Pattern '^CMAKE_MAKE_PROGRAM:FILEPATH=').Line -split '=', 2)[1]
& $taskNinja -C build/debug-msvc-ninja -n duct_test_application_resource_root duct_test_engine_builtin_resources duct_test_startup_transaction

# 本批构建只用这棵树；不 configure 第二棵树。
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 900 -IdleTimeoutSeconds 180 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_application_resource_root duct_test_engine_builtin_resources duct_test_startup_transaction
```

构建成功后，在 `build/debug-msvc-ninja/tests/unit/application` 做 CTest discovery，
只匹配 `^(duct_test_application_resource_root|duct_test_engine_builtin_resources|duct_test_startup_transaction)::`。
先用 `-N` 确认每个目标分别匹配非零，再用 watchdog 跑相同过滤范围；测试超时 300 秒。
若局部 CTest discovery 被无关过期程序阻塞，不重编无关目标；用下面的等价入口运行三个完整测试程序：

```powershell
$env:PATH = (Join-Path $PWD 'build/debug/vcpkg_installed/x64-windows/debug/bin') + ';' + $env:PATH
# 三个程序分别运行，每次核对退出码和非零测试数量。
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 300 -IdleTimeoutSeconds 120 -- build/debug-msvc-ninja/tests/unit/application/duct_test_application_resource_root.exe --gtest_brief=1
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 300 -IdleTimeoutSeconds 120 -- build/debug-msvc-ninja/tests/unit/application/duct_test_engine_builtin_resources.exe --gtest_brief=1
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 300 -IdleTimeoutSeconds 120 -- build/debug-msvc-ninja/tests/unit/application/duct_test_startup_transaction.exe --gtest_brief=1
python tools/check_error_policy.py --root .
git diff --check
```

计划总验证预算 20 分钟。环境/锁/旧产物导致超限时报告原因和剩余检查，不靠扩大回归处理。
Windows 预期三个测试目标零 skip；出现 skip、过滤器零匹配或旧测试失败须说明原因，不能报“全部通过”。
允许上述既有生命周期测试创建自己的短暂窗口；不另行启动编辑器或改变用户当前窗口。
日志放现有忽略的 build 目录，不提交日志、堆快照或新验证文档。

**停止条件和交付**

若宏尚无可选上下文、白名单分支已增加清理/恢复、被另一会话修改，或回归显示需要改资源/平台合同，
暂停受影响项，给出具体位置及缺少的决定。其余已明确项目可继续，不自行放宽合同。
遇到清单外重复，记录在“摩擦/缺口”，不能套宏掩盖，也不能借此扩展任务。

交付：本批两个文件的 diff、16 处替换各自是否完成（简短分组即可）、新增回归结果、
三个目标的实际构建/测试数量和 skip、错误策略/diff check 结果、未解决项与一行“摩擦/缺口”。
不另建计划/TSV/JSON，不汇报其他任务的 dirty 文件为本批成果。
完成后保留工作树等待原任务的判断者验收；自测通过不称独立审查。


## 15. Result 纯传播批量迁移施工任务

状态：工具及 include 修正已复核（§15.6，46 项工具测试通过）；三份 DGUI 试点及原清单 B1～B8 全部已验收。最新验收与总表见 §15.24：423 处转换（含试点）、20 处保留，正式批次 **8/8**；B5～B8 未提交/推送。清单外点与其他翻新阶段另计。
§14 已验收。§14 的内联描述符和外层括号写法已被替代：复杂描述符先声明具名局部对象，
短函数调用直接放进宏；函数调用自身的圆括号已经保护内部逗号。不得再把 §14 旧示例当推荐写法。

### 15.1 判断者已定的决定

2026-09-09 统计（`engine/ editor-app/ runtime-app/` 的 `.cpp`）：`.IsErr()` 4455 处 / 311 文件。其中：

| 形状 | 数量 | 处理 |
|---|---|---|
| A `if (r.IsErr()) { return X::Err(std::move(r).TakeError()); }` 裸转发 | 1711 | 本任务机械迁移为 `DUCT_TRY(expr)` |
| B A 之后紧随 `auto v = std::move(r).Unwrap();` | 103 | 迁移为 `DUCT_TRY_ASSIGN(auto v, expr)` |
| C 同 A，但返回 `PropagateError(std::move(r).TakeError(), "字面量")` | 301 | 迁移为 `DUCT_TRY(expr, "字面量")` / `DUCT_TRY_ASSIGN` |
| 其余：if-init、`return r;` 同类型直返、无花括号单行、日志/清理/else/WithRelated | ~2300 | 不动；它们是领域处理或需要人判断 |

决定 1（错误合同）：**A/B 迁移后多出的一帧空文本位置帧是接受的标准行为。**
错误策略 §5 早已写明“省略上下文时仍追加原有的空文本位置帧”，该帧带调用点 `source_location`，
是失败链的可读收益，不是损失。因此纯传播只剩一种写法：`DUCT_TRY` / `DUCT_TRY_ASSIGN`，
有领域语义就给第二个参数。显式 `Result<T>::Err(std::move(r).TakeError())` 只在必须保留分支体
（清理、日志、状态更新、聚合次级错误）时出现。这让人读代码时“看到 IsErr 分支就知道里面有事”，
agent 写代码时不必再判断“要不要加 context”。

决定 2（工具路线）：**不建 Clang-AST 前端。** 原方案把 A/B 判为 `would_add_context` 拒绝，
实际只覆盖 C 的 301 处，却要付 Windows argv 解析、PCH 剥离、VFS overlay、AST JSON 的成本。
改为一个纯标准库 Python 脚本，只认上表三种精确文本形状，先识别代码与注释、字面量的边界。
限定匹配、diff 检查、编译和相关测试共同降低误改风险；编译通过不证明转换等价。
上表是形状统计，不是可迁移数量；后续引用、行长等条件仍会过滤候选。先看真实 dry-run 收益，再决定是否扩展工具。

决定 3（同步文档）：错误策略 §5 中“无附加语义时使用 `Result<T>::Err(std::move(child).TakeError())`”
一句改为“无附加语义的纯传播使用 `DUCT_TRY` / `DUCT_TRY_ASSIGN`；只有分支里还要做清理、日志或聚合次级错误时
才显式写 `Result<T>::Err(std::move(child).TakeError())`”。该修改归工具批次一并完成。

决定 4（测试断言）：现有 16 行 `Contexts().size()` 断言（`tests/unit/core/test_result.cpp` 约 7 处、
`test_application_render_path_lifecycle.cpp` 4 处、`test_project_manager.cpp` 1 处、
`test_application_resource_root.cpp` 1 处）。`test_result.cpp` 测的是宏本身，不受影响。
其余只有当被迁移的调用恰好在其被测路径上时才会变化：允许把期望值增加“该路径新增的宏帧数”，
必须在交付中列出每处改动及其对应的被迁移调用；差值对不上就停止报告，不得改成 `>=`。

### 15.2 转交 prompt：工具批次

你负责按已定合同施工，不重新设计 Result、宏或错误策略。不使用 skill，不启动子 agent。
仓库 `D:\project\Duct Engine`，PowerShell。先核对 git 状态，保留其他会话的修改；
不 reset/clean/stash/add/commit/push。本批只允许新建工具与测试文件，并修改错误策略的一句话，
真实生产 `.cpp` 只读；看到生产代码问题不顺手修改。完成后停止，交回验收。

**允许修改的文件**

- 新建 `tools/migrate_result.py`，单文件、标准库，目标 300 行以内；不为凑行数省略边界处理，不建包、不建通用重构框架。
- 新建 `tools/tests/test_migrate_result.py`，fixture 直接写在测试内的字符串里，不建 fixture 目录。
- `docs/architecture/01-core/error-policy.md` §5：只改 15.1 决定 3 指定的一句。

**匹配合同（三种形状，其余一律跳过并给出原因）**

以“连续的语句块”为单位匹配，允许行间只有空白。`r`、`v`、`expr`、`X` 为占位：

```cpp
// A / C
auto r = expr;
if (r.IsErr()) {
    return X::Err(std::move(r).TakeError());                    // A
    return [duct::]PropagateError(std::move(r).TakeError(), "literal");  // C
}
// B（A 或 C 之后紧接）
[const] auto v = std::move(r).Unwrap();
```

输出（保持 `auto r` 行的缩进）：

- A/C 无值：`DUCT_TRY(expr);` 或 `DUCT_TRY(expr, "literal");`
- B：`DUCT_TRY_ASSIGN(auto v, expr);` / `DUCT_TRY_ASSIGN(const auto v, expr, "literal");`

先做轻量词法扫描：识别行/块注释、带转义的普通字符串和字符字面量、带自定义分隔符的原始字符串，
以及预处理指令及其续行；保留原文偏移和换行。语句候选必须位于代码中，作用域和括号匹配忽略上述非代码内容；
上下文字面量按原文校验。不展开宏、不建 AST；词法边界无法确定的文件跳过并报告。

前置条件：

1. `auto r = expr;` 与 `if` 相邻；`auto` 不带 `const`/`&`/`static`；`expr` 在同一行、圆括号平衡、
   不含 `{`、`}`、`;`、`?`、lambda `[`、`=`（避免赋值/捕获/初始化列表）；只接受形如 `Name(...)`、
   `obj.Name(...)`、`obj->Name(...)`、`ns::Name(...)` 的单个调用表达式，末尾必须是 `)`。
2. `if` 行严格是 `if (r.IsErr()) {`，分支体恰好一条 `return`，随后一行 `}`；无 `else`。
3. A 的返回值 `X::Err(...)`：`X` 为 `Result<...>`、`duct::Result<...>`、`::duct::Result<...>` 或
   函数体所在 `using` 后的同类别名；实参恰好是 `std::move(r).TakeError()`。
4. C 的 `"literal"` 是单个普通窄字符串字面量，无拼接、宏、原始字符串、动态表达式或第三个参数。
5. B 的 `v` 是新声明的具名非引用局部；不支持 `v = ...` 赋值既有变量、成员、结构绑定、`emplace`。
6. 在 `r` 声明所属的最内层花括号块内（从声明行向前找未闭合的 `{`，向后匹配到对应 `}`），
   `\br\b` 的出现次数恰好等于匹配区间内的出现次数。多一处就跳过 `r_used_elsewhere`。
   引用计数仍可把字符串和注释内的同名文本计入，宁可误跳过，但不得用其中的花括号确定作用域。
7. 匹配区间及其前后各一行不得与注释或预处理指令（含续行）相交，否则跳过 `comment_or_directive`；
   不能仅凭这些行里是否出现起止符号判断。字符串中的代码样例不作为候选。
8. 生成行 ≤100 列；超过跳过 `too_long`，不做换行，留给人工。
9. 文件必须已 `#include "engine/core/error/result_macros.h"`。若没有但有
   `#include "engine/core/error/result.h"`，在其后一行插入 macros include；两者都没有跳过整个文件
   `missing_include`。
10. 不处理 `.h`、`tests/`、`labs/`、`extern/`、`build/`、生成目录；不处理 if-init、`return r;`、
    `TakeError().Code()`、`WithRelated`、日志、清理，也不需要为它们造分类名，只统计为 `other_shape`。

不修改错误文本、分类、native code、根因或 related；已有 `DUCT_TRY(_ASSIGN)` 不重写。

**CLI 与写入边界**

```text
python tools/migrate_result.py --paths engine/ui/dgui --dry-run
python tools/migrate_result.py --paths engine/ui/dgui --apply
```

默认 dry-run；`--paths` 必填，可多个文件/目录。dry-run 输出统一 diff、每文件命中数、
跳过原因计数（按上面的原因名分开），不写任何文件。apply：只接受 Git 已跟踪的普通文件，
拒绝候选文件自身有 staged/unstaged 改动（不因无关文件 dirty 拒绝整批）；按字节读写，
保留原换行风格、BOM 与末尾换行；同文件替换按位置逆序执行；连续运行第二次必须零 diff。
apply 后对每个改动文件运行一次 `clang-format -i --lines=起:止` 仅限改动行，不做全文件格式化。
本批对生产目录只允许 dry-run；apply 只对测试里的临时目录执行。

**测试**

`tools/tests/test_migrate_result.py` 用 pytest，最少覆盖：A、B、C 各一个成功样本；const auto；
同文件两个相邻候选；`r` 后续再用一次被拒；同名不同作用域两个 `r` 各自独立判定；
`else`、if-init、日志行、`return r;`、`Err(TakeError().Code(), ...)`、拼接 context、注释在区间内、
`#ifdef` 在区间内各被拒且原因名正确；`too_long`；缺 include 的插入与整文件跳过；
CRLF 与 LF 各一份保持原样；apply 两次幂等；dirty 候选文件被拒。
补充词法边界样本：起止符距候选超过一行的块注释和原始字符串内的伪代码不得命中；
转义引号、字符/字符串中的花括号不得干扰作用域；预处理续行内不得命中；词法未闭合时跳过文件。
测试运行 `clang-format` 时如果环境找不到可执行文件，该单项 skip 并说明，不静默通过。

**验证与交付**

```powershell
python -m pytest tools/tests/test_migrate_result.py -q
python tools/migrate_result.py --paths engine/ui/dgui editor-app/app --dry-run
git diff --check
```

dry-run 汇报每种形状真实命中数与各跳过原因计数、耗时；各贴一个真实 A/B/C 命中样本。
某形状命中为零如实报告，不放宽条件凑数。预算：工具实现与测试 2 小时，dry-run 10 分钟。

交付：工具与测试 diff、错误策略一句改动、pytest 结果、dry-run 摘要、
一行“摩擦/缺口”（工具目前不支持什么、主要跳过原因是什么）。完成后等待验收，不进入 15.3。

### 15.3 转交 prompt：模块 apply 批次（工具验收后逐批派发）

下表是早期扫描优先级，不是一次 apply 的范围。实际可迁移批次以 §15.5 的 dry-run 为准；
Rendering / Platform / Application 当前精确形状命中为 0，不设空批。
判断者根据 dry-run 实际命中量、diff 审阅量和共同构建/测试目标
划分不重叠的批次，派发时列明文件或子目录、实际目标及相关测试；也可按当时 dirty 状态调整。
同一验证目标下的改动尽量集中，避免重复构建；范围过大则按子模块拆分。执行者只做被派的那一批。

| 扫描顺序 | 路径 | 主要文件（`.IsErr()` 数） |
|---|---|---|
| 1 | `engine/ui` | dgui_controls.cpp 140 |
| 2 | `editor-app/app` | scene_context_deck_surface 113、animation 96、material 91、profiler 75、inspector 68、global_toolbar 52 |
| 3 | `engine/rendering` | editor_render_path 102、d3d12_device_memory 92、forward_render_pipeline 84、render_residency_manager 65、d3d12_command_list 55 |
| 4 | `engine/platform` | imgui_viewport_owner_internal 68、window_sdl3 56 |
| 5 | `engine/application`、`engine/scene`、`engine/resource`、`engine/serialization` 及其余 engine 目录 | 各文件较少 |
| 6 | `runtime-app` | — |

每批执行者步骤：

1. 核对 git 状态，本批路径下不得有其他会话的未提交修改；有则停止报告，不 stash。
2. `--dry-run` 读 diff：逐个确认替换只删除了局部变量与分支、表达式原样折叠；有疑问的文件用 `--paths` 排除，
   并在交付里列出。
3. `--apply`，再 `--dry-run` 确认零命中。
4. 构建并验证派发时指定的受影响目标与相关测试；产品可执行按受影响的集成路径安排验证，
   同一组改动可合并进行，不机械地每小批重复。判断者从当前 CMake 接线确定目标，执行者核对；
   接线不符时报告并修正事实，不发明目标名。先用 Ninja `-n` 预览再构建。
   命令模板见 §14“验证范围和操作”，只换目标名；不并发 Ninja、不新建构建树。
   出现与转换相关的编译或行为错误时，定位原因，撤回对应转换并保留其他改动，记入摩擦；
   若暴露匹配规则的系统性缺陷，暂停后续 apply，先修工具，不修改业务行为来迁就转换。
5. 运行该模块 CTest 或直接运行测试程序（§14 的两种入口）；`python tools/check_error_policy.py --root .`；
   `git diff --check`。
6. 15.1 决定 4 的测试断言若失败，按其规则修改并逐条列出对应；对不上则停止。
7. 交付：diff 统计（文件数、替换数、跳过原因计数、回退数）、构建与测试目标名及数量、skip 情况、
   一行“摩擦/缺口”。不提交、不推送、不开始下一批。

editor-app 的具体批次若无相关单元测试目标，验证为 `duct_editor` 构建成功 + 沿现有 UI 预览/编辑器启动检查，
按 OVR 中 editor-ui 的现行门禁执行；人工视觉验收由用户保留。

### 15.4 首批 DGUI apply 独立验收（2026-09-09）

Codex已逐处核对三个文件的12次转换（Canvas 8、DockTopology 2、Gizmo 2；A=11/B=1/C=0），接受本批生产改动。11处A均为Result<void>校验/End的直接传播，没有删掉日志、清理、错误文案或更改判断顺序。唯一B保留activeIdScope的生命周期与显式End；IdScope移动构造清空源对象，宏内移出值的Result析构不会再次关闭scope。新增空文本source_location帧按15.1决定1接受，不声称错误上下文数量完全不变。

核对102步具名构建日志及177/177 CTest通过记录；未重复构建或运行测试。直接exe的DLL缺失失败不能写成通过，正式结果采用CTest launcher。三文件git diff --check通过。验收源码hash及日志路径保存在build/verification/result-dgui-first-apply/codex-review.json。

测试覆盖按行为而非文件名判断：DrawContracts/Gizmo覆盖Canvas相关路径，没有test_dgui_canvas.cpp不构成本批阻塞。已有测试不证明新增位置帧计数，是否增加该计数由已批准的宏合同决定，不为本批重复新增相同断言。

本次只验收三份生产diff，不自动接受工作树内migrate_result工具/工具测试及错误策略的独立改动，也不授权下一批或提交。剩余r_used_elsewhere/other_shape不是都该机械转换，不为提高命中数放宽工具规则。摩擦/缺口：工具对后续引用和非标准形状保守跳过；后续批次应按共同验证目标集中派发，避免重复构建。

### 15.5 全仓剩余盘点与建议批次（2026-09-09）

Include 规则已修正（本轮）：普通 `.cpp` 在无条件项目 quoted include 区可插入
`#include "engine/core/error/result_macros.h"`；不删不重排；已有则不重复；无命中不加；
条件 include / 无安全插入点 / 模块单元 / 词法异常仍跳过 `missing_include` 并给出子原因。
A/B/C 形状未放宽。未改宏、错误策略或生产源码。

官方 dry-run：`python tools/migrate_result.py --dry-run --paths engine editor-app runtime-app`。
pytest：`python -m pytest tools/tests/test_migrate_result.py -q` → 46 passed / 13.79s。
工具独立验收仍待 Codex。清单：`build/verification/result-migration-inventory/`。

| 集合 | A | B | C | 文件 |
|---|---|---|---|---|
| 原 124 处（仍在） | 109 | 15 | 0 | 37 |
| include 规则新增 | 267 | 36 | 4 | 97 |
| **当前可迁移合计** | **376** | **51** | **4** | **134** |

已完成 3 个 DGUI 文件（dirty，剩余 0）。dirty 未扫描 0。`missing_include=0`。跳过：`other_shape=3269` `r_used_elsewhere=714` `comment_or_directive=23` `too_long=4`。runtime-app 仍为 0。

**类型疑点（形状 A 折成只接受 `Result<void>` 的 `DUCT_TRY`）：** 同文件可证明 expr 为 valued 的 5 处见 `typed_a_valued.tsv`。建议 apply 前排除：
`dgui_scoped_dock_layout.cpp:452/477`、`d3d12_adapter.cpp:224`、`editor_scene_context_deck_surface.cpp:1311`、`editor_workspace_layout_ops.cpp:947`。
另 220 处 A 无法从同文件判定，待人工裁定；不能以编译 static_assert 当等价证明。未改宏。

建议 8 批（按共同库/测试目标，每库 `.cpp` 只出现一次）。精确文件在 `remaining-hits.tsv`。本表是初始候选分组；各批按实际受影响的后端、平台、资源同步及可见行为合同裁定门禁，不以“纯文本折叠”或是否主张渲染正确性自动豁免。

| 批 | 文件 | A/B/C | 构建目标 | CTest |
|---|---|---|---|---|
| B1 | 17 | 81/11/1 | `duct_dgui` `duct_imgui_backend` `duct_ui_runtime` `duct_ui_theme` `duct_test_dgui` `duct_test_dgui_dock_contracts` `duct_test_imgui_texture_registry` `duct_test_imgui_font_atlas` `duct_test_imgui_platform_input` `duct_test_imgui_viewport_backend` `duct_test_imgui_viewport_callbacks` `duct_test_imgui_rhi_renderer` `duct_test_ui_runtime` `duct_test_ui_theme` | `--test-dir build/debug-msvc-ninja/tests/unit/dgui`；`.../imgui_backend`；`.../ui_runtime`；`.../ui_theme` |
| B2 | 21 | 84/5/0 | `duct_editor_surfaces` `duct_editor_widgets` `duct_test_editor_surfaces` `duct_test_project_manager_surface_layout` `duct_test_editor_widgets` | `--test-dir .../editor_surfaces`；`.../editor_widgets` |
| B3 | 26 | 50/10/2 | 按 §15.16：`duct_editor_app` `duct_editor_framework` 加 21 个具名测试；名单见 `B3.md` §4，不构建全部 editor_app gtest | `--test-dir .../editor_app`；`.../editor_framework`。决定 4：`test_project_manager` 的 `Contexts().size()` 对不上则停 |
| B4 | 8 | 26/1/0 | 按 §15.20：`duct_platform` `duct_startup_presentation` `duct_test_native_dialog` `duct_test_sdl3_event_converter` `duct_test_startup_window_model` | `--test-dir .../platform`、`.../platform_sdl3`、`.../startup_presentation`，分别 `^target(::|$)`；startup 包含真实隐藏 HWND 用例 |
| B5 | 14 | 40/5/0 | `duct_rhi_d3d12` 与 `tests/unit/rendering/CMakeLists.txt` 中全部 `duct_test_d3d12_*` | `--test-dir .../rendering` `-R "^duct_test_d3d12_"` |
| B6 | 12 | 25/7/0 | `duct_rhi_vulkan` 与 `tests/unit/rendering_vulkan/CMakeLists.txt` 中全部 gtest | `--test-dir .../rendering_vulkan` |
| B7 | 21 | 40/3/1 | 见 SUMMARY.md 具名 rendering 测试列表 | `--test-dir .../rendering` 加该名单 `-R` |
| B8 | 15 | 30/9/0 | `duct_test_startup_transaction` `duct_test_application_render_path` `duct_test_application_resource_root` `duct_test_scene_subtree_snapshot` `duct_test_scene_serializer` `duct_test_project_config` `duct_test_mesh_resource` `duct_test_material_resource` `duct_test_environment_resource` `duct_test_asset_manifest_mount` `duct_test_editor_project` `duct_test_simulation_domain` `duct_test_binary_writer` `duct_test_replication_announce` `duct_test_replication_id_map` | 各模块 `--test-dir` + `-R "^name$"`。决定 4 覆盖 `duct_test_application_render_path` / `duct_test_application_resource_root` |

**B1 精确文件（建议下一批，待 Codex 验收工具后）：**
`dgui_controls.cpp` 51、`dgui_widgets.cpp` 12、`dgui_dock_runtime.cpp` 7、`imgui_viewport_owner_internal.cpp` 4、`imgui_backend.cpp` 3、`dgui_frame.cpp` 2、`dgui_scoped_dock_layout.cpp` 2（建议整文件暂缓，两处均为 valued-A）、`imgui_rhi_renderer.cpp` 2、`imgui_texture_asset.cpp` 2、`dgui_auxiliary_host_window.cpp` 1、`dgui_context.cpp` 1、`dgui_draw.cpp` 1、`dgui_id.cpp` 1、`dgui_virtual_list.cpp` 1、`imgui_texture_registry.cpp` 1、`ui_scale_environment.cpp` 1、`ui_theme.cpp` 1。路径均在 `engine/ui/` 下对应子目录。

停止：范围内 dirty；dry-run 非纯折叠；转换引起编译/行为错误（含 DUCT_TRY static_assert）；决定 4 对不上；匹配规则系统性缺陷。本盘点停止在待 Codex 验收工具并集中裁定。

### 15.6 include修正交付复核（Codex，2026-09-09）

本次接受include插入规则的修正方向及盘点结果作为候选输入；不批准整表直接apply。Codex核对find_includes/transform_text及错误策略diff，补跑tools/tests/test_migrate_result.py：46 passed（7.07秒）。未构建引擎、未改生产源码、未提交。当前431处/134文件是形状候选，不是431处已经证明可安全转换；原124处和新增307处分开记录。

实际阻塞是类型：五处已证实的valued-A必须保留原写法；220处A缺少返回类型证据，不能默认批准。C中生成DUCT_TRY的候选同样要求Result<void>，不能只核查A。B须确认原Unwrap后的值生命周期及宏实参合法。工具当前只应视为需先审diff的文本转换器，不是可无人审查运行的安全重构器；本轮不要求增加Clang前端、放宽宏或制造丢弃值的临时变量。

后续类型核实按实际callee去重，优先查声明/限定名/接收者类型；同一个确定的函数声明可复用于多个调用点，重载须区分。先完成B1的候选与返回类型证据即可裁定B1，不必让全部220处成为首批开工前提；其余随对应批次核实。只批准已证实的具体位置，mixed文件不能整文件盲apply带入被排除项。

验证表另需纠正：gtest过滤器使用^target(::|$)，不能使用^name$漏掉discovery cases；B3/B5/B6的“全部相关gtest”需展开为具体target列表后再派发。不因声称纯文本折叠自动免除模块要求的真实后端门禁，按受影响合同核对是否适用。当前八批是建议分组，不是八批执行授权。

摩擦/缺口：工具识别文本形状、不解析返回类型；以去重声明核实和精确范围控制弥补，不把编译static_assert当作唯一正确性证明。

### 15.7 B1开工前核实（2026-09-09）

未重做全仓盘点、未 apply、未 configure/build/CTest、未改工具。范围仅 `remaining-hits.tsv` 的 `B1-dgui-ui-foundation`（93 处 / 17 文件）。精确表：`build/verification/result-migration-inventory/B1.md`、`b1-sites.tsv`、`b1-callees.tsv`、`b1-file-hashes.tsv`。行号绑定当前 SHA-256；hash 变化则本表作废。

对全部将生成 `DUCT_TRY` 的 A/C 查了实际 callee 声明。49 个去重声明（重载、模板、不同接收者已分开；四个 TU 的 `ValidateContext` 是四个函数）。B 的 11 处核对了 Unwrap 目标、IdScope 移动析构（复用 §15.4）以及宏实参合法性。

| 集合 | 数量 |
|---|---|
| B1 总候选 | 93（A=81 B=11 C=1） |
| 建议执行 | 87 |
| 保留 | 6 |
| 待判断 | 0 |

保留六处（valued，不改宏、不发明丢弃变量）：`dgui_scoped_dock_layout.cpp:452/477`（已知）、`dgui_context.cpp:179` `AtlasInfo`→`Result<IconAtlasDesc>`、`imgui_rhi_renderer.cpp:598` `EnsurePipeline`→`Result<PipelineHandle>`、`imgui_viewport_owner_internal.cpp:1622/1645` `SetPointerCapture`→`Result<PointerCaptureUpdateOutcome>`。

执行切分：13 个无 keep 文件可 `--paths` 整文件 apply（84 处）。整文件排除 `dgui_scoped_dock_layout.cpp`、`dgui_context.cpp`。mixed 只能按位置改：`imgui_rhi_renderer.cpp:117` 与 `imgui_viewport_owner_internal.cpp:1339/1343`；禁止整文件 apply 带入 keep 行。不改已验收三份 DGUI、不改 `migrate_result.py`。

验证（CMake 具名接线，本轮未跑）：构建 `duct_dgui` `duct_imgui_backend` `duct_ui_runtime` `duct_ui_theme` 及十个 gtest target（名单见 B1.md）。CTest 过滤器 `^target(::|$)`，分 `--test-dir` `tests/unit/dgui`、`imgui_backend`、`ui_runtime`、`ui_theme`。另 `check_error_policy.py` 与 apply 文件 `git diff --check`。OVR-004/007/008 无新 API/视觉，不附目录门禁。testing-gates GPU 仅在主张渲染正确性时适用；`classify_changed_paths.py` 不含 `engine/ui/**`。error-policy §9 全仓 Result 模型门槛不套到本批折叠。复用 §15.4 三文件证据，不重做那些 diff。

待 Codex 一次裁定本表后再授权 apply。停止：hash 漂移、dry-run 非纯折叠、keep 被整文件带入、要改宏/发明丢弃变量、主张渲染正确性却未附 GPU。

### 15.8 Codex B1执行裁定（2026-09-09）

批准b1-sites.tsv中87个approve位置，6个keep位置保留。核对17份文件hash全部一致，A/C的void声明证据及11处B的替换实参；沿用已核对的IdScope移动合同。允许本批使用现有工具执行13个无keep文件的84处转换，另外两份mixed文件仅手工执行表中3处批准位置；不为本批修改工具或宏，不将本裁定解释为全仓工具自动apply授权。

执行范围、排除位置与具名验证目标采用B1.md。构建命令使用一次--target后列全部目标；各CTest过滤器分别发现非零，再分四目录集中运行，不逐转换构建。因本批不改变GPU命令、绑定、资源状态、渲染算法或视觉表达，验证采用所列CPU/ImGui测试；若实际diff或失败暴露这些合同变化，暂停扩大范围并重新确定门禁，不能仅靠“不主张渲染正确性”豁免。已完成三文件保持，不重新apply。

本次未运行构建/CTest、未改生产源码、未提交。执行者整批完成后交Codex验收，不提交、不推送、不开始B2。摩擦/缺口：现有工具无法按位置排除，因此mixed文件的3处使用精确人工编辑并逐位置核对，不增加工具框架。

### 15.9 B1执行交付（待Codex验收，2026-09-09）

按 §15.8 执行完毕，未提交、未推送、未开始 B2。开工时 `b1-file-hashes.tsv` 17 份全部一致。未改工具、宏、错误策略、`dgui_context.cpp` / `dgui_scoped_dock_layout.cpp`、已验收三份 DGUI。

- 13 个无 keep 文件一次 `python tools/migrate_result.py --apply --paths …`：84 处（A=73 B=11）。
- mixed 手改 3 处：`imgui_rhi_renderer.cpp:117` `ValidatePackageForBackend`；`imgui_viewport_owner_internal.cpp` `SetSizeConstraints` / `SetChromeMode`。各文件仅加 `result_macros.h`。
- 87 个 approve 的拟替换文本均已出现在对应文件；6 个 keep 的原表达式仍在且未包 `DUCT_TRY`（EnsurePipeline 第一循环、两处 SetPointerCapture、scoped-dock 两处、AtlasInfo）。
- B1 15 文件 diff：`102 insertions / 359 deletions`。

构建（一次 `--target` 后列全部目标，47/47，watchdog exit 0，02:47）：
`build/watchdog-logs/20260909-202002-with_msvc_env.out.log`

CTest `-N` 各过滤器非零：dgui 126+51、imgui 21+14+16+31+2+8、ui_runtime 15、ui_theme 8。四目录运行 177+92+15+8=292 passed / 0 failed：
`build/watchdog-logs/20260909-202223-with_msvc_env.out.log`

`python tools/check_error_policy.py --root .` 通过；15 个 B1 文件 `git diff --check` 通过。未跑 GPU。清单摘要：`build/verification/result-migration-inventory/b1-apply-result.md`。

摩擦/缺口：工具不能按行排除，mixed 3 处手改；构建 `duct_dgui` 会重编已验收三文件，其 diff 仍属 §15.4，不纳入本批。待 Codex 读实际 diff 验收。

### 15.10 Codex B1验收（2026-09-09）

B1已验收待提交：87处批准转换完成，6处保留。独立从HEAD按b1-sites.tsv位置重建预期文本，不调用迁移工具；17份范围文件的代码token及注释/字面量一致（允许批准的宏include和格式空白），其中15份实际修改。mixed两文件diff另行核对，仅批准3处折叠。验收hash保存在build/verification/result-migration-inventory/b1-codex-review.json。

核实47/47具名构建结束记录；四组CTest日志为177+92+15+8=292通过。未重复构建/测试，未运行GPU或人工UI；本批未改变GPU命令/资源绑定/视觉算法。此前工具测试与首批三文件保留各自证据，不混算本批。未提交、未推送、未执行B2。摩擦/缺口：mixed位置仍需精确编辑；保留带值Result的六处是正式裁定，不是漏改。下一批进入B2类型核实与精确范围裁定，不重做全仓盘点。

### 15.11 B2开工前核实（2026-09-09）

未重做全仓盘点、未 apply、未 configure/build/CTest、未改工具/宏。范围仅 `remaining-hits.tsv` 的 `B2-widgets-surfaces`（89 处 / 21 文件）。B1 已在 `18dd68b5` 提交，工作树干净；行号绑定当前 SHA-256。精确表：`build/verification/result-migration-inventory/B2.md`、`b2-sites.tsv`、`b2-callees.tsv`、`b2-file-hashes.tsv`。

对全部将生成 `DUCT_TRY` 的 A 查了实际 callee 声明；59 个去重声明（匿名 namespace/TU 局部 helper 各为独立函数；`flushDivider` 是 lambda；引擎 API 共享声明无重载）。B 的 5 处核对了 Unwrap 目标、IdScope 移动析构（复用 §15.4/§15.7）以及宏实参合法性。宏经 `PropagateError` 的 `ErrorPropagation` 转换算子可返回任意 `Result<T>`，已核对本批多个在外层带值返回函数中的 A。

| 集合 | 数量 |
|---|---|
| B2 总候选 | 89（A=84 B=5 C=0） |
| 建议执行 | 88 |
| 保留 | 1 |
| 待判断 | 0 |

保留一处（valued，不改宏、不发明丢弃变量）：`editor_scene_context_deck_surface.cpp:1311` `SceneContextDeckTool`→`Result<SceneTool>`。

执行切分：20 个无 keep 文件可 `--paths` 整文件 apply（82 处）。唯一 mixed 文件 `editor_scene_context_deck_surface.cpp` 只能按位置手改 6 处（415/593/598/603/1342/1355）并补 include，禁止整文件 apply 带入 1311。6 个文件缺 `result_macros.h` include，按既有规则插入（deck 随手改一并插入）。

验证（CMake 具名接线，本轮未跑）：构建 `duct_editor_surfaces` `duct_editor_widgets` `duct_test_editor_surfaces` `duct_test_project_manager_surface_layout` `duct_test_editor_widgets`。CTest 过滤器 `^target(::|$)`，分 `--test-dir` `tests/unit/editor_surfaces`、`editor_widgets`。另 `check_error_policy.py` 与 apply 文件 `git diff --check`。OVR-004/007/008 无新 API/视觉；testing-gates GPU 仅在主张渲染正确性时适用；决定 4 断言两测试目录均无。复用 B1 已验收证据，不重做那些 diff。

待 Codex 一次裁定本表后再授权 apply。停止：hash 漂移、dry-run 非纯折叠、keep 被整文件带入、要改宏/发明丢弃变量、主张渲染正确性却未附 GPU。摩擦/缺口：同 B1——工具不能按行排除，mixed 1 文件 6 处需精确人工编辑并逐位置核对。

### 15.12 Codex B2执行裁定（2026-09-09）

批准b2-sites.tsv中88个approve位置，保留SceneContextDeckTool的1个keep。21份文件hash当前一致；核对去重callee声明与既有宏/IdScope合同。20份无keep文件允许一次工具apply共82处，context_deck仅精确编辑批准6处及宏include。不得把清单外同形分支带入，不改工具/宏/业务逻辑。

采用B2.md所列两库和三个具名测试目标，整批改完统一增量构建；两个目录集中CTest，每个过滤器先确认发现非零。没有API/绘制/资源合同变化则不额外跑GPU或人工视觉；发生实际合同变化或无法归因的失败须暂停对应项重新裁定。保留其他任务脏树。完成后待Codex验收，不提交、不推送、不开始B3。

当前总进度：试点及B1已验收；B2仅批准开工，不计完成；B3至B8待处理。本轮只核实与裁定，未构建/测试/改生产代码。摩擦/缺口：唯一mixed文件按位置编辑，不能整文件apply。

### 15.13 B2执行交付（待Codex验收，2026-09-09）

按 §15.12 执行完毕，未提交、未推送、未开始 B3。开工时 `b2-file-hashes.tsv` 21 份全部一致；未改工具、宏、错误策略、B1 或试点文件。

- 20 个无 keep 文件一次 `python tools/migrate_result.py --apply --paths …`：82 处（A=77 B=5）。
- mixed 手改 6 处 + include：`editor_scene_context_deck_surface.cpp` `DrawSectionHeader`(416)、`Fill`×3(591/593/595)、`ValidateDesc`(1331)、`DrawHeader`(1341)；仅加 `result_macros.h`。
- 88 个 approve 的拟替换文本逐文件核对：git diff 新增 DUCT_TRY 行数 = 88/88（`_b2_proof.py`，逐文件 OK）。1 个 keep（`SceneContextDeckTool`）原表达式仍在且未包 `DUCT_TRY`（行号随折叠移位至 1300）。
- 6 个文件补 `result_macros.h` include：context_toolbar、deck、compact_divider、dock_empty_state、inspector_section_header、tool_rail（位置与工具整文件 apply 输出一致）。
- B2 21 文件 diff：`94 insertions / 357 deletions`。
- 清单外同形点未纳入：tool_rail 第二处 `scope.End()`（326 折叠后由 r_used_elsewhere 遮蔽消失而浮现，现 530 行）保持原写法；dry-run 后仅剩该点 + deck keep 两个可识别残留。

构建（一次 `--target` 后列全部目标，5/5，watchdog exit 0，03:36）：`build/watchdog-logs/20260909-213714-with_msvc_env.out.log`。

CTest `-N` 各过滤器非零：editor_surfaces 205、editor_widgets 111。两目录运行 205+111=316 passed / 0 failed：`build/watchdog-logs/20260909-214028-with_msvc_env.out.log`（editor_surfaces）、`20260909-214049-…`（editor_widgets）。

`python tools/check_error_policy.py --root .` 通过；21 个 B2 文件 `git diff --check` 通过（exit 0，仅 LF/CRLF autocrlf 提示）。未跑 GPU 或人工 UI；无新 API、无渲染/资源合同变化；两测试目录无决定 4 断言。清单摘要：`build/verification/result-migration-inventory/b2-apply-result.md`。

摩擦/缺口：工具不能按行排除，mixed 1 文件 6 处精确手改并逐位置核对；工具折叠会使先前被同名变量遮蔽的同形点浮现（tool_rail 第二处 `scope.End()`），属清单外按指示保留。待 Codex 读实际 diff 验收。

### 15.14 Codex B2验收与总进度（2026-09-09）

B2验收通过，待提交。独立从HEAD按b2-sites.tsv位置重建88处转换，不导入工具/执行者proof；21文件代码token、注释、字面量均吻合，仅允许批准include与格式空白。SceneContextDeckTool的keep和tool_rail清单外End保持原文。源码hash存build/verification/result-migration-inventory/b2-codex-review.json。

核实两目录CTest日志205+111=316通过。构建交付“5/5”指五个请求目标，实际日志为97/97 Ninja步骤，不能写成仅五步；记录据此更正。git diff --check通过。本次未重复构建/测试、未提交或推送。

总进度：试点12处已验收；B1改87/保留6已验收且现已提交18dd68b5；B2改88/保留1已验收且现已提交f116952b。正式批次2/8完成，累计改187处、正式保留7处；原清单剩余B3至B8共249个候选待处理。新浮现的清单外点单独记录，不暗中计入既定总数，不为单点再开构建。下一批B3先做类型核实与精确范围裁定，不重做全仓盘点。摩擦/缺口：同名变量过滤会在折叠后暴露新候选，本次保留，不将其误报为工具幂等零命中。

### 15.15 B3开工前核实（2026-09-09）

未重做全仓盘点、未 apply、未 configure/build/CTest、未改工具/宏。范围仅 `remaining-hits.tsv` 的 `B3-editor-app-framework`（62 处 / 26 文件），当前扫描与清单一致（无漂移）。B1/B2 已提交（`18dd68b5`/`f116952b`），工作树干净。精确表：`build/verification/result-migration-inventory/B3.md`、`b3-sites.tsv`、`b3-callees.tsv`、`b3-file-hashes.tsv`。

对全部将生成 `DUCT_TRY` 的 A/C 查实际 callee 声明；44 个去重声明（TU 局部 helper、局部 lambda `abortFrame`×13/`validateControl`×3、跨文件自由函数与成员调用按接收者区分）。C 2 处经核 `DUCT_TRY(expr,"字面量")` 与原文逐帧等价。B 10 处核对 Unwrap 目标、移动/析构顺序与宏实参。

| 集合 | 数量 |
|---|---|
| B3 总候选 | 62（A=50 B=10 C=2） |
| 建议执行 | 58（A=46 B=10 C=2） |
| 保留 | 4 |
| 待判断 | 0 |

保留四处（valued-A）：`editor_workspace_layout_ops.cpp:947`（已知）、`project_manager_surface_route.cpp:696` `ResolveUserScaleMultiplier`→`Result<float>`、`editor_command_router.cpp:176` `Register`→`Result<CommandId>`、`editor_document_controller.cpp:321` `OpenSceneWithDialog`→`Result<OpenSceneDocumentStatus>`。

执行切分：22 个无 keep 文件可 `--paths` 整文件 apply（52 处）。mixed 2 文件按位置手改 6 处：`project_manager_surface_route.cpp`（365/390/395，keep 696）、`editor_document_controller.cpp`（269/284/303，keep 321，并补 include）。keep-only 2 文件整文件排除：`editor_command_router.cpp`、`editor_workspace_layout_ops.cpp`。8 个文件缺 `result_macros.h` include，按既有规则插入（document_controller 随手改一并插入）。

决定 4：B3 测试范围仅 `test_project_manager.cpp:257` 一处 `Contexts().size()` 断言；错误路径（CreateProject→CreateProjectFromTemplate 手工 WithContext 块）不经过任何 approve 转换点，预期保持 1U，不提前改断言；失败即停。application/render_path 与 resource_root 断言属 B8。

验证（CMake 具名接线，本轮未跑）：构建 `duct_editor_app` `duct_editor_framework` 及 tests/unit/editor_app/CMakeLists.txt 全部 50 个 gtest + `duct_test_editor_viewport` `duct_test_viewport_nav_integration`（54 目标，名单见 B3.md）。CTest 分 `--test-dir` `tests/unit/editor_app`、`editor_framework`，过滤器 `^target(::|$)` 逐个确认非零。另 `check_error_policy.py` 与 apply 文件 `git diff --check`。OVR-004/007/008 无新 API/视觉；testing-gates GPU 仅在主张渲染正确性时适用。未跑 `ctest -N`；执行时先确认发现非零。

待 Codex 一次裁定本表后再授权 apply。停止：hash 漂移、dry-run 非纯折叠、keep 被整文件带入、要改宏/发明丢弃变量、决定 4 断言不符、范围外 dirty。摩擦/缺口：mixed 2 文件 6 处需精确人工编辑；B3 尚未折叠，本轮未见新浮现同形点。

### 15.16 Codex B3执行裁定（2026-09-09）

批准 `b3-sites.tsv` 的 **58 个 approve**（A=46、B=10、C=2），保留 4 个 valued-A。
本次独立核对 26 份源码 SHA-256、44 个 callee 声明、B/C 调用上下文及宏展开；
起点仍为 `f116952b`，仅计划文档有未提交改动。CodeGraph 本次排队后未返回源码，使用定向读取。
未 apply、未构建、未运行 CTest；本裁定不等于 B3 已完成。

**固定范围与行为**

- 22 份无 keep 文件整文件 apply，共 52 处；两份 mixed 文件只编辑批准的 6 处。
  `project_manager_surface_route.cpp` 原行 365/390/395；
  `editor_document_controller.cpp` 原行 269/284/303。行号以匹配的 hash 为前提。
  后者补宏 include；整文件 apply 的另 7 份缺 include 文件由工具补齐。
- `editor_command_router.cpp`、`editor_workspace_layout_ops.cpp` 不改；两份 mixed 文件中的
  `ResolveUserScaleMultiplier`、`OpenSceneWithDialog` 保持手写。不得放宽宏或制造丢弃值变量。
- Workbench 的 13 处 `abortFrame()` 仅折叠内部纯传播块。外层失败分支、清理调用位置、
  清理成功后返回原错误、清理失败时返回清理错误的现有次序均保留；不借本批改变错误聚合政策。
- 两处 `UiFrameSession` 保持同一局部作用域、移动取值及后续 finalize/abort；其 move 构造清空源
  `active_` 等状态，宏临时 Result 不额外持有活动 session。其余 8 个 B 点（启动、路径与
  文档保存/加载）保持原取值方式、const 和依赖对象存活期。
- A/B 新增空文本位置帧按决定 1 接受。C 保留上下文文本与帧数，源码位置随改动移动，
  不宣称 source_location 行号逐字相同。`test_project_manager.cpp` 的 1U 断言保持不变。

**验证裁定：23 个目标，替代原提议的 54 个**

`B3.md` §4 已列出 2 个库、19 个 editor_app 测试和 2 个 editor_framework 测试的最终名单，
并逐项核对当前 CMake 接线和测试源文件。保留启动、PM 路由、产品帧恢复、场景投影、
文档保存/替换、workspace 事务、chrome、settings 和内建绑定覆盖；无关的日志、拖拽工具、
相机计算和 workspace 编解码等独立测试程序不因链接同一静态库而全部重链。

整批改完后：一次具名 Ninja dry-run，一次 watchdog 增量构建；CTest 按两目录集中运行，
每个 `^target(::|$)` 的发现数必须非零。非零发现不代表所有路径已覆盖；产品帧用例如因无显示服务
而 skip 必须列为未执行，不计入通过。保留所有实际失败，不以减少过滤器来绕过失败。
相关检查通过后不重复构建，也不另链 Editor exe。宏/工具未改，不重复其已通过的工具测试。
另跑 `check_error_policy.py` 与本批 diff check。

更正 §15.15 的门禁措辞：是否需要 GPU 门禁取决于实际受影响的后端、渲染输出和资源同步合同，
不取决于执行者是否“主张渲染正确性”。本次限定转换没有改变这些合同，因此不跑 GPU、WSL、
人工视觉或 archmap 生成。若 diff 改变资源存活期、清理次序、绘制或公共合同，停止对应项，
不能以本裁定作为豁免。

交付 `b3-apply-result.md`：58 处逐点对应、4 处保留、include、源码 hash、具名构建结果、
逐过滤器发现/执行/skip 数及错误策略检查。日志放既有 ignored evidence 目录，只回报摘要。
清单外新浮现点只记录；不重新全仓盘点，不提交、推送或开始 B4。范围外 dirty 只要不影响本批
hash/验证即可保留并继续；与本批冲突时停对应项，不把其他任务的存在当作全局停止条件。

总进度仍为 **2/8 已验收**；累计已转换 **187 处**（含试点 12）、正式保留 7 处。
B3 仅批准；原清单 B3～B8 的 249 个候选尚待执行/验收。
摩擦/缺口：mixed 文件按位置处理；现有产品帧测试覆盖恢复与重复 abort，但不是 13 个失败分支
逐个故障注入，也不是成功 GPU session 全链覆盖。此机械批次以逐点等价复核和相关现有测试验收，
不新增大规模故障测试设施；任何与转换不符的结果均停止对应项。

### 15.17 B3执行交付（待Codex验收，2026-09-09）

按 §15.16 执行完毕，未提交、未推送、未开始 B4。开工时 `b3-file-hashes.tsv` 26 份全部一致；
起点 HEAD `f116952b`，范围外仅计划文档未提交。

- 22 个无 keep 文件一次 `--apply`：52 处（A=40 B=10 C=2）。
- mixed 手改 6 处 + include：`project_manager_surface_route.cpp`（365/390/395，keep 696）、
  `editor_document_controller.cpp`（269/284/303 + include，keep 321）。
- 58 approve 逐文件核对：diff 新增 DUCT_TRY 行数 58/58（`_b3_proof.py`，24 文件 OK）。4 个 keep 原样。
- 8 文件补 `result_macros.h` include。B3 diff：`66 insertions / 244 deletions`（24 文件）。
- Workbench 13 处 abortFrame 逐段核对：仅折内部纯传播块，外层次序/清理/返回原错误保留；
  两处 UiFrameSession 保持作用域与单次 move 进 Finalize/Abort。test_project_manager 1U 断言未改。

构建：Ninja `-n` 预览 185 步；watchdog 增量构建产物齐全（2 库 + 21 测试 exe，23:57–00:01 时间戳，
err 空）。watchdog `.out.log` 在 [95/185] 后捕获停滞（记录缺陷，以产物为证）。

CTest（直接 ctest；with_msvc_env 在持久会话多次初始化失败，vcvarsall 直跑正常，测试自带 runtime
launcher）：editor_app 19 目标 **304/304**、editor_framework 2 目标 **34/34**，共 338/338，0 失败、
0 skip（逐目标发现数见 `b3-apply-result.md`）。`check_error_policy.py` 通过；24 文件
`git diff --check` exit 0。未跑全量/Editor exe/GPU/WSL/benchmark/archmap。

清单外新浮现点只记录：pm_render_path 第三处 `window.End()`（两处 End 折叠后解除 r_used_elsewhere 遮蔽）。

清单摘要：`build/verification/result-migration-inventory/b3-apply-result.md`。总进度仍 **2/8 已验收**，
B3 已执行待 Codex 验收。

摩擦/缺口：mixed 2 文件 6 处手改；watchdog 日志捕获停滞；`with_msvc_env` 初始化在长构建后多次失败故
CTest 改直接 ctest（入口差异需 Codex 知悉）；工具折叠暴露被遮蔽同形点（pm_render_path 第三处
`window.End()`）清单外保留。

### 15.18 Codex B3验收与总进度（2026-09-10）

**B3 验收通过，尚未提交/推送，未开始 B4。** 当前 HEAD 仍为 `f116952b`。
独立以 HEAD 原文和批准位置重建 26 份候选文件，逐 token 比较全部代码、注释及字面量，
仅允许批准折叠、8 个宏 include 和空白差异：58 处转换、4 处保留全部吻合，
24 份源码实际变化 66 insertions / 244 deletions；无清单外源码或测试改动。
Workbench 清理次序、UiFrameSession 作用域及显式 finalize/abort 均保留。
完整源码 hash 与比较结果在 `build/verification/result-migration-inventory/b3-codex-review.json`。

**构建证据更正与补齐：** 执行者的原 watchdog 输出仍止于 95/185，原进程退出状态不能从该日志确认；
产物时间戳和空 stderr 不能独自证明整次构建成功。本次对批准的 23 目标做 Ninja dry-run，
仅剩图标生成一致性检查，无待编译/链接项；随后执行同一组目标，1/1、exit 0，未重新编译或链接。
当前源码与产物的构建检查已闭合，不倒填原构建的退出码。证据：`b3-codex-build-check.json`。

**测试证据补齐：** 原两目录 `Testing/Temporary/LastTest.log` 仅剩起止行，交付目录没有原 CTest
完整输出，故只补跑批准的 21 个过滤器。逐目标发现非零；editor_app 304、editor_framework 34，
合计 **338 passed / 0 failed / 0 skipped**。CTest 实际耗时约 28.16 + 1.20 秒；watchdog 包装
总耗时约 1 分 33 秒，二者分开记录。没有改断言；`test_project_manager` 的 1U 检查通过。
直接 CTest 使用现有测试 launcher，可复用该入口；本次不重试 `with_msvc_env` 或修其初始化问题。
错误策略检查与本批 diff check 通过；未跑全量、Editor exe、GPU、WSL、benchmark、archmap 或人工视觉。

证据在同一 ignored 目录：`b3-codex-test-summary.json`、两份 `b3-codex-*-tests.xml`、
两份 `b3-codex-*-ctest.log` 与 `b3-codex-*-discovery.json`；watchdog 为
`build/watchdog-logs/20260910-002601-python.out.log`，exit 0。
后续批次首次验证就保留具名命令、退出码、CTest 输出或 JUnit，避免日志缺失导致重复执行；
不因本次补证据建立“验收必须重跑”规则。

| 批次 | 原候选 | 已转换 | 保留 | 当前状态 |
|---|---:|---:|---:|---|
| 试点 | 12 | 12 | 0 | 已验收，不计入八批 |
| B1 | 93 | 87 | 6 | 已验收、已提交 |
| B2 | 89 | 88 | 1 | 已验收、已提交 |
| B3 | 62 | 58 | 4 | 已验收、未提交 |
| B4 | 27 | — | — | 待核实/执行 |
| B5 | 45 | — | — | 待核实/执行 |
| B6 | 32 | — | — | 待核实/执行 |
| B7 | 44 | — | — | 待核实/执行 |
| B8 | 39 | — | — | 待核实/执行 |

正式批次 **3/8 已验收**，累计转换 **245 处**（含试点），正式保留 **11 处**；
剩余原清单 **187 个候选**。清单外新浮现点另记，不混入上述完成量。
摩擦/缺口：原构建退出与测试日志缺证已由本次最小检查闭合；wrapper 问题未修，未阻碍当前验收。
mixed 手改与清单外 `window.End()` 保留事实不变；本批不声称增加了 GPU 或逐分支故障注入覆盖。

### 15.19 B4开工前核实（2026-09-10）

未重做全仓盘点、未 apply、未 configure/build/CTest、未改工具/宏。范围仅 `remaining-hits.tsv` 的
`B4-platform-startup`（27 处 / 8 文件），当前扫描与清单一致（无漂移）。B1/B2/B3 已验收（B3 已提交
`57c81377`），工作树干净。精确表：`build/verification/result-migration-inventory/B4.md`、`b4-sites.tsv`、
`b4-callees.tsv`、`b4-file-hashes.tsv`。本轮未启用子 agent，声明与调用块全部直接读取核实。

| 集合 | 数量 |
|---|---|
| B4 总候选 | 27（A=26 B=1 C=0） |
| 建议执行 | 26（A=25 B=1） |
| 保留 | 1 |
| 待判断 | 0 |

保留一处（valued-A）：`startup_window_win32.cpp:476` `ResolvePhysicalLayout`→`Result<PhysicalLayout>`，
成功值未用。其余 A 均核实 callee 返回 `Result<void>`：`Window::Impl::ValidateLive`（共享，12 处）、
`ValidateAbsolutePositionSupport`、`SdlWindowRegistry::BeginRetirement`、
`SdlPointerCaptureController::Release`、`ValidateFilters`、`ValidateSplashSpec/Snapshot`、
`Snapshots::Publish`、`NativeStartupWindowState::ValidateOwnerThread`（4 处）、`ProbeResponsive`。唯一 B：
`thread_win32.cpp:628` `Compositor::PrepareReconfiguration`→`Result<CompositorReconfiguration>`，
Unwrap 目标稍后恰一次 move 进 CommitReconfiguration，失败析构路径不变，native 线程路径已校验。

执行切分：7 个无 keep 文件整文件 apply（19 处）；`startup_window_win32.cpp` mixed 只手改 7 处（182/202/
275/294/309/378/411，keep 476）。8 文件均缺 `result_macros.h`（全 include-rule 原清单），工具可安全插入
（含 win32 `#if defined(DUCT_PLATFORM_WINDOWS)` 条件块前的无条件区）；mixed 文件手改补 include。

错误链断言：platform/platform_sdl3/startup_presentation 测试无 `Contexts().size()` 断言，仅 Code/Message
检查，折叠不改 Code/Message——决定 4 不适用。

验证（CMake 接线，本轮未运行）：构建 `duct_platform` `duct_startup_presentation` 与 3 测试目标
`duct_test_native_dialog`（platform）、`duct_test_sdl3_event_converter`（platform_sdl3，多源含 registry/
retirement/pointer seam）、`duct_test_startup_window_model`（startup_presentation，多源含 win32 fixture，
`no_window`）。CTest 分三个 `--test-dir`，过滤器 `^target(::|$)` 逐个确认非零。覆盖缺口如实记录：
window_sdl3/cursor_sdl3 的 ValidateLive guard 运行期真实窗口状态无 CPU-only 覆盖（需视频驱动/桌面），
本批以编译等价 + 逐块核对为证，不建空 target。另 `check_error_policy.py` 与 apply 文件 `git diff --check`；
不改 GPU/WSL/渲染合同，不安排对应门禁。

待 Codex 一次裁定本表后再授权 apply。停止：hash 漂移、dry-run 非纯折叠、keep 被整文件带入、要改宏/
制造丢弃变量、范围外 dirty。摩擦/缺口：mixed 1 文件 7 处需精确手改；工具对 guard 折叠会移除
`ValidateLive` 等纯校验局部，不影响后续分支语义。

### 15.20 Codex B4执行裁定（2026-09-10）

批准 `b4-sites.tsv` 的 **26 个 approve**（25 A、1 B），保留唯一 valued-A。
已核对当前 HEAD `57c81377`、8 份源码 hash、12 个 callee 声明及调用块；B4 源码干净，
仅本计划有未提交改动。本轮未 apply、构建或测试，裁定不计作已完成。

- 7 份无 keep 文件整文件 apply，共 19 处；唯一 mixed `startup_window_win32.cpp` 仅手改原
  182/202/275/294/309/378/411 行的 7 处。476 行 `ResolvePhysicalLayout` 保持手写。
  8 份宏 include 按工具既定规则插入；mixed 在 `error_code.h` 后、平台 `#if` 前补 include。
- 校验调用、owner-thread 限制、pointer release、retirement、发布与锁的先后顺序保持。
  只折叠纯传播，不改宏/工具/API/线程或窗口生命周期，不扩大到清单外点。
- 唯一 B 的 `CompositorReconfiguration` **不是普通值**，而是 `unique_ptr<Impl>` 管理的仅可移动
  资源 owner。默认 move 转移指针并清空源；Commit 再移动 `impl_`。保留原局部作用域、
  animation/layout 失败时的暂存资源析构，以及提交位置。原 `prepared` 与宏临时 Result
  在同一作用域，取值方式一致，因此批准转换。

**纠正验证描述，保持 5 个具名目标：** `B4.md` 已更正并作为执行清单。
`duct_test_startup_window_model` 虽带 `no_window` 标签，其 Win32 fixture 实际经
`CreateHidden` → factory → `CreateWindowExW` 建立真实隐藏 HWND 和原生线程，并运行 compositor；
隐藏只意味着抑制显示，不意味着没有图形资源。必须执行 target 内已有 DPI 切换成功/失败、
隐藏线程响应/关闭和错误 owner-thread 用例，不能把它们说成纯模型测试或遗漏掉。
允许现有 fixture 创建、关闭自己的隐藏窗口，不改显示策略、不启动 Editor，不代填人工视觉签核。

`duct_test_native_dialog` 覆盖过滤器字符串所有权、后端/operation、缺失 owner 等；其缺失 owner
测试在 `ValidateFilters` 前返回，不能声称直接覆盖本次过滤器校验传播。
SDL registry/pointer 测试也不等于全部真实 `Window::ValidateLive` 状态已覆盖。
这些未直接覆盖的纯传播点以已确认类型、单次求值、返回位置及完整转换差异审查约束；
本批不为低风险折叠添加镜像测试或新窗口测试框架，也不冒充逐分支覆盖。

构建仅 `duct_platform`、`duct_startup_presentation` 与上述 native-dialog、SDL event-converter、
startup-model 三个测试目标。一次直接 Ninja 预览，一次 watchdog 增量构建；CTest 按三目录
分别使用 `^target(::|$)`，每个发现非零后执行，保存命令、退出码、日志和 JUnit。
另跑错误策略与 diff check。原生用例失败/skip 必须列出并停对应验证，不降过滤器或改断言。
不清缓存、不另建树、不因公共库被链接而重链全仓；wrapper 失败先诊断，不原样反复重试。
本次没有平台能力、同步/资源生命周期或可见输出变化，不额外安排渲染器 GPU gate、WSL、
全量、archmap 或人工视觉；target 内原生图形测试仍须执行。实际合同变化则停止对应项。

完成后交付 `b4-apply-result.md`：26 处对应、1 处保留、8 个 include、完整源码 hash、
具名构建/测试结果与实际未覆盖项；日志留在既有 ignored 目录。无关 dirty 保留，冲突时只停相关项。
不提交、推送或开始 B5。总进度仍为 **3/8 已验收**、累计转换 245 处；B4 仅批准开工。
摩擦/缺口：mixed 文件按位置处理；报告中的资源 owner、隐藏 HWND 和过滤器校验覆盖描述已修正，
不改现有测试标签或扩大本批源码范围。

### 15.21 B4执行交付（待Codex验收，2026-09-10）

按 §15.20 执行完毕，未提交、未推送、未开始 B5。开工时 `b4-file-hashes.tsv` 8 份全部一致；
起点 HEAD `57c81377`，范围外仅计划文档未提交。

- 7 个无 keep 文件一次 `--apply`：19 处（A=18 B=1）。
- mixed 手改 7 处 + include：`startup_window_win32.cpp` 原 182/202/275/294/309/378/411；keep 476
  `ResolvePhysicalLayout` 原样（现 456 行）。
- 26 approve 逐文件核对：diff 新增 DUCT_TRY 行数 26/26（`_b4_proof.py`，8 文件 OK）。1 个 keep 原样。
- 8 文件补 `result_macros.h` include。B4 diff：`34 insertions / 105 deletions`（8 文件）。
- 8 文件重扫残留仅 win32 keep 一个可识别形状，无清单外新浮现点。
- 校验/owner-thread/pointer release/retirement/发布/锁顺序保持；唯一 B `CompositorReconfiguration`
  （仅可移动资源 owner）保持原局部作用域、失败析构与 Commit 位置。

构建：Ninja `-n` 预览 31 步；watchdog + 直接 ninja 增量构建 [31/31]，exit 0（01:53）：
`build/watchdog-logs/20260910-005712-ninja.{out,err}.log`（err 空）。
`with_msvc_env.ps1` 本会话再次失败（“input line too long”，诊断=会话已含完整 MSVC 环境，重复
vcvarsall 使 cmd 行超长）；确认 cl/link/INCLUDE/LIB 就绪后改用直接 ninja，未原样重试/清 cache/换全量。

CTest（直接 ctest，三目录；保存输出、退出码与 JUnit）：`duct_test_native_dialog` 16/16、
`duct_test_sdl3_event_converter` 136/136、`duct_test_startup_window_model` 47/47，合计
**199 passed / 0 failed / 0 skipped**。startup 目标含隐藏 HWND fixture（win32/compositor 用例全运行，
无 skip），DPI 成功/失败、线程关闭与错误 owner-thread 用例随 47 全绿，未因 `no_window` 误删。
日志 `b4-*-ctest.log`、JUnit `b4-*-tests.xml` 在 result-migration-inventory。
`check_error_policy.py` 通过；8 文件 `git diff --check` exit 0。未另跑 Editor/GPU gate/WSL/benchmark/
archmap/人工视觉。

清单摘要：`build/verification/result-migration-inventory/b4-apply-result.md`。总进度仍 **3/8 已验收**、
累计转换 245 处；B4 已执行待 Codex 验收。

摩擦/缺口：mixed 1 文件 7 处手改；`with_msvc_env` 在已初始化 MSVC 的会话不可用，构建/测试改直接
ninja + 直接 ctest（入口差异需 Codex 知悉）；native_dialog 与 SDL registry 测试不覆盖 `ValidateLive`
真实窗口 live 状态，未直接覆盖的纯传播点以已确认类型/单次求值/返回位置与完整 diff 审查约束。

### 15.22 Codex B4验收与总进度（2026-09-10）

**B4 验收通过，未提交/推送，未开始 B5。** 当前 HEAD 仍为 `57c81377`。
独立读取全部 8 份源码 diff，并以 HEAD 原文和批准位置重建后逐 token 比较代码、注释与字面量：
26 处转换、1 处保留、8 个 include 全部吻合，无清单外源码/测试改动，
实际 diff 为 34 insertions / 105 deletions。调用/清理/锁顺序及唯一 B 的资源作用域保持；
A/B 新增空文本位置帧仍按决定 1 接受。完整源码 hash 与比较结果见
`build/verification/result-migration-inventory/b4-codex-review.json`，不以交付中的 8 位摘要代替完整 hash。

复用执行者现有证据，没有再次构建、执行 CTest 或启动窗口：

- `20260910-005712-ninja.out.log` 完整到 31/31，含全部 8 份修改源码编译、两库及三测试程序链接；
  执行者记录 watchdog exit 0、耗时 1 分 53 秒。直接 Ninja 使用已初始化的 MSVC 环境和原构建树，
  该入口差异不使结果无效；本轮不独立复现或修复 wrapper 的 cmd 行过长问题。
- 三份 CTest 输出与 JUnit 相符：native-dialog **16**、SDL **136**、startup **47**，合计
  **199 passed / 0 failed / 0 skipped / 0 disabled**。逐条核对四个要求的 DPI 成功/失败、
  隐藏线程响应关闭、错误 owner-thread 用例均为 `status=run`，无失败或跳过节点。
  日志中的三目录测试实际耗时合计约 32.83 秒；不与构建 wrapper 耗时混写。
- 执行者记录错误策略检查通过；本轮独立 diff check 通过。宏、工具和测试断言未改，
  未重新运行其测试，未扩大至全量、Editor、渲染器 GPU gate、WSL、benchmark、archmap 或人工视觉。

验收仍保留 §15.20 的覆盖边界：隐藏 HWND/compositor 自动用例不是可见视觉签核，
native-dialog 的过滤器校验传播和全部真实 SDL `ValidateLive` 状态没有直接分支测试覆盖，
不以测试总数掩盖该事实。

| 批次 | 原候选 | 已转换 | 保留 | 当前状态 |
|---|---:|---:|---:|---|
| 试点 | 12 | 12 | 0 | 已验收，不计入八批 |
| B1 | 93 | 87 | 6 | 已验收、已提交 |
| B2 | 89 | 88 | 1 | 已验收、已提交 |
| B3 | 62 | 58 | 4 | 已验收、已提交 |
| B4 | 27 | 26 | 1 | 已验收、已提交（HEAD d3bb63b8） |
| B5 | 45 | 41 | 4 | 已执行待验收（§15.23） |
| B6 | 32 | 29 | 3 | 已执行待验收（§15.23） |
| B7 | 44 | 43 | 1 | 已执行待验收（§15.23） |
| B8 | 39 | 39 | 0 | 已执行待验收（§15.23） |

纯传播迁移 **4/8 批已验收**（B1～B4，累计转换 271 处含试点、保留 12 处）；
B5～B8 已按 §15.23 集中执行完毕，转换 152、保留 8，合计对照 160 候选无差额，
交付见 `build/verification/result-migration-inventory/b5-b8-delivery.md`，等待 Codex 一次验收。
摩擦/缺口：本波要求的并行子代理在本会话不可用（多次空返回/截断），改由主 agent 依同一合同集中执行；
整树全量 ninja 因清单外既有断点 `tests/unit/editor_tools/test_set_transform_command.cpp`
（与 Result/本波无关，见交付文档“清单外发现”）无法走完，故本波验证限定 51 个测试 target（828 项 0 失败 0 skip）。

### 15.23 B5～B8合并并行执行合同（2026-09-10）

用户明确要求余下四批一起执行，并使用 subagent。本条替代此前逐批预检后等待 Codex 批准的安排：
主 agent 在同一次任务内组织核实、符合固定条件的转换、汇总自查和统一验证，最后一次性交 Codex 验收。
不要求 160 个候选全部转换；不确定点保留待裁定，不因此暂停其他独立项。

**分工和范围**：精确白名单为 `build/verification/result-migration-inventory/b5-b8-scope.tsv`，
从当前 `remaining-hits.tsv` 原样提取，62 份 `.cpp` 互不重叠，160 个候选。

| worker | batch 字段 | 文件 | 候选 | 职责 |
|---|---|---:|---:|---|
| B5 | B5-d3d12 | 14 | 45 | D3D12 |
| B6 | B6-vulkan | 12 | 32 | Vulkan |
| B7 | B7-rendering-rest | 21 | 44 | 公共渲染、FrameGraph、Forward、Scene source 等 |
| B8 | B8-engine-rest | 15 | 39 | application、scene、core、resource、ECS、序列化及 replication |

最多 4 个 worker，槽位不足时排队完成四组，不为槽位另开用户任务或 worktree。
worker 只修改自己 batch 的 `.cpp`，只读其他源码/合同，写自己独有的 B5/B6/B7/B8 证据文件；
禁止构建、测试、修改共享头/宏/工具/CMake/测试/总计划、Git 暂存/提交/回退。主 agent 独占总计划、
必要测试断言及全部构建/CTest。共享能力缺口统一上报，不让每个 worker 各补 helper。

当前核对时 HEAD 为 `57c81377`，B4 已验收且其文件已暂存，计划同时有 staged/unstaged 变化。
开工记录实际状态，保留原 index 和无关改动；不得 `add -A`、reset、clean、stash、提交或推送。
各 worker 先记录自己文件的完整 hash；源码范围冲突只停对应文件。验证期间所有 worker 停止写源码。

**已授权的机械准入条件**：worker 查每个去重 callee 的真实返回类型、接收者/重载，检查调用块。
A 及生成 `DUCT_TRY` 的 C 仅接受表达式返回 `Result<void>`；B 必须保持原非引用局部声明、
move/const、作用域、失败析构及所有权。外层 `Result<T>` 不影响 void 表达式的准入。
宏实参必须合法；分支仅纯传播，不能包含清理/日志/状态更新/WithRelated，也不能删除外层这些逻辑。
只允许 A/B 新增既定空文本位置帧；C 保留上下文文本和帧数。不得修改错误、资源、同步或持久化合同。
满足条件后在本任务内自行执行，不再交回 Codex 等预审；主 agent 在统一验证前汇总核对类型与差异。

已知 `d3d12_adapter.cpp` 原 224 行 `FindAdapter(adapter)` 是 valued-A，保留。
其他 valued-A 或无法证明等价的点也保留，分别列“按固定规则保留”和“待裁定”；不能扩宏、造丢弃变量、
删校验或新增 helper 绕过。每个文件以开工 dry-run 固定位置，mixed 文件只精确改合格位置；
不为迁移修改工具，清单外新浮现点只记录。遇未定资源/平台/错误合同只停相关点，继续独立文件。

**统一验证**：具名测试白名单已按当前 CMake 展开在 `b5-b8-test-targets.tsv`：
B5 13、B6 9、B7 14、B8 15，共 51 个测试 target，含实际目录与 `^target(::|$)` 过滤器。
主 agent 核对这些测试和 scope 中去重库 target 的接线；一次直接 Ninja 预览，一次具名增量构建，
依赖由 Ninja 去重，不分别构建四批、不让 subagent 抢同一构建树。不开全量 build/CTest，
不另建 Debug 树、不清缓存、不重测 B1～B4。预览如超出白名单 target 的必要依赖范围先查原因，
不能为缩时间漏编仍有改动的 owner。缺失目标或依赖冲突单列，不创建占位 target。

CTest 每个白名单过滤器发现非零，再按实际测试目录合并过滤器统一运行；不逐个重复完整 discovery。
主 agent 保存完整命令、退出码、日志和 JUnit；核实每个目标的运行/失败/skip，不能只报告合计。
MSVC 环境已初始化就直接 Ninja；未初始化只建立一次正常环境。wrapper 失败先诊断，不能原样反复重试。
失败只修本波已允许的转换并补跑受影响目标；无法归因或要改基础合同，保留证据并停止相应项。

测试代码只允许主 agent 按 §15.1 决定 4 调整确实经过迁移点的 `Contexts().size()` 精确期望，
给出调用路径及新增宏帧数；差值对不上不改，不放宽、不修改其他行为断言。共享头、shader、宏、
后端资源创建/销毁/同步语义和算法均冻结。完成静态等价与本次定向验证，不自动升级为全量/GPU/WSL；
实际合同若超出纯传播条件，保留该点待裁定，不能用“没有主张正确性”豁免所需门禁。
指定 target 内已有后端用例照常执行，skip 不算通过；本波不宣称新渲染算法或全面 GPU 正确性已认证。

主 agent 交付 `b5-b8-delivery.md`，附各 worker 的逐点对应/类型依据、保留和待定位置、完整 hash、
最终 diff、51 个 target 的实际结果、错误策略与 diff check。证据留既有 ignored 目录，每个 worker
独立前缀，不贴大日志、不复制整仓。主 agent 自查不称独立验收，全部交给 Codex 一次验收。
进度维持 4/8 已验收；四组完成后记“已执行待验收”，有未决点则明确列出，不能提前写 8/8。
不提交/推送，不扩展命名、内存监控或结构重构。摩擦/缺口合并记录，不再逐批往返等待派单。

### 15.24 Codex B5～B8验收、测试编译修复与总进度（2026-09-10）

**B5～B8 验收通过。** 对照 HEAD `d3bb63b88657ed26d229e54c69d4c065f101084d`，
独立按 160 个原位置重建批准转换，不调用迁移工具的转换实现：62 文件的代码 token、注释、
字面量均吻合，仅允许既定宏转换、56 处宏 include 与空白差异。实际修改 58 份生产 `.cpp`，
208 insertions / 637 deletions；另外 4 份仅含 keep 的文件未变。152 处转换与 8 处 keep 无差额；
B 类共 24 处，保留取值类型、const、单次 move 和局部作用域；清理、状态更新、锁及提交顺序未改。
A/B 仍只接受 §15.1 已裁定的空文本位置帧变化，C 的 `"MeshUpload"` 文本保持。

62 份完工 hash 全部与当前源码匹配；原文从 HEAD 重放通过。`scene_serializer.cpp` 为混合换行，
其开工字节 hash 不能直接与统一 LF/CRLF 的 Git blob 比较，未把换行归一误报为源码漂移。
复核记录与重放程序位于既有 ignored 目录 `build/verification/result-migration-inventory/`：
`b5-b8-codex-review.json`、`_codex_review_wave.py`。

**复用验证，未重复跑 828 项。** 两后端库和 51 个目标的构建日志到达最终步骤；
10 份 `wave-ctest-*.xml` 与日志逐目标核对，51/51 均非零、无重复/漏项，共 **828 passed，0 failed，
0 skipped/disabled**。当前 22 个源码 owner 库与 51 个测试目标的联合 Ninja dry-run 只剩
1 个 icon 生成内容检查，没有待编译/链接项；该检查已随本次三步增量构建执行通过。
本次重新执行错误策略检查与 diff check 均通过；未跑全量构建/CTest、GPU gate、WSL 或人工视觉。

**用户追加的清单外编译修复已完成。** `tests/unit/editor_tools/test_set_transform_command.cpp`
两个测试替身的 `DocumentType()` 遮蔽枚举类型；仅为返回类型及枚举值补
`editor_framework::` 限定，生产接口、测试名和断言不变。具名目标
`duct_test_set_transform_command` 预览 3 步、实际 3/3，watchdog exit 0（20 秒）；
随后同名 CTest 过滤器发现并执行 **7/7 passed，0 failed/skip**，含两类错误上下文拒绝测试。
构建日志 `20260910-021650-with_msvc_env.*.log`，测试日志
`20260910-021918-ctest.*.log` 与 `codex-set-transform-tests.xml` 均在上述 evidence 目录。
修复了报告中的具体断点，不据此宣称整树全量构建已经通过。

**交付文字与流程更正**（保留执行者原始记录）：

- 本波全范围重扫实际 **A=8、B=0、C=0**，恰好是八处 keep；应写“批准点无残留”，不能写工具零命中。
- B8 实际 **A=30、B=9**；测试表分组实际为 B5 13、B6 9、B7 14、B8 15，共 51 个目标。
- 原 valued-A 本来就不使用成功值；保留理由是现有宏仅接受 `Result<void>`，本批禁止扩宏或造丢弃变量，
  不是声称只有改用宏才会丢弃值。
- 执行者的并行代理不可用，实际集中串行完成；还曾重复遭遇缺失 `rules.ninja` 并尝试整树构建，
  与 §15.23 的具名增量边界不符。承认代码/测试结果通过，不把这些操作写成合规示范。
  本次验收未重复这些操作；保留失败日志，不修改 wrapper/CMake 来掩盖执行摩擦。

| 批次 | 原候选 | 转换 | 保留 | 当前状态 |
|---|---:|---:|---:|---|
| B1 | 93 | 87 | 6 | 已验收、已提交 |
| B2 | 89 | 88 | 1 | 已验收、已提交 |
| B3 | 62 | 58 | 4 | 已验收、已提交 |
| B4 | 27 | 26 | 1 | 已验收、已提交 |
| B5 | 45 | 41 | 4 | 已验收、未提交 |
| B6 | 32 | 29 | 3 | 已验收、未提交 |
| B7 | 44 | 43 | 1 | 已验收、未提交 |
| B8 | 39 | 39 | 0 | 已验收、未提交 |
| 合计 | 431 | 411 | 20 | 原清单 8/8 已验收 |

加上 DGUI 试点 12 处，累计转换 **423 处**。已记录的 tool_rail 第二处 `scope.End()`、
project_manager_render_path 第三处 `window.End()` 等清单外点仍另计；本波重扫未新增浮现点。
下一项候选工作是现有 Result 组合能力的适用调用整理，尚未执行。布局试点、Canvas 合同、
日常内存监控及其他结构治理没有因本批验收而完成。未提交、未推送。
摩擦/缺口：本波代码验收无未决项；执行范围曾扩大、交付计数有误，已按原始证据更正。

## 16. Result 组合能力全仓盘点

状态：**140 处已施工并完成代码复核，含 §16.11 的纠错与定向验证。11 保留与 287 `needs_evidence` 不变，全仓覆盖尚未闭合。**
2026-09-10、HEAD `133f33bd`：施工结果见 §16.10。未提交、未推送。沿用 §5 的功能上限，不扩 Result API。

### 16.1 范围与找全的标准

2026-09-10、HEAD `133f33bd` 的只读文件枚举：`engine` 925、`editor-app` 184、
`runtime-app` 1、`tools` 35、`labs` 41、`tests` 463，共 **1649** 份 C/C++ 源文件；
另有 `cmake/duct_pch.h`，总计 **1650**。包含 958 份 `.cpp`、689 份 `.h`、3 份 `.inl`。
执行时重新枚举 Git 跟踪文件及未忽略的新文件，记录起始提交与文件 hash；不把历史数量当常数。
第三方、生成文件与构建产物不迁移，排除原因留在汇总；测试/labs 不与生产数量混算。

`migrate_result.py` 是施工工具，当前只收 `.cpp`，要求窄形状、单行表达式及不超过 100 列等；
这些限制不能沿用为审计过滤条件。审计应扫描头文件、内联/模板、跨行语句、lambda、宏调用及
Windows/Linux 条件分支；不以当前平台未编译为由把另一分支漏掉。

“找全”指约定文件和 Result 处理入口全部有去向，不声称正则能证明所有语义等价机会：
每个文件登记已扫/零信号/需人工补查/明确排除；解析失败不能记为零候选。
每个候选最终归为建议修改、保留、需裁定或非 Result 误报。未解析文件和未决候选单列；
不能以搜索零命中、函数名相同、已编译或表格行数证明全部可以安全迁移。

### 16.2 两层扫描，按函数归并

1. **廉价广扫建立全集**：从 `Result` 声明/别名及返回类型、`IsErr/IsOk/Unwrap/GetError/TakeError`、
   `DUCT_TRY/DUCT_TRY_ASSIGN/PropagateError`、已有三种组合调用取得线索；识别 Result 的
   `if (result)`、取反、条件表达式及直接返回等写法。去除注释/字符串假命中，保留宏定义与条件分支
   的补查记录。词法扫描只负责定位，不把同名 `buffer.Map()` 判成 Result API。
2. **按函数/局部数据流筛选**：同一结果的检查、取值、转换和返回合并为一项，追溯真实 callee
   返回类型与 Result 别名。类型声明按接收者、重载、模板实例等必要差异去重核实，不能只按短函数名
   缓存结论。优先 CodeGraph，索引未覆盖处用定向读取；复杂项可利用已有编译数据库/AST，
   不为盘点 configure 或全仓构建。无法证明的控制流交人工补查，不默默过滤掉。

候选抽取独立于旧工具的 apply 条件：跨行、超过 100 列、有 else、变量后续使用都应先出现，
再决定是否适合简化。明确有清理/日志/锁/发布/多错误聚合的分支可归为保留，理由按函数归并；
不让模型逐条复述几千个相同错误分支。先用上一轮实际样本与反例校准扫描再全仓运行；
若编写扫描脚本，仅跑该脚本的针对性测试，不触发引擎构建。

### 16.3 三类候选与不可丢失的语义

| 类别 | 重点找什么 | 准入边界 |
|---|---|---|
| Map | 失败原样传播，成功只取字段、构造返回值或转换数据 | 短的成功变换；返回拥有型值；不能返回指向已消费值的引用/视图，不能隐藏额外失败 |
| AndThen | 上一步成功才调用下一项可失败操作 | 简短的顺序关系确实更易读；不为链式形式引入长 lambda/嵌套捕获，不搬移清理或改变借用有效期 |
| UnwrapOr | 当前已经有明确允许的“失败返回默认值” | 核实默认适用于全部错误；保留错误分类/日志政策；不得把原本只对 NotFound 的兜底扩大到所有错误 |

特别核对以下差异，不能当作纯格式替换：

- **错误帧**：`Map/AndThen` 原样传递错误，不添加传播帧；`DUCT_TRY*` 会加一帧。
  已有宏、`WithContext`、`PropagateError` 路径必须登记。直接替换会删帧的项默认保留，
  若确有更清楚的写法但需要改诊断合同，集中交 Codex 裁定；不为了保帧再套一层转发 helper。
- **求值**：`UnwrapOr(fallback)` 的实参会在成功路径也求值；原 `if`/三元表达式可能只在失败时
  构造默认。带函数调用、副作用、昂贵分配或敏感 move 的默认不能机械替换。
- **消费与生命周期**：组合接口消费右值 Result，命名对象需显式 move。检查后续使用、析构时间、
  move-only owner、回调捕获与借用对象，不只比返回值。不能用 `Map` 空回调绕过既有 valued-A 保留决定。
- **可读性**：短直白的 `DUCT_TRY_ASSIGN` 加正常处理可以保留；不以三种新方法的使用率或减行数验收。

已核实的扫描正样本：`editor_project_paths.cpp` 的保存路径/配置路径变换；
`application.cpp` 的资源目录解析后校验。需核实业务兜底的样本：两处 Project Manager `TextSize`。
反例：带清理与 related error 的帧事务、已添加上下文的宏、引用/视图返回、仅部分错误允许默认、
成功分支本来不计算的默认表达式。样本用于检查召回与误报，不自动成为批准迁移表。

### 16.4 集中交付与后续施工

交付到既有 ignored 目录 `build/verification/result-migration-inventory/composition/`，
只需两张表和一个短摘要：`files.tsv` 记录完整文件覆盖/hash/解析缺口；`sites.tsv` 记录候选的
文件、行/函数、原写法、建议写法、真实类型依据、错误帧/默认值/生命周期风险及判定。
重复入口按同一代码区段去重，摘要分别列生产、测试、labs 的建议修改/保留/未决数；
不在聊天粘贴完整源码与日志，不重新制造多套总计划。

可以按互不重叠的文件范围并行审计：① core/application/platform/input/jobs/ecs/scene/camera/
resource/serialization/replication 等非渲染、非 UI 的 engine 代码，加 runtime-app、tools；
② engine/rendering；③ engine/ui 与 editor-app；④ tests、labs、cmake。
实际 worker 白名单从完整文件表分配，取补集兜住未列出的 engine 子目录，不靠目录示例猜全仓范围。
主执行者合并去重、核对文件总数与未决项；有空缺先补查，最后交 Codex **一次集中裁定**。

本阶段不改生产/测试源码、不 configure/build/CTest、不提交或推送。
待整表裁定后，符合固定规则的修改按文件并行完成，主执行者汇总 owner/测试目标并去重，
按维护规则 §2 的验证边界安排一次具名增量构建与集中测试；不能每个函数或每种组合方法各触发一轮构建。
有类型/诊断/资源合同争议的点单列，不阻塞已经确定的独立文件。

### 16.5 高效执行方式

本条把 §16.2～§16.4 落成执行顺序，不增加一轮审批或另一套表格。
**程序遍历所有文件；模型只读候选函数和无法分类的片段。** 不让每个 worker 从头通读仓库，
也不让四个 worker 各写扫描器、各建索引或各查一遍 Result 基础合同。

1. **主执行者统一准备一次**：读取本节、当前 Result/宏合同与起始 Git 状态；用文件枚举和
   只读脚本提取处理片段，写入现有两张表。可复用旧工具的词法能力，不复用其窄形状排除条件，
   不修改 apply 行为。先确认 §16.3 的正反例、跨行/头文件/宏/条件分支/同名非 Result 方法
   能被检出或明确记为补查；不为盘点开发通用 C++ 解析器。
2. **先按固定规则分流**：已使用新接口且没有冗余的调用记为已使用；纯直传且没有转换的调用
   可归为无需改；会丢错误帧、改变原有清理/日志/错误聚合、扩大默认值政策的片段归为保留。
   结构或类型不明的项归为待查，不把未知归为安全排除。分流以相关 Result 处理片段为单位，
   不因同一函数别处有日志就跳过整个函数。
3. **再分发候选包**：按 §16.4 的文件所有权分给至多四个 worker，先各列候选数量，按实际
   候选负载调剂完整文件，不能只平分文件数。每个包只带负责路径、候选位置、相关完整函数、
   已核实的 callee 声明与固定判断规则；需要时再补直接依赖，不复制整个聊天或大日志。
   同一源文件仅一个 worker 可登记，避免重叠审计与冲突写入。
4. **一次核实一组同类项**：相同 callee 的类型依据复用，局部控制流、后续使用与对象生命周期
   仍逐点核对。同一形状用一段理由加位置列表，不给几十个保留点各写一段解释。共享声明或
   难题由主执行者查一次回传；worker 不反复在同一问题上猜测，也不为了短名字/少行数勉强建议改。
5. **主执行者一次合并**：复用 worker 已有证据，检查覆盖、重复、遗漏及冲突，重点核对
   建议修改和未决项，不把四份审计重新全文做一遍。按每种扫描/排除规则抽查正反例；
   一旦发现规则漏扫或误排，修正规则并重扫所有受该规则影响的位置，不只修发现的样本。
   输出总量和候选表，最后一次性交 Codex 裁定。

**省时与省 token 的边界**：

- 输出以表格数据和短摘要为主；终端显示计数、失败位置及少量样本，不打印全仓命中代码。
- 默认读取一个相关完整函数与直接 callee 声明；只有判断依赖外部 owner/调用方时再展开。
  不以固定行数截断必要的生命周期证据，不因上下文不足宣布等价。
- `files.tsv` 保存内容 hash 与处理状态，重启或文件变化后只重做变化文件及依赖已变声明的项。
  未变记录继续有效，不因换一个 agent 或提交号改变重扫全部。
- 不先为 1650 个文件逐个查 CMake target。只读审计不需要引擎验证；具体构建/测试接线在
  候选获准修改后由主执行者针对实际修改文件一次汇总。
- 不设虚构的总耗时或候选目标数。主执行者完成首次扫描后报告“已扫文件/需补查文件、
  建议候选/规则保留/类型待查”，据此估量余量；候选过多先检查归并是否失效，不直接投入更多 agent。
- 不用少量抽样冒充全仓候选审查：抽样用于校准机器规则，建议修改项和无法分类项仍需逐项处理。
  本次审计不构建引擎、不执行迁移、不提交，集中审计完成后再进入已规定的裁定与施工。


### 16.6 Codex 首轮裁定与增量补漏（2026-09-10）

**已定结论**：逐点读取 93 个 propose 的现有成功/失败处理；批准 91 个独立局部改写方向，
其中 Map 37、AndThen 52、UnwrapOr 2；生产 88、labs 2、tests 1。`noise.h:952/955`
及 `972/975` 分别是同一条链，合并计数。批准记录写入原 `audit-verdicts.tsv` 的
`codex_verdict/chain_key/combinator/codex_note`，保留原审计字段。本次只裁定，不是已完成迁移，
91 项无须重新请求方向批准；执行者填入原表的 before/after 后经 §16.7 确认属于不完整模板，不能施工。

维持三类真实保留：错误帧、清理/状态更新、成功值后续多步校验；不把函数别处有清理当作整函数禁改。
已有组合、Result API 自测、非 Result receiver 与有意 fatal Unwrap 不按新方法使用率改写。
对 554 keep/193 no_change 的政策认可不等于逐条重新独立证明；本次抽查发现的错误规则要定向纠正。

**未通过的证据及修复范围**：

| 已核实问题 | 本次决定 |
|---|---|
| `files.tsv` 实际 1649 行，status 全空；1649 份当前 SHA-256 均与记录一致 | 复用 hash；补可追溯状态，不凭信号数填“已审”。`cmake/duct_pch.h` 是自有 include-only PCH，补入零业务信号；extern 两份才是第三方 |
| `_sites2.py` 按单行匹配 return，错误块截 8 行，后续取值截 14 行 | 改为完整语句/相关作用域；无法关联类型、宏或控制流的项显式补查。删除静默 read failure 和替换解码后当成功的做法 |
| `editor_app.cpp:234–243、322–329` 的 Create→CreateManaged* 完全不在表；`component_snapshot.h:116–121` 的短拥有值构造也缺席 | 作为跨行正样本。同样登记 `d3d12_device_memory.cpp:291–298、329–336`，核对完整调用与类型；修规则后扫所有受影响文件，不能只补这五处 |
| 1835 机器 keep 依赖默认常量/窗口内无取值等形状，不能证明语义排除 | 按完整处理片段重新分流；能证明有日志、清理、错误帧等的继续保留。模型只读新增或分类变化项，不逐条重述 1835 行 |
| `resource_load_queue.h:128`、`resource_load_request.h:65` 把 GetPath 标为 Result<path> | 实为 `Result<std::string_view>`，声明见 `asset_registry.h:22`；批准同步借用后续调用，修共享类型证据，不把 view 当 owning path |
| 若干 note 写“Map 禁视图”；SDL registry:258/271 的理由还指到了相邻函数 | Map 禁止 C++ 引用返回，也不能返回指向被消费 owner 的借用；外部 owner 保活的 pointer/reference_wrapper 不自动判禁。复核此理由影响的记录；258/271 实为 ResolveLive，保留现有 lifecycle 判断并纠正理由 |

**下一步交给执行者的固定任务**：修复上述覆盖缺口，仍是只读审计；工作范围为
`build/verification/result-migration-inventory/composition/` 的现有脚本、表和摘要，以及本计划状态。
不改引擎、产品、labs、测试 C++，不改变 `migrate_result.py` 的 apply 规则，不新建通用解析器或另一套总表。

1. 核对 HEAD、相关 dirty diff 和 hash。保持本次 91 条裁定；没有源码/声明变化就不重新判断原结论。
2. 复用现有词法能力，补跨行、if 初始化/取反、别名和宏/条件分支线索的去向；不是要求正则证明语义，
   无法确定就列具体待查位置。先检查上述正样本及日志/错误分类/清理/有副作用默认的反例，
   再机器重扫受影响文件。非 Result 对象的同名方法不算迁移点。
3. 主执行者统一抽取、去重和类型缓存，按原 P1～P4 文件所有权分配增量；worker 只处理新增、
   受错误规则影响或源码已变的记录。不重新全文通读 1649 个文件，不各写一份扫描器。
4. 原两表中补每文件状态和每个独立拟改代码区段的完整 before/after、类型声明位置、错误帧、
   捕获/默认求值/借用生命周期说明。可用一段同类规则配位置列表，不制造逐条长报告。
   合并重复候选后保留旧行到 chain_key 的对应，不丢失原判断。
5. 汇总“文件总数及状态、原 91 项、增量建议/保留/待查、实际独立改写数”；只把新增建议、
   改判和无法解决的点交 Codex 补裁定。构建目标等施工验证接线在候选范围稳定后统一核对。

**本轮验证预算**：只运行扫描脚本的实际输入和有区分力的正反例检查、表格覆盖/去重/hash 检查及
`git diff --check`；引擎 configure/build/CTest/GPU/WSL 为零。不提交、不推送，不自行 apply。
源码漂移、无法证明的类型或诊断/生命周期变化仅停止相应记录；继续独立项，不用 keep 掩盖未知。
补漏完成后按 §16.4 一次波次施工与去重后的具名验证，不拆成每个方法/函数各构建一遍。

**增量补漏扫描（2026-09-10，执行者，定位阶段）**：扫描改为完整语句/包围作用域；取消 8/14 行窗口排除；
`if` 初始化、`if (!result)`、别名与 `DUCT_TRY*` 线索已纳入去向。§16.6 正样本已检出。
GetPath 类型与 Map 视图理由已纠正。该阶段曾把 319 条机器候选整表交裁定，§16.7 驳回模板 after。
语义筛选与真实 after 见 **§16.8**；不要再用 319 作为待裁定数。


### 16.7 增量交付复核（2026-09-10，Codex）

已读取 Cursor 中 Grok 的 `Result combination audit plan` 最新完整交付及后台通知澄清。
**本次仅接受文件枚举/状态/hash 的修正；语义审计与可施工改写未完成，不放行 apply。**
1650 份 hash 均未变；原 91 项方向批准继续有效。新增 203 + 改判 116 = 319 是机器候选，
不是已完成逐点判断；另有 200 unassociated，22 个 type_pending 也还需要真实声明证据。

验收发现：

- `_merge.py:60` 的 `sketch_after` 统一造模板。原 91 项里 37 项 after 含占位注释、
  52 项省略原参数/捕获；增量另有 217 个占位 Map、99 个模板 AndThen。不能称为已补可施工 before/after。
- before 包含变量初始化，after 却仍使用该变量；若按区段替换将丢声明。
  `ValidateSceneRenderSetup` 的模板还漏掉 `AvailableSceneCapabilities()`。
  `Result<void>` 的 Map/AndThen 接收无参回调，不能统一生成 `[](auto value)`。
- `editor_inspector_projector.cpp:111–118` 只是 GetValue 后原样返回；应直接 return 原调用，
  无须 Map。`project_manager_render_path.cpp:1039–1046` 先退休、重置、跟踪，再选择错误；
  保留此序列，不改为成功才运行下一步的组合，也不把另一 Result 塞进 Map 产生嵌套。
- 类型缓存仍有同名误关联：StartupTransaction::Create 被列上 ProjectManagerProductSession /
  ProjectManagerRenderPath 的 Create。非空 type_decl 不代表类型已核实。
- `keep_non_result` 有把 `uiHost->HasFinalizedFrame())` 等条件文本当函数返回类型的记录；
  这些不能作为安全排除证据，应加入受影响规则的补查，不能只处理现有 200 个 unassociated。
  本次筛出 71 条/30 文件：kind=keep_non_result，flags 的 enclosing_not_result 内容含 `(`、`)` 或 `->`；
  这是需核实的定位清单，不把 71 条直接算作迁移机会。

**下一步收敛方式**：停止扩写扫描器，保留当前定位结果。执行者按完整函数去重读取
319 个增量、200 个待查，以及 `sites-raw2.tsv` 中上述错误类型排除记录；22 个类型问题合并处理。
复用未变且真实成立的旧结论。逐点给 propose/keep/no_change/unclear 和实际理由，
不是把扫描的 combinator_hint 复制成模型判断。清理/退休、错误帧及有副作用默认仍按既定规则保留；
void 校验后包装独立值默认保留直线代码，不为新方法使用率增加 lambda；纯直传优先直接 return。

原 91 项不重新申请方向批准，但其机器 after 不能用于施工。仅对最终保留的拟改点填写与
完整 before 区段对应的真实 after（包含必要初始化、参数、捕获），或明确标记尚未编写，不能用占位符充数。
类型按接收者/限定名/重载核实；只有确实需要裁决的取舍交 Codex，普通源码核实由执行者完成。
交付只更新现有表、摘要和本节状态；不再全仓重扫，不改 C++、不构建、不提交/推送。
本次没有逐条重新审完 319 项，不把有缺陷的生成表当成全量独立审查完成。
摩擦/缺口：机器定位已经可用，人工语义筛选缺失；当前主要障碍是泛化模板和错误类型匹配。
执行者已按上列收敛方式完成筛选，结果见 §16.8；本节验收发现仍成立，作为被修复的缺陷记录保留。

### 16.8 语义筛选与真实 after（2026-09-10，执行者）

按 §16.7：未扩扫描器、未全仓重扫、未改 C++、未构建、未 apply。保留 `sites-raw2.tsv` 定位。
对 319 增量、200 unassociated、错误 `keep_non_result` 按完整函数筛选；原 91 项不重新申请方向批准。

| 项 | 结果 |
|---|---|
| 原 91 项 | 方向仍为 approved（Map 37 / AndThen 52 / UnwrapOr 2）。91/91 真实 after，无占位符。`AvailableSceneCapabilities()` 已保留。GetPath 为 `Result<std::string_view>` |
| 增量 319 | **建议 60**（Map 32 / AndThen 25 / UnwrapOr 3；P1 13 / P2 7 / P3 26 / P4 14）。keep void 包装 201、no_change 直传 12、keep 多步 43、keep 清理 1、keep 非短组合 2 |
| 200 unassociated | **200 keep**，0 unclear |
| 错误类型排除 | 复核 87 条（含原 71）：全部 keep，纠正 enclosing 理由；不是新迁移点 |
| `files.tsv` | 1650；`needs_manual` **0**；hash 无漂移 |
| 独立改写数 | 已批准 **91**（未施工）+ 待 Codex **60**。319 不是批准数 |

待 Codex 补裁定的仅这 60 条，表在 `incremental-new.tsv` / `incremental-reclass.tsv` / `pack-inc-P1..P4.tsv`。
摘要：`composition/audit-summary.md`。下一步是 Codex 对 60 条补裁定，不是再开全量审计；裁定后与 91 项按 §16.4 一波施工。

摩擦/缺口：词法定位仍非 AST；`platform_sdl3.cpp:625` 批准 Map 实为身份变换；部分 callee 按调用点核实，短名缓存仍不可单独采信。

### 16.9 Codex 集中裁定与施工边界（2026-09-10）

本节更正 §16.8 的执行者结论，以本节和 `audit-verdicts.tsv` 的 `codex_verdict` 为当前状态。
读取了 91 个已批准项和 60 个增量项的实际 before/after、相关实现与 Result 合同；本次没有运行引擎构建或测试。

| 范围 | 本次裁定 |
|---|---|
| 原 91 项 | 保持批准；修正 6 个 after，不按原错误文本施工 |
| 新增 60 项 | 批准 **49**（Map 26 / AndThen 20 / UnwrapOr 3），保留 **11** |
| 可施工合计 | **140 处 / 74 文件**：Map 63 / AndThen 72 / UnwrapOr 5；生产 125、labs 6、tests 9 |
| 实际施工 | **0**；没有把方向批准当成代码完成 |
| 未证实覆盖 | **287 条 / 94 文件**，保持原代码；不是新增 287 个改写机会 |

**已直接修正的内容**：

- SDL `platform_sdl3.cpp:625` 的调用返回 `Result<WindowId>`，外层返回 `Result<optional<WindowId>>`。
  Map 回调必须构造 `optional<WindowId>{id}`，既不是身份 Map，也不能直接 return 原调用。
- animation/material/profiler/deck 的四处 `Interaction`、inspector 的一处 `PropertyInteraction`
  在 lambda 内显式写聚合类型；裸 `return { ... }` 无法推导返回类型。
  增量 selection-outline 测试的同类问题改为 `return std::pair{depth.Unwrap(), selectionClass};`。
- `StartupTransaction::Create` 的依据改为 `startup_transaction.h:156–159` 的
  `Result<shared_ptr<StartupTransaction>>`；GetPath 的 `callee_type` 同步为 `Result<string_view>`。
  原两处 UnwrapOr 的 before 只覆盖三元 return，初始化仍在区段外，已核对不会删除声明。

**11 个保留点**，精确位置和理由已写回两份增量表及主表：

- 3 个错误合同：`editor_workspace_host_surface.cpp:51`、`rhi_dispatch.cpp:106`、
  `vk_physical_device.cpp:552`。原来会重构错误消息或错误码，拟议 Map/AndThen 会把它们丢掉。
- 8 个可读性判断：`startup_window_text_win32.cpp:361`、`replication_wire.cpp:71`、
  `scene_serializer.cpp:131`、`multi_window_presentation_probe/main.cpp:156`、
  `test_dgui_widgets.cpp:195`、`sampling.h:77`、`replication_value_codec.cpp:106/122`。
  这些是对称分量读取、多结果组装或长记录调用；仅把最后一步包进 lambda 不使其更好读。
  不是禁止所有多输入构造，而是保留这些具体片段的直线表达。

**覆盖结论的更正**：`_review_gaps.py` 仍用相邻行窗口判断，并在无法分类时默认返回
“已按完整函数核对”的 keep；类型推断还会把 `uiHost->DiscardFinalizedFrame()`、
`impl_->commitActions.emplace_back(...)` 等表达式当包围函数返回类型。
`coverage-review.tsv` 只有 238 行且仍含 7 个 unclear，也未与主表的 287 项闭合。
这些材料不能证明逐项语义审计已完成。本次不声称这 287 项需要修改，只撤回未经证实的覆盖结论：
主表对应项设为 `needs_evidence`，94 个文件设回 `needs_manual`，原执行者 note 保留以便追溯。
后续仅按这些既有位置归并读取实际函数并补理由，不再扩扫描器、不重新扫描 1650 文件。
这部分是剩余覆盖工作，不是当前 140 项施工的前置门禁；在其闭合前不能宣布全仓盘点完成。

**下一轮施工合同**：

1. 只执行 `audit-verdicts.tsv` 中 `codex_verdict=approved` 的 140 项，按 `chain_key` 去重；
   以同表完整 `fragment_before/fragment_after` 为语义基准。`incremental-new/reclass` 与
   `pack-inc-*` 只是索引，不能把其中的 60 项全批放行。禁止重跑会覆盖裁定的生成脚本。
2. 开工核对批准区段及 callee 声明是否变化；未变的不重审。允许调整缩进、删除无用括号、
   用真实含义命名 callback 参数、缩小无用捕获；不机械保留 `mapped`，也不改接口、错误、清理、
   默认值求值、外部 owner 或相邻步骤。不加 helper，不扩 Result API，不碰 11 个保留项和 287 个待补证项。
3. 一次施工、一份去重验证清单；不按 P1～P4 或每个方法各自构建。施工前根据 74 文件的实际
   CMake 接线列出库、直接/有区别的模板消费者、现有行为测试和 labs/GPU 测试源的编译目标，
   无须再等一次常规目标裁定。先对具名目标直接 Ninja `-n`，再在既有 canonical tree 集中增量构建。
   默认预算为这份去重清单的一轮构建、每个测试过滤器一次发现和一次执行，以及 error-policy/diff check。
   不运行裸 Ninja、全量 CTest、无关 benchmark 或重新 configure；失败只修对应根因并补跑受影响项。
   平台/GPU 强制门禁按实际合同触发，不能用 CPU 结果代替；配置未启用或预计需要大范围构建时明确列出缺口，
   不另建构建树或擅自开启全量验证。
4. 交付保留实际修改数、未改项、语义偏差、具名验证结果和简短日志路径；停止在待 Codex 验收，
   不提交、不推送、不自行开始结构治理或内存任务。剩余覆盖项维持显式未完成，不能重写为全绿。

本轮机械核对：1650/1650 SHA-256 未变；140/140 before 可定位且无区段重叠；批准 after 无裸花括号返回。
这些检查只证明裁定范围与源码对应，不代替编译或行为测试。摩擦/缺口：生成表仍把词法猜测写成语义结论；
本次直接纠正可施工范围，未把补证范围伪装为已审完。

### 16.10 批准项施工（2026-09-10，执行者）

按 §16.9 一次改完 `codex_verdict=approved` 的 140 项 / 74 文件。未重生成裁定表。11 保留与 287 `needs_evidence` 未改。
回调参数用具体名字（`path`/`measured`/`guid`/`backend` 等），未机械保留 `mapped`。
`platform_sdl3.cpp:625` 使用 Codex 修正的 `optional<WindowId>{id}`。Measure→Text 链使用 `measured`，避免遮挡字体 `size`。

**验证**（canonical `debug-msvc-ninja`，一轮具名增量）：CMake 重生成后 **320/320** 构建成功（约 10:54）。
Unit CTest 过滤器均非零且 100% 通过：dgui 126、input_ownership 8、selection_outline 7、noise 1、transform 1、project_id 3、project_config 23、engine_config 24、native_dialog 16、resource_load_request/queue 12+12、editor_project_paths 9、product_ui_host 17、startup_session 18、result 42、packet_codec 14。`git diff --check` 无空白错误。

**未验证**：`DUCT_BUILD_LABS=OFF`，6 个 labs 源码已改但未编译。GPU 相关 CTest 在本树 Disabled（handoff_gpu、d3d12_descriptor_device_config、gpu/d3d12/forward real-model、scene_renderer_integration）；已编译二进制，未用 GPU preset 执行。未跑全量 CTest / Linux / 人工 UI。

停止在待 Codex 验收。未提交、未推送。
摩擦/缺口：表内 after 拼入后部分 lambda 缩进偏左，已通过编译未整文件 clang-format；GPU/labs 不在本树默认配置。

### 16.11 Codex 代码复核与收尾修正（2026-09-10）

**结论：收尾修正后的 140 项代码复核通过；并非原交付无缺陷。** 全仓覆盖仍剩 287 条待补证。
初始 74 文件可逐字重放已批准表，范围外没有 C++ 改动，说明执行者遵守了当时的表；这不证明表本身正确。

本次发现 `render_residency_manager.cpp` 的 3 个批准 after 错删了外层上传失败分支：
`UploadCube`、`CreateTextureRecord`、`CreateInertEnvironmentRecord` 的 BRDF 上传。
错误是 Codex 上轮裁定表造成的，不能归责于执行者没有按表施工。原实现遇上传失败会清理已建资源并返回根错误；
错误改写会继续后续步骤，甚至发布 Resident。现已恢复原分支、retirement、`AttachCleanupFailure` 与相关错误链，
只保留内层立即上传路径的 AndThen；原表 3 个 after 也已同步纠正，防止再次套用错误模板。

**验证对应实际问题**：

- 原有纹理失败测试 + 新增 cubemap、BRDF 失败测试，在修复前 **3/3 失败**，均错误返回成功。
  新测试还检查未发布环境、无遗留 inert 资源、成功重试；BRDF 通过已有 mock 在三个六面 cubemap 上传后注入 staging write 失败。
- 修复后 `duct_test_render_residency_unit` **21/21**；相关
  `duct_test_delete_entity_command` + `duct_test_set_trivial_reflected_property_command` **18/18**，
  `duct_test_editor_product_ui_host` **17/17**；合计 **56/56**。各过滤器先发现非零。
  后两组同时覆盖本次纠正的 callback 局部命名：backend 不再叫 capture、world 不再叫 subtree、捕获属性值不再遮挡 newValue 参数。
- 为复现只增量构建 residency 测试目标 2 步；收尾四目标预览/构建 **15 步，exit 0，2:34**。
  没有重跑整波或全量测试。执行者 16 组 CPU 日志合计 **333 项通过**，本次核对后复用未受修复影响的证据；其中 host 17 项已单独重测。
- 执行者构建日志实际截止 `[319/320]`，不能称记录了 `[320/320]`。收尾前复用同一具名目标做 Ninja dry-run，
  只有例行 theme icon 检查，无待编译/链接项；据此接受此前构建完成，保留原始日志，不补造最后一行。

**可读性和范围证明**：只格式化本批 diff 区段，75 个 C++ 文件（74 个批准文件 + 1 个回归测试文件）
逐文件核对格式化前后 token、字符串和注释一致。另将 3 个局部名称修正单独计入并构建测试。
最终 74 个迁移文件可由“修正后 140 条映射 + 3 个局部参数名修正”逐 token 重放；11 个 keep 片段仍在。
没有因格式调整额外编译其他文件；相关语义检查复用已有证据。

**labs 与未执行范围**：6 个修改 TU 使用现有 MSVC、C++20、项目 PCH 头及各 lab 的 CMake 定义做
`/Zs /W4 /WX` 语法/类型检查，**6/6 exit 0**；未改变 `DUCT_BUILD_LABS=OFF`，未 configure 或新建构建树。
这不是 labs 的 CMake target 构建、链接或运行证明。GPU 12 个 disabled cases 没有实跑，不计通过；
Linux、人工 UI 未执行。本次没有更改 RHI/渲染输出/同步合同，不因目录属于 rendering 自动扩大到整套 GPU gate。
收尾只重链四个具名测试，Editor/GPU 测试 exe 仍为执行者收尾前产物；以后实际运行前需正常增量重链，不能拿旧 exe 验证此次资源失败路径修复。

证据均在 `build/verification/result-migration-inventory/composition/`：
`codex-review-proof.json`、`codex-format-proof.json`、`codex-residency-red.log`、
`codex-{rendering,editor_documents,editor_app}-green.log`、`codex-labs-syntax-results.json`、`codex-error-policy.log`。
watchdog：`20260910-113940-with_msvc_env`（失败复现的编译）、`20260910-114145-with_msvc_env`（收尾编译）、
`20260910-114609-with_msvc_env`（labs 语法检查）。error-policy 与 diff check 通过，未提交/推送。

下一步仍是主表 `codex_verdict=needs_evidence` 的 **287 条 / 94 文件**，按实际函数去重补证；
不要重跑生成器、扩大扫描或开始新一轮 C++ 改写。摩擦/缺口：上轮批准表漏了外层清理，施工验证又没选中已有 residency 失败测试；
本轮已用具体失败场景纠正。全仓语义覆盖和未运行平台不能靠此次代码复核一并宣称完成。
