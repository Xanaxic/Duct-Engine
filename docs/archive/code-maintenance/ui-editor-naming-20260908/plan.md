# 全仓可维护性整改计划

状态：上一批 380 项已验收未提交；本批 UI/Editor 后续命名已按文末“正式执行”节完成映射与一次验证，待 Codex 验收。不提交、不推送。全仓覆盖仍未完成。

## 下一批：UI / Editor 剩余命名集中收尾

状态：A 阶段审计已交付；2026-09-08 按文末五项要求就地补齐证据（保留原 711 项，另补 11 项，现 722 项待裁定）。未改 C++、未构建、未测试、未提交。上一批 380 项已验收，仍在未提交工作树中，必须作为本批起点保留。本批不提交、不推送。尚未批准执行。

### 范围与产物

| 范围 | 本次必须覆盖 |
|---|---|
| engine/ui/editor_surfaces | inspector、hierarchy、asset、console/output、animation、material、profiler、toolbox、status、toolbar、context deck 等全部剩余声明和内部 helper |
| engine/ui/editor_framework、editor_documents、editor_tools | 框架、文档、编辑工具的类型、函数、常量；editor_documents 不能因旧 coverage 漏列而跳过 |
| engine/ui/ui_runtime、ui_theme、imgui_backend | 项目自有接口与内部命名；不修改第三方 ImGui 名称 |
| editor-app/app | bootstrap、manager、product、render、startup、workbench、workspace 中尚未审完的声明、内部 helper 和实际调用 |
| 上批覆盖的 dgui/editor_widgets 与其他调用方 | 只核对同族遗漏、残留及本次真实消费者；不重新推翻已裁定名称，不开展另一轮全量提案 |

最终覆盖上述目录全部项目自有 .h/.cpp，逐文件区分上批已审、本次已审和未完成；不能用 scanner 扫过代替实际阅读。tests/labs/runtime-app 仅作为消费者跟进，不扩大到独立命名治理。engine/rendering 与 engine/platform 的 owner 留给下一批；Editor render 胶水属于本批。

复用 naming/repository.tsv 和 repository-coverage.tsv，不再新建一套总账。候选行保留原提案，填写 namespace、声明位置、真实职责、实际调用前后对照、收益、消费者、冲突和字符串风险；同头类型、函数和常量一起提交。无明显问题的普通名字无需逐项写 KEEP 长报告，文件覆盖记录即可；扫描命中但决定保留的名字简述理由。原始检索放 build/verification/maintenance-ui-editor-followup/，聊天只给摘要。

### 判断与停止边界

1. 优先消除实际调用中的重复上下文、步骤清单式长名、同族词根不一致。不能只对类型去前缀，漏掉配套函数和常量。
2. 不统一把 Result 改 Outcome，不按 Manager/Info/Provider 黑名单处理，不无条件删除 Editor/Dgui/Duct。删前缀后须在实际 namespace 和调用点仍能分清职责。Owned、Scope、Submitted、坐标空间、单位等有意义的区别保留。
3. 只改命名。行为、数据布局、owner、生命周期、错误链、视觉、文件名、namespace、CMake target 和 TEST suite/case 名保持。不得借短名引入 alias、wrapper、enum 或拆函数；发现结构/正确性问题记到 findings，另批处理。
4. 持久键、序列化/反射名、协议、shader 入口、ImGui ID、用户可见文本和外部符号不能机械替换。字面量先逐项分类：需同步的符号诊断、必须保留的稳定文本、需补证据的未知用途；不能以“不含 ###”证明是诊断。
5. 同名但不同职责用作用域和明确文件集隔离；检查类型与工厂/accessor 同名遮蔽。确定的 namespace 限定列入执行允许项，不能靠编译报错才发现一批遗漏。
6. 新名字存在语义争议或触及稳定合同，单列交 Codex；继续审完不依赖它的范围，不能遇到第一项争议就停止全批。

### 顺序与验证预算

**A. Grok 一次审完。** 先记录实际 HEAD、dirty 文件和本批相关内容指纹；优先 CodeGraph，不可用则 scoped rg。读相关模块事实和源码，更新一张完整候选表、覆盖记录及建议验证目标。此阶段不改 C++、不构建、不跑测试，不每发现几项就交接。不得重用上一批的 before 快照作为本批起点。

**B. Codex 集中裁定。** 逐组决定批准/保留/需补证据，确认字符串处理、作用域与限定名；按共享公共头形成执行映射。在此补齐具名 CMake targets、测试目录/过滤器及选择理由，实际 CMake/discovery 为准，不直接照抄上批 21 个目标。没有具体映射与验证清单前不执行替换。

**C. Grok 连续执行与一次验证。** 按裁定完成全部同族和消费者，组间只做差异/残留检查。最终以本批开工文件快照证明纯映射，不能把前批未提交差异算成本批。保留 TEST 名称和稳定字符串；文档仅同步当前符号，历史记录不改写。

| 验证项 | 边界 |
|---|---|
| 审计阶段 | 仅内容、覆盖和文档 diff 检查；引擎构建/CTest 次数为 0 |
| 映射证明 | 批前快照 + 批后源码指纹 + 作用域映射；限定名及字符串例外单列，不能放宽全工作树白名单 |
| 构建 | 现有 build/debug-msvc-ninja，全部具名目标一次增量；先直接 Ninja -n 预览，不清 cache、不另建树、不默认 configure |
| 测试 | 受影响 owner 的具名测试一次；模块目录发现，每个过滤器非零，第一次运行就保存 stdout/stderr 与退出码 |
| 预算 | 默认自动验证合计 10 分钟；裁定时若 dry-run/历史数据表明不足，先明确更大预算。超预算不自动扩到全量 |
| 复用 | 上批 768 项仅证明上批源码；本批没变的独立部分可复用，改到源码或依赖的目标需更新验证 |
| 失败 | 先定位代码/过滤/环境/锁文件根因，仅补跑受影响检查；不原样反复重试、不转全仓 |
| 不自动执行 | GPU、WSL、benchmark、全量 CTest、人工视觉及 archmap 全套生成；真正触发合同则明确记录并处理 |

**D. Codex 验收。** 核对实际 diff、字面量、作用域、测试和最终源码对应关系。交付本批项数/文件数、各子目录覆盖、尚未裁定事项、命令结果和证据位置。没有改善的文件允许保持原样，不能为凑数量改名。验收后才决定下一批，不自行继续 Rendering。

## 已验收：UI/Editor 集中命名

起点：main，已完成提交 95943620；开工记录真实 HEAD/脏树。范围是已批准的 C++ 符号迁移，保留其他任务成果。不提交、不推送。完成后交 Codex 一次复核。

### 固定决定

原 349 项逐行裁定，7 个新名修正；补 31 个同头函数/常量及 Application 遗漏，共 380 项。

| 顺序 | 唯一执行映射 | 项数 |
|---|---|---:|
| 1 | naming/approved-ui-dgui.tsv | 136 |
| 2 | naming/approved-ui-widgets.tsv | 158 |
| 3 | naming/approved-ui-editor.tsv | 84 |
| 4 | naming/approved-ui-application.tsv | 2 |

四组连续完成，组间仅做快速差异检查，不构建、不等待用户、不再审计其他模块。repository.tsv 保存最终 new/status/review_note，proposed_new 只是原提案，不得覆盖裁定。

- DguiColumn → ColumnLayout、DguiSplit3 → Split3Layout、DguiRowColumns → RowColumnsLayout：现有 Column()/Split3()/RowColumns() 工厂名保留，不能让新类型被同名函数遮蔽。
- EditorLaunchDesc → WorkspaceLaunchDesc；EditorWorkspaceUserExit/StartupFailed/RunOutcome → WorkspaceUserExit/StartupFailed/RunOutcome。它们表达整个 Workspace 启动，不用内部 Workbench 名称代替。RunEditor/RunProjectManager 保留。
- Context::Style() 与 Frame::Context() accessor 不改；新类型在受遮蔽处明确写 dgui::Style/dgui::Context，包括成员字段、返回类型和类外成员定义。静态检索未发现其他同 namespace 的现存声明冲突；这不替代实际编译。
- dgui::Button 和 editor_widgets::Button 分属基础交互层与目录控件层，可以同名。保持 namespace 限定；出现歧义只补正确限定名，不加 using namespace、不改职责或增设 alias。
- 保留 Owner/Scope/Frozen/Stable/Submitted、坐标模式、像素单位等含义。Result 不换 Outcome。文件名、目录、namespace、CMake targets、宏、字段布局及接口形状不变。

### 修改范围和证据

naming/ui-consumers.tsv 是当前核实到的 342 个源码/测试消费者起始清单，不是修改数承诺。开工重新搜索批准的旧符号；新增真实消费者同步迁移并报告，不能漏 tests/labs 或未启用平台的引用。不新增其他改名。

已核对公共声明、关联字段/函数、实际引用，并更正 forward declaration 为真实定义位置。旧表的家族通用示例已替换为逐符号实际引用；引用行有些是类型使用而非函数调用，不冒充动态路径测试。未审完的模块继续在 coverage 中保留，不标全仓完成。

1. 先把全部预期修改文件内容、SHA-256、当前 HEAD/dirty 状态和四张映射指纹存入 build/verification/maintenance-ui-editor-rename/before。一次快照即可，不整仓 zip，不覆盖上次 evidence。
2. 按整词同时映射，声明、定义、构造/析构、friend、forward、override、测试 fake 和调用一起迁移；不对短新名进行反向替换。
3. **保护测试发现名称**：当前有 152 处 TEST 的 suite 名与候选符号同词。测试套件/用例名保持原样，即 TEST(suite, case) 的两个名字不按类型映射；宏体中的真实类型照常迁移。其他 TEST_F/TEST_P/TYPED_TEST 要区分 fixture 类型与注册名称，未知情况记录，不能盲替换或静默少测。本次初查同名命中均为 TEST。
4. 字符串不能全局替换。已查到旧名主要用于错误诊断/传给校验 helper 的诊断前缀，允许只改这些符号引用；实际呈现的 label、DguiId.value、stableWindowId、ImGui ### 名、payload type、配置/JSON key、原生布局 blob、schemaVersion、日志 category 和路径全部不变。发现此前未查到的身份字符串，保留并列出例外，不自行迁移持久合同。
5. DguiScopedDockLayoutBlob/PaneStableKey 等只改 C++ 类型名；hostStableId/nativePayload/value 的内容和序列化规则不动。不得用 type-name 反射注册变化掩盖协议变化；若发现自动持久身份依赖，停相关符号并报告。
6. 文档只同步当前架构正文、engineering/reference 中确切 C++ 符号引用；保留自然语言的 DGUI/Duct 产品名称与控件族名。不可修改人工批准字段、视觉规则、ADR、archive、历史证据、命名 baseline。front-matter/生成文件不动，不运行 archmap。
7. 逐文件以快照应用映射复现结果。保护的 TEST 名/稳定字符串应在预期转换中保留；限定名补充逐处记录解析前后的同一个类型。不能用 --allow 忽略整个文件。字符级等价证据必须能区分映射、限定名和其他差异。
8. 不整文件格式化、不改行为、不顺手修已有 bug、不删 wrapper/服务/接口；仅将改名造成的局部对齐按原风格处理并在证据中单列。未完成的 B 波次结构/行为建议不执行。

### 一次集中验证

规则修改已由 Codex 检视 diff，并实际运行 python -m pytest tools/tests/test_check_naming_budget.py -q：19 passed（2026-09-08）。CLI、扫描根、分类和 baseline 语义没有修改。当前只改 C++ 名称不重复这组 Python 测试。

四组应用结束，使用已有 build/debug-msvc-ninja。先读取 CMakeCache 的 CMAKE_MAKE_PROGRAM，直接 Ninja -n 查看以下具名目标；不通过 cmake --build 转发 -n，不重新 configure/清缓存/建树。

| 构建及运行的测试目标 | 模块测试目录 |
|---|---|
| duct_test_dgui、duct_test_dgui_dock_contracts | tests/unit/dgui |
| duct_test_editor_widgets | tests/unit/editor_widgets |
| duct_test_editor_surfaces、duct_test_project_manager_surface_layout | tests/unit/editor_surfaces |
| duct_test_editor_bootstrap、duct_test_editor_run_outcome | tests/unit/editor_app |
| duct_test_editor_pane_registry、duct_test_editor_scene_pane_providers、duct_test_editor_workspace_composition、duct_test_editor_workspace_codec | tests/unit/editor_app |
| duct_test_editor_product_projection、duct_test_editor_scene_viewport_integration、duct_test_editor_viewport_picker、duct_test_editor_input_ownership | tests/unit/editor_app |
| duct_test_editor_gizmo_interaction、duct_test_editor_inspector_interaction、duct_test_editor_scene_editing_closure_contracts | tests/unit/editor_app |
| duct_test_project_manager、duct_test_project_manager_product_session | tests/unit/editor_app |
| duct_test_application_render_path | tests/unit/application |

同一次构建包含 duct_editor 与 duct_runtime（只编译链接，不启动）。上表 21 个测试目标均已核对当前 CMake 定义；选择覆盖已迁移 DGUI/控件/Surface 的 owner、布局 codec、交互与 bootstrap、两个 Application 校验入口。其他共享头引用先由机械证明与产品编译覆盖，不仅因为 include 就跑所有测试。

构建一次预算 30 分钟，测试总预算 10 分钟；命令使用现有 watchdog。dry-run 若显示依赖库大规模重建、目标缺失或输出目录不符，先诊断，不自动跑全量。纯改名漏项/限定名冲突允许修正后仅补相关目标，不在原命令失败后反复清 cache 重跑。

各模块目录逐目标锚定 ^target(::|$) discovery，要求匹配数非零，保存 suite/case 名称；执行对应测试，记录 passed/failed/disabled/skipped。不运行全局 CTest；不额外启用 labs/benchmark/GPU 配置或下载资源；不跑 WSL。同步而未编译的配置明确列出，不声称跨平台通过。

最后 git diff --check、advisory、受改文档链接检查。UI 算法和字符串/稳定身份保持不变，不新增人工视觉验收；若发现视觉/交互修改，撤出表外改动或按真实行为门槛处理，不用纯改名门槛豁免。

### 交付

只交执行项数、实际文件数、例外明细、映射等价证明、具名构建/测试结果和源码指纹、未验证配置。日志留 build/verification/maintenance-ui-editor-rename/。禁止提交；完成后停下，用户通知 Codex 从 Cursor 读取交付并复核，不再追加审计或新映射。

## 目标与固定边界

全仓项目自有代码都要审到、需要修改的都分批改完。目标是顺着入口可读懂实现，
命名准确、职责明确、重复与间接层有理由、资源生命周期可验证。
不是再做渲染架构重构，也不只清长名字。

暂停功能扩张期间执行本计划。保持现有行为、层级、持久格式、平台和 UI 合同；
已知正确性/泄漏问题另批修复，不作为 characterization 的期望行为固化。
不动第三方、生成文件，不新增 Deferred/Bloom、通用插件 SDK 或统一监控框架。
执行与验证遵守 [维护规则](../../../engineering/code-maintenance.md)，命名专项遵守
[命名合同](../../../engineering/naming-contract.md)。不在每个批次复制全量测试命令。

## 协作责任与当前执行入口

本轮由当前 Codex 任务负责治理裁定和持续把关，Grok 执行已裁定批次。
Codex 的交付不止总计划：核实问题、写具体执行单、审 Grok 的实际 diff、指出返修位置，
验收后补下一批。不能要求用户自己判断名字、挑发现、整理日志或重新设计方案。
Grok 提供源码证据和候选；候选不是执行许可。用户保留重大合同和产品决策，不承担日常逐项裁定。
用户转交 Grok 的结果或通过已授权协作渠道取得结果后，Codex 继续该流程；尚未取得结果不声称已复核。

命名检查入口修正 已执行并通过 Codex 代码复核，尚未提交。
Application 审计已由 Grok 交付；Codex 已定向核实 A-01～A-05，裁定记在 findings.tsv。
Application 启动整理 已执行并通过 Codex 验收。
physicalized abort 清理 已执行并通过 Codex 验收。
A 波次本轮执行项 A-01/A-03/A-05 已验收，A-02 保留，A-04 暂缓（未当作已解决）。
B 波次只读审计已由 Grok 追加到 inventory.tsv / findings.tsv，交 Codex 逐项裁定；未改源码、未构建、未测试、未提交。
40/40 与 1/1（A）以及 120/120、4/4、19/19、11/11（B）是执行者的审计覆盖记录，不代表 Codex 已逐文件独立复核全模块。
这两个阶段不得合并成“扫描全仓后自动改名”。

## 1. 先建立全仓清单，复用已有基线

审计者先核对 HEAD、工作树、AGENTS、适用 overrides、模块事实和 CMake。
使用 CodeGraph 的当前索引追踪符号/消费者；索引缺失或不覆盖时用 scoped rg，记录限制。
现有构建/测试记录先判断能否对应当前源码；审计阶段不运行引擎构建来“建立基线”。
只有准备改变未被测试保护的行为路径时，才补针对该路径的 characterization。

下表是覆盖范围，不是已发现缺陷清单。每行继续展开到真实子模块，不能抽样几个文件就标完成。

| 波次 | 范围 | 重点 | 当前状态 |
|---|---|---|---|
| A | engine/application；runtime-app | 试点验证命名之外的转发、状态、启动/帧入口 | 已审计（A-01/A-03/A-05 已执行验收） |
| B | engine/core、jobs、ecs、serialization | 共用 helper、类型语义、模板、失败与所有权 | 已审计待 Codex 裁定 |
| C | engine/resource、scene、camera、tools | 资产身份、加载/缓存、重复表示与 CPU 数据流 | 待审计 |
| D | engine/rendering 的所有子目录 | Scene/View/Forward owner、图身份、GPU 生命周期、分配 | 待审计 |
| E | engine/platform、ui；editor-app | 平台隔离、事件订阅、UI 状态和转发；不改变视觉 | 待审计 |
| F | engine/networking、replication | 协议/连接生命周期、错误恢复；保留真实 wire contract | 待审计 |
| G | labs、tests、tools、cmake、项目根配置与 CI | 重复 fixture、测试粒度、脚本可靠性、验证成本 | 待审计 |
| H | docs 和 Agent 入口/技能配置 | 与当前代码对齐、删除重复规则、过期计划归档 | 待审计 |

Rendering 至少分别覆盖：rhi、rhi_dispatch、vulkan、d3d12、frame_graph、gpu_runtime、
gpu_upload、render_core、render_assets、render_residency、render_runtime、render_transient_runtime、
scene_renderer、pipelines、overlays、postprocess、shader_system。
清单由实际 tracked 文件核对补全；新增目录也要归属，不能因不在表中遗漏。

输出放同一目录 `docs/plans/maintainability/`：`inventory.tsv` 记录覆盖，
`findings.tsv` 记录候选与决策，获准执行的批次才创建 `batch-<scope>-<pattern>.md`。
原始检索和扫描输出只放 build/verification，不建立第二套状态账本。

## 2. 审计先给可改的证据

inventory 字段：路径、模块 owner、入口/消费者、已检查文件数/总数、覆盖限制、状态。
findings 字段：ID、模式、声明位置、调用方、当前障碍、建议改法、保留理由/反例、
影响合同、风险、预计验证范围、决定（改/保留/待证据）、对应批次。

必须检查：命名；重复 helper/状态；无职责转发；函数与参数组织；推测性设施；
错误/防御边界；注释；资源生存期；测试可诊断性。不能只搜关键词或仅采用 scanner 输出。
不存在问题的模块记录“保留”及覆盖范围，不制造重构任务凑数量。

每项建议需有一个真实调用示例或完整行为路径。结构问题必须指出合并后 owner，
删接口必须搜索配置、平台、动态注册、测试接点与外部合同，不能仅凭一个实现。
复杂正确性问题列为单独修复，不交给机械替换执行。

## 3. 先校准一个模块，再滚动铺开

A 波次先交 Application 审计。决策者逐项确定改法，选最多两个有实际收益的模式作为试点；
不要求必须发现问题。产出真实前后代码示例、不可改反例、具名目标和测试范围。
试点验收后按同一模式滚动推进 B～H；各波次内部优先低耦合模块，公共基础改动单独控制消费者范围。
审计可以覆盖全仓，执行不能同时乱改全仓。资源正确性修复优先于风格收益。

批次必须写：起点、允许文件、具体替换/合并/删除表、保留项、现有消费者、
不变量、执行顺序、验证目标/过滤器、证据复用、时间预算、停止条件、交付内容。
名称变更表需要限定 namespace 和文件，不能把同名符号全仓盲替换。
执行者可以选择局部实现细节；不能自行补架构层、改变失败语义或加入兼容别名。
遇到新合同问题只停依赖它的批次，其他已定任务不受影响。

每批一个主要整改意图，允许消费者同步迁移。每批末运行约定检查一次，
一个波次末执行集成回归；若同一源码已有匹配证据则复用。
出现失败先定位，不立即 reset、不扩大到无关文件修到绿。
提交由当次任务授权决定；本计划不授权自动 push 或覆盖其他人的改动。

## 4. 把规则接入后续开发

每次实现结束审本次 diff：新增概念是否有消费者、是否重复已有代码、名字是否依赖长句、
错误/资源路径是否完整、验证是否超过必要范围。不要每次重新审全仓。
CI 保留构建、错误策略、边界等正确性门槛。命名启发式检查按首批执行单改成报告，
仍保留候选与脚本失败信号；不让词数规则替代命名裁定。其他扫描规则在 G 波次用应报/不应报样例校准。

内存要求从第一批涉及生命周期的修改开始采用维护规则 §4；测量点依现有 owner 复用。
是否需要常驻 Editor 面板由观测缺口决定，另列产品任务；本计划不偷加 UI。

## 5. 可直接交给执行 Agent 的首批任务

> 阅读本计划、AGENTS 和 code-maintenance.md。只执行 A 波次的只读审计，
> 范围为 engine/application 与 runtime-app，追踪必要调用方但不顺手审改它们。
> 先核对当前工作树；Application 改名起点为 ca4fbdf6，后续变化以真实源码为准。
> 使用现有 CodeGraph 或 scoped rg 检查本计划列出的九类问题，逐文件登记覆盖。
> 创建/更新 inventory.tsv 和 findings.tsv；每项给出声明位置、真实消费者、建议改法、
> 保留反例和最小验证范围。验证目标从 CMake 读取，不启动 build、CTest 或全仓扫描工具。
> 没有问题就记录保留，不凑重构数量。不得修改 C++、CMake、测试、规则或现有命名表。
> 可以自行纠正不影响范围的路径引用；涉及持久格式、owner、错误行为或 UI 改变时标为待决策。
> 最后只给覆盖数、最值得改的三项、不能判定的事项和文件路径；原始日志留在 build/verification。
> 到审计交付即止，不执行整改、不提交、不构建。

后续执行任务必须引用**已裁定的具体批次文件**；“按本计划优化所有代码”不是合格交接。

## 6. 完成定义

所有项目自有模块有覆盖记录；每项发现已改、明确保留或经维护者接受延期，不能用待审计冒充完成。
已改项能指出实际减少的阅读障碍；行为/生命周期证据覆盖真实入口，测试与最终源码对应。
波次集成验证、必要 GPU/平台和人工验收分别记录；人工项不能由 Agent 代签。
日常规则与执行入口一致，没有每次小改自动全量构建的残余指令。
报告实际审计覆盖、问题闭合数、构建/测试耗时与未决风险；不以基线行数或扫描分数验收。


## Application 旧批次补充复核（Codex，2026-09-08）

范围：git diff ca4fbdf6^ ca4fbdf6、归档 application-execution.tsv 的 23 条标识符/目标映射和 5 个文件移动，并对照当前实现及调用。此节是给下一次集中裁定的补充，不授权 Grok 中断当前任务改 C++。未构建、未运行测试、未修改源码。

结论：保留该提交，不发现需要因语义误导而撤回的命名。不能以当年的字数/后缀规则证明收益；下列结论依据实现。

- SceneRenderPathAdapter、RenderFrameNoDevice、FrameResourceBindingDesc、IFrameLifecyclePath、IFramePhysicalizationPath：删重复词后职责仍清楚，保留。
- WindowResizeCoalescer：Observe 保存最新 extent、TakeReadyExtent 按 33ms 合并交付，Coalescer 比 Coordinator 更具体；保留类型、对应两个源码文件及测试文件/目标。
- EventDisposition：确实只有 PassThrough/Consumed 两种处理决定，不是复杂产出；保留。
- RenderFrameOutcome：variant 包含 Presented/NotPresented/NoDevice，Outcome 不误导为 GPU 完成，保留。
- SupplementalFrameInactive/Submitted/Outcome、OnSupplementalFrameOutcome：成组表示附加窗口是否提交及其报告，保留。
- InitializeEngineResources：启动初始化会挂载资源根并注册内置资产，保留统一启动动作；不恢复完整步骤清单式名称。
- AbortPreparedFrame：调用方 ResolveAbortPlan 只在 SubmissionPrepared/SubmissionAttemptedNoGpuWork 选择 Prepared abort；已提交路径另行处理。新名保留 Prepared，未把失败前提变成无条件 abort；保留。
- NotifySubmittedFrameDeviceLost、IssueCompletedToken、ServiceSupplementalRetirements：Submitted/Completed 保留了重要区别；safe-point 在接口注释和 driver 调用顺序中明确。保留，不再缩成 NotifyLost/IssueToken。
- BuildSceneRenderSetupDesc、RenderPathRequiresEngineResources：保留，后者显式区分 scene 与其他 builtin modes。
- UnsubmittedCleanupResult→UnsubmittedCleanupOutcome、StartupAbortInfo→StartupAbortReport、LabOrTestFrameServices→LabTestFrameServices：旧名本来也成立，单凭后缀/Or 规则更换收益弱。当前名没有改变所表达的含义，不为纠正规则再做一次无收益反向改名，也不把这三项作为命名范例。LabTest 空标签仍是独立服务档案，不能删类型或改状态模型。

查到两项同组命名未收齐，提交给下一轮映射汇总（尚未执行）：

| 当前名 | Codex 推荐名 | 证据与收益 |
|---|---|---|
| ValidateSceneProductRenderSetup | ValidateSceneRenderSetup | scene_render_path_adapter.h:16 / .cpp:129；内部直接 BuildSceneRenderSetupDesc 后 ValidateRenderSetup。Build 已去 Product，Validate 遗漏；两者统一 SceneRenderSetup 词根。 |
| ValidateRenderFrameResourceBinding | ValidateFrameResourceBinding | render_frame_resource_binding.h:17 / .cpp:17；参数已是 FrameResourceBindingDesc。移除同一次类型改名遗漏的 Render，让函数与输入描述同词根。 |

备选比较：ValidateSetup/ValidateBinding 太泛；恢复 BuildSceneProductRenderSetupDesc/RenderFrameResourceBindingDesc 增加已删除的重复词。最终推荐上表两名。已对 engine/editor-app/runtime-app/labs/tests 搜索，新名无现存匹配。

消费者：第一项声明/实现与 test_application_render_path_lifecycle；第二项还涉及 SceneRenderPathAdapter、EditorRenderPath、ProjectManagerRenderPath 及 labs 的现有调用。实施时重新搜索完整引用并同步正文，不改校验逻辑、Error、token 或调用顺序。
两项并入 UI/Editor 下一轮获准映射及同一次验证，不为它们单独启动构建。后续执行单需具名覆盖 application render-path 与实际 editor/lab 消费者；当前只记录裁定，不声称未启用 labs 编译通过。


## UI/Editor 验收记录（Codex，2026-09-08）

- 起始 HEAD：`95943620af1f1963c03e58f58390aa8efc20f4a7`。独立核对四张映射指纹、批前快照和当前文件；380 项映射可精确复现 357 个文件的交付差异，另含已批准的 7 处 namespace 限定。TEST 名称保持。
- 当前交付文件 SHA-256 与执行者 after-sha256.tsv 相符。独立检查 274 处字符串变化，均为符号相关诊断及测试预期，未发现稳定 ID 或持久数据修改。
- 复核原始构建日志：首次两处 Context 类型遮蔽编译错误，补限定后指定目标构建成功；保留失败日志。21 个目标的原始 CTest 日志合计 768 passed、0 failed，无实际 skipped/disabled。首次测试输出捕获失败后重跑，保留事实，不写成一次通过。
- Codex 仅补正文符号：UI 合同、控件目录、coding overrides；控件盘点保留其历史基线并注明用途。批准状态、视觉裁定、产品名称未改。上述文档补齐发生在原 after manifest 之后，原记录不覆盖。
- 本次验收未重建、未重跑 CTest，复用与当前源码一致的交付证据；未执行 GPU、WSL、benchmark 或人工 UI 验收，不作相应通过声明。未提交、未推送。
- 原始证据：`build/verification/maintenance-ui-editor-rename/`。本批通过不代表全仓命名或可维护性整改全部完成。

文档验证：当前 UI 合同与控件目录的相对链接文件均存在，git diff --check 通过。历史 control-inventory 仍有已删除源码链接（如 editor_toolbox_pane_surface.cpp），保留其基线记录，不将该历史表声明为当前有效索引。


## UI / Editor 后续提案复核（2026-09-08）

结论：711 项保留为候选，尚不批准执行。此次核对交付、生成脚本及下列源码反例，不能称为已逐项裁定 711 项。Grok 只需补齐现有表和证据，不重做上一批，不构建、不测试、不提交。

### 一次补齐的事项

1. 恢复被误排除的五个真实函数：ProjectEditorAssetBrowserFolders、ProjectEditorAssetBrowserAssets、ProjectEditorAssetBrowserChildFolders（editor_asset_browser_model.h:141/143/145 及 .cpp，消费者 editor_asset_browser_surface.cpp）；ProjectEditorSceneHierarchyRows（editor_scene_hierarchy_surface.h:132 及 .cpp）；ProjectEditorSceneControls（editor-app/app/product/projection/editor_scene_controls_projector.h:26 及 .cpp，消费者 editor_product_surface.cpp）。finalize_tables.py 的 KEEP_OUT 将它们写成“不是标识符/假阳性”，事实错误。它们属于本批配套函数，按实现补真实职责和调用，不直接批准机械删词。同步纠正 keep-notes，保留原始交付记录。
2. 修正声明身份：EditorWindowSettings 定义在 engine/ui/editor_framework/editor_settings.h:40，namespace 是 duct::editor_framework；表中 editor_chrome_controller.h:92 / duct::editor 是使用位置，不能当定义。对全部候选统一核验“定义 vs 使用/forward”和 namespace；同一旧名在不同作用域不能用全局 seen[name] 静默去重。报告发现并纠正的条目，不要求为每行新增长文。
3. 补实际调用：不能把诊断字符串或包含类型名的半截源码当使用对照。例如 EditorChromeController 当前 before_usage 选的是错误文案，EditorSettings 选的是 log Category。选一个完整的构造/调用/声明消费语句，与当前实现对应；单列诊断字面量，不拿 240 字符截断样例代替语义证据。
4. 补覆盖证据：finalize_tables.py:file_inventory 自动把枚举文件标为“本次声明审”；generate_candidates.py 主候选来自 .h 和有限 Editor 前缀。这只能证明扫描清单存在。对 .cpp 内部 helper 和非 Editor 前缀的长名补检查，记录真实已审/仅枚举/未审，不能笼统写无未审文件。已有真实阅读证据可复用，不要求重复阅读所有文件。特别核对 Project/Load/Save/Apply/Handle 等未被生成器完整支持的动词。
5. 验证建议保留为草案，补齐实际 CMake 目标和测试目录；省略式 _controller/_source 等在执行前展开。此阶段无需运行 discovery 或构建。

### Codex 已澄清的裁定原则

- 不因两个 namespace 下同名就合并 Gizmo 枚举；本批不改职责和类型关系。是否去前缀看调用可读性，不能把跨层同名本身当错误。
- OVR-009 点名的冻结类型不是禁止拼写变化；允许纯 C++ 名称及规范引用同步，不能改变冻结的字段、枚举值、设置键和持久合同。具体新名仍需审查。
- ITool 的“未来 runtime tool”不是当前保留理由；应展示当前 namespace 与实际消费者。原名可以保留，但不能用假设需求替代证据。
- Editor 与 Project Manager 并列的名字按实际产品职责判断，不自动删 Editor。已有 SceneDocument 与另一 namespace 下同名不自动构成 C++ 冲突；WorkbenchSceneDocument 需要由实际 owner 职责支持，不能仅为全仓字符串唯一而改。

交付：一次补完现有 repository/coverage 与本地证据，摘要只列修正数量、遗漏函数、真实未审范围和剩余争议。仍由 Codex 集中裁定，未批准前不执行 711 项替换。


### 补交核对结论（2026-09-08）

本次核对 Cursor 补交、REPAIR.md、原表与当前表、源码抽查和 CMake。关键返修基本成立，进入 Codex 语义裁定；不再要求 Grok 重做候选表。仍不能将 722 项标为批准或把全部 UI/Editor 标成审完。

- 待裁定由 711 增为 722，五个错误排除和六个配套动词均已补入；465 条已应用记录与返修前逐字段一致。
- 上批 343 个 .h/.cpp 的当前 SHA-256 与验收 manifest 全部一致，没有因本次证据返修改源码。
- 722 条 declaration 行均包含对应名字；这项机器核对不证明每项职责已审。独立抽查 EditorWindowSettings、EditorChromeController、EditorSettings、IEditorTool 与投影函数的定义/使用，原指出的问题已修正。
- ProjectEditorSceneControls 的调用例仍只有多行调用首行，Codex 已据 editor_product_surface.cpp:1493 补成完整语句。不能把其余样例简单“无诊断字符串”当成全部语义正确。
- 验证草案中的 80 个不同测试目标均可在 tests/unit 的 CMakeLists 找到；尚未做 discovery，也不批准将这 80 个目标全部执行。正式清单待实际批准映射和消费者确定。
- cpp 内部 helper 的 1061 条枚举与 29 条动词族审阅已明确区分；未审部分保留。此次接收证据不关闭这些覆盖缺口。

下一步由 Codex 直接完成名称语义、同名冲突和验证范围裁定，Grok 等正式映射后再执行。不新增一轮无目的的全表返修。当前未构建、未测试、未提交。


## UI / Editor 后续命名正式执行

状态：**已执行，待 Codex 验收；不提交、不推送。** 本节取代前面的“等待裁定”和 A 阶段返修指令。起始 HEAD 为 `95943620af1f1963c03e58f58390aa8efc20f4a7`。上一批工作树完整保留；本批开工快照在 `build/verification/maintenance-ui-editor-followup/execution-before/`。

### 唯一改名清单

| 清单 | 项数 | 用法 |
|---|---:|---|
| [局部冲突处理](naming/approved-ui-followup-local.tsv) | 1 | 只作用于 engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp，先执行 |
| [正式主映射](naming/approved-ui-followup.tsv) | 779 | 整词同时映射，按 repository.tsv 的实际 owner 和消费者迁移 |
| [起始消费者](naming/ui-followup-consumers.tsv) | 346 个源码/测试文件 | 检索得到的起始范围，不是必须修改数量；新增真实调用方可同步，需记录 |
| [正式验证清单](naming/ui-followup-verification.tsv) | 43 个测试目标 | 所有组完成后统一验证一次；不执行原草案的 80 个目标全集 |

原 722 项中批准 715 项、保留 7 项；另外补入 22 个尚未迁移的 Result 同族和 42 个配套函数，共 779 项主映射。旧表中另外六个 Result 前缀早已迁移，保留历史后缀裁定记录，不重复执行。局部 helper 改名另外计 1 项。表中 proposed_new 是历史提案，执行只读上述 approved 文件，不拿所有 TSV 的 old/new 直接拼表。

这是 UI/Editor 的同一种命名迁移，包含其框架与产品消费者；不改变产品路径：Bootstrap → EditorRenderPath / ProjectManagerRenderPath → ProductUiHost / Workbench → DomainSession / WorkspaceSession → surfaces / widgets。commands、document、tools 仍归原 owner；两套 SceneDocument 和 Gizmo 类型不合并，类名变化不授权调整职责。

### 已定争议，不交给执行者重选

- 保留 EditorRenderPath、EditorRenderPathDesc、EditorRenderPathStartupGates；这是与 ProjectManagerRenderPath 并列的具体路径。保留 ResolveEditorWindowSizeConstraints，与 PM 使用不同尺寸政策，不能命名成公共政策。
- EditorChromeController → ChromeController：源码已有 PM 消费，实际是共用的窗口管理；同头 tokens/platform/state 随组改。Bootstrap 分派 PM 和 Workspace，去重复 Editor，配套 Default/Run/Resolve 同步。RunEditor 与 ResolveSuccessfulEditorRunOutcome 保留产品入口词根。
- ui_runtime::EditorUiRuntime / Desc → ui_runtime::Runtime / RuntimeDesc，职责仍是主题、图标、纹理政策、缩放运行时；DGUI Runtime 保持另一个 namespace，不互换 owner。
- EditorFrameDesc / EditorDrawContext → WorkbenchFrameDesc / WorkbenchDrawContext；Workbench 的输入不叫泛指 FrameDesc / DrawContext。
- editor::EditorSceneDocument → editor::SceneDocument；与 editor_documents::SceneDocument 分属 namespace，不构成同作用域定义冲突，不改任一实现、不新增 WorkbenchSceneDocument。
- EditorResetWorkspaceIntent → ResetWorkspaceLayoutIntent，避免与已有菜单 ResetWorkspaceIntent 混淆；保留 revision / geometry generation 字段及投递流程。
- editor_framework 的 IDocument / ICommand / ICommandContext / ICommandHandler / IPreviewMutation，editor 的 ITool 均保留现有接口和所有权，仅去重复前缀。OVR-009 的 DocumentType / InputContext / Settings 只同步 C++ 名称及规范引用，不加枚举值、字段或改变设置键。
- editor_widgets 的 GizmoOperation / GizmoMode 与 dgui 同名合法；保留显式 namespace，继续通过当前转换函数，不合并枚举。
- EditorIconRole 保留，真实定义在 ui_theme 生成头；EditorProjectIndex 保留，真实 owner 为 engine/tools；EditorSelectionOutlineConfig 保留，真实 owner 为 render_overlays。这三项从误把调用位置当声明的提案撤出，不触发生成器或 Rendering/tools 重命名。
- Result 后缀不变。补齐与已改输入/owner 配套的结果名称，包括 GizmoResult、WorkspaceFrameResult、ProductUiEventResult 等。不能再做 Result→Outcome。

### 名称遮蔽处理（同批完成）

1. 局部表将动画 cpp 的私有 DrawAnimationTimelinePane → DrawTimelinePaneContent，三个当前位置一起改；避免公开 DrawEditorAnimationTimelinePane 去前缀后与私有实现同名。它仍接收 view 参数，算法不变。
2. ScenePaneFrameContext::DrawInspector/DrawAssetBrowser/DrawConsole/DrawOutputLog 内对同名 surface 函数的调用必须用 `::duct::editor::Draw...`，不能误递归调用成员或改参数来消歧。
3. DomainSession 的 DocumentController、ProjectAssets、ProjectSession、SceneBinding、CommandRouter accessor 与类型同名；在该类的声明、成员定义和 Impl 类型位置，使用对应 `::duct::editor::Type` 限定，accessor 名不变。
4. IEditorCommandContext → ICommandContext 中 DocumentType() 的返回类型限定为 `::duct::editor_framework::DocumentType`；IDocument 的 CommandStack() 返回类型限定为 `::duct::editor_framework::CommandStack`。ToolManager 的 ViewportGizmoClaim() 返回值和存储类型限定 `::duct::editor::ViewportGizmoClaim`；SceneVisualReview::InspectorModel() 相同规则。
5. 已有 `editor_framework::`、`editor_widgets::`、`ui_runtime::` 等有效限定直接保留。PM detail::DrawStatusBar 与新 editor::DrawStatusBar 保持作用域；需要限定时只补正确 namespace，不改现有函数职责。
6. 其他同类遮蔽允许**仅给本次已批准符号的类型/自由函数引用加其真实 namespace**，逐处记录 before/after；类定义名、构造/析构名、成员 accessor 不得用错误限定替换。无 using namespace、无 alias。若必须换新名或改签名才能解决，暂停该依赖项报告，不能自行重选名字。

### 行为、文本与差异证明

- 字段、枚举值、函数参数/返回结构、调用顺序、布局、owner、生命周期完全不变；文件名、目录、namespace、CMake target 不改。
- **本批所有 C++ 字符串/字符/raw literal 逐字保持，包括日志类别、错误文案、TEST 预期、ImGui ID、拖放类型、设置/JSON键、用户文本。** 这是本批确定的可观察行为边界。旧类名出现在诊断文字中允许保留，不把它当漏改；不再让执行者猜哪段字符串可以替换。标识符和普通注释中的当前符号引用按表同步。既有 TEST suite/case 名保持。
- 不对源码整文件格式化。只允许纯映射和上述有限 namespace 限定；不新增测试、helper、设施或逻辑修复。
- 开工把本批相关文件与 SHA-256、实际 HEAD/dirty、两份 approved 映射指纹存入 build/verification/maintenance-ui-editor-followup/execution-before/；不得覆盖上一批或本次 A 阶段证据。批后 manifest 使用新文件。
- 等价证明以该开工快照为基线：先局部表，再主表；词法保护字符串/字符/raw literal 和 TEST 名；核对全部文本一致。namespace 限定以逐处明细叠加证明，不以“允许空白/允许所有变更”放宽检查。现有 check_rename_only_diff.py 的 HEAD 模式若无法隔离旧脏树，使用本批快照做同等严格比较，交付复现脚本；不要用整个 HEAD diff 冒充本批证明。
- 对受改源码再查旧标识符（排除受保护的 literal/TEST/历史文档）；生成代码和第三方不得手改。真实生成边界若出现本次主表符号，停止相关项并报告，不能直接编辑产物。
- 同步当前模块架构正文、UI 合同、控件目录和适用 overrides 的 C++ 引用，保留历史快照/旧提案、视觉批准状态和产品文本。纯正文符号同步不触发 archmap 生成；不得顺手改 front-matter。

### 执行顺序与一次验证

先完成局部冲突表，然后主表按 framework/runtime/widgets → surfaces → app product/workbench/workspace/bootstrap 和全部真实消费者连续迁移。中间只做快速差异/残留检查，不构建、不分组交接、不另启一轮审计。

- 构建目标：ui-followup-verification.tsv 中全部 43 个 target，加 `duct_editor`。实际项目 exe 覆盖产品集成；共享依赖由 Ninja 编译，不另列重复库。runtime-app 无本批独立 owner，不默认链 runtime exe。
- 构建树固定 build/debug-msvc-ninja。先读取 CMakeCache 中 CMAKE_MAKE_PROGRAM，直接 `ninja -C <该目录> -n <具名目标>`；不能透过 wrapper 的 `cmake --build -- -n`。预览不运行 configure。
- 本批明确验证预算 **30 分钟**（共享 UI 头较广）：具名目标一次增量构建、43 个测试过滤器一次运行。所有长命令使用既有 watchdog，预算不会授权清缓存、另建树或全量构建。
- 先编译再对清单指定的模块目录发现，逐 target 确认非零；运行 `^target(::|$)`。第一次就保存 stdout/stderr、退出码、发现数及 passed/failed/skipped/disabled，不因漏存日志重跑。预算不足则保留未完成，不自动拓展。
- 43 项选择依据：框架命令/文档/输入/设置，工具事务，两个文档实现，surface/widget，UI runtime；产品覆盖启动/PM共用host、投影/输入、日志、Workspace 的 state/accepted/ops/geometry/session/codec/composition。未选择的同库测试和平台适配不因“可能更保险”追加。
- 上批 768 项不能给本批改过的目标背书；未变化的独立部分不重复验证。测试通过后的文档修改不触发再次构建。失败先分类，只补跑修正影响项，所有失败如实留档。
- 不运行完整 CPU/CTest、GPU、WSL、benchmark、全量 Python 或人工 UI；本批没有算法/同步/视觉修改。发现行为差异即违约，不靠纯改名门槛放行。
- 最后 diff check、命名 advisory 和受改当前文档链接检查；命名扫描仍是提示，不要求分数下降或全仓旧名归零。

交付：主表/局部表完成数、实际文件数、限定名明细、字符串/TEST 保持证明、具名构建测试结果、最终源码指纹、未验证配置和原始日志位置。只发简短中文摘要，不贴编译输出。完成停下，由用户通知 Codex 复核；不提交、不自行推进下一批。

剩余覆盖：1061 个 cpp 内部 helper 的枚举不等于逐项语义审查；本次只补本组已确认的配套和冲突，不声称全部 UI/Editor 人味治理完成。后续先验收本批再按实际残留安排，不因为既有表计数而无限改名。


## UI / Editor 后续命名验收结论（Codex，2026-09-08）

结论：780 项迁移验收通过；原交付 370 个文件，经 Codex 撤回两份历史文档的本批替换，最终迁移差异为 368 个文件（145 .h、202 .cpp、21 .md）。本节与覆盖表属于验收记录，不计入上述迁移文件数。未提交、未推送。

- 两份 approved 映射指纹与 Codex 裁定记录及开工记录一致。独立按词法保护、局部表、主表和逐处例外重放，347 个 C++ 文件精确相等；全部字符串/字符/raw literal 与 TEST 名不变。44 处例外实际为 43 处 namespace 限定加 1 处生成枚举成员 EditorIconRole::EditorSettings 恢复，未修改生成头。
- 370 个原交付文件均匹配 after 指纹、开工快照均匹配 before 指纹。新快照中 162 个与上一批重叠的 C++ 文件匹配旧验收记录；另 181 个未参与本批的上一批 C++ 文件保持原哈希。没有两批范围外的新 C++ 修改。
- 23 份原文档差异均仅为批准的符号替换，架构 front-matter 未改。其中 control-inventory.md 和 asset-rendering-review.md 明确是历史基线记录，Codex 从本批 execution-before 恢复两文件，保留更早工作树内容；原交付证据不覆盖，复核后的指纹另存。当前文档没有新增失效链接；既有历史链接不冒称全部有效。
- 原始构建日志显示三轮编译失败：生成枚举同名、产品 DrawStatusBar 遮蔽、测试夹具/绘制 helper 遮蔽；补正后最后一次具名 Ninja 构建成功。最终参数确含清单的 43 个测试目标及 duct_editor，Editor 在前一轮已链接，最终构建覆盖其最新状态。没有源码文件比最终成功构建日志更新。
- 独立读取 43 份 discovery 与 run 日志，每个过滤器非零，发现数与通过数一致，合计 953 passed、0 failed，未发现实际 skipped/disabled。执行者修正的是日志计数解析，复用已保存的首次测试输出，未靠重跑改写结果。
- Codex 未重建、未重跑测试；执行 git diff --check 通过。未执行 GPU、WSL、benchmark、全量 CTest、archmap 生成或人工 UI，不作相应通过声明。

证据：build/verification/maintenance-ui-editor-followup/execution/ 保留原交付；codex-execution-review.json 保存独立复核统计及历史文档恢复后的指纹。两批可进入提交整理；是否提交由用户指令决定。余下 Rendering/Platform、基础模块及未审内部 helper 仍按宏观计划处理，不能以本次验收宣称全仓完成。
