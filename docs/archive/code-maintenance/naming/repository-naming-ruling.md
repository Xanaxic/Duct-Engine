# 全仓命名表集中裁定与执行安排

> 已归档：本文件保留当时的执行要求，不再作为任务入口。2026-09-08 收口；log-types 独立任务已并入集中改名，采集任务已被裁定结果取代。

状态：55 项已由 Grok 连续应用，Codex 已复核通过，尚未提交。原 186 行已逐项裁定，Codex 补了同头两个函数，共 188 行。
权威决策在 repository.tsv 的 status/new/review_note/execution_group；proposed_new 保留原提案。
原 reason/risk 是执行者的提案证据，冲突时以本次 review_note 和本单为准。

## 裁定结果

| 状态 | 行数 | 处理 |
|---|---:|---|
| 已应用 | 30 | 保留历史执行记录，不重新执行；不是本轮重新独立审完所有旧改名 |
| 已应用并复核 | 55 | 四组已完成，共用一次构建/测试验证 |
| 保留 | 93 | 拒绝无收益或改变承诺的改名；其中一行是重复提案，并入其批准行 |
| 需补证据 | 10 | 符号家族议题而非可执行映射，具体缺口已逐行写明；不阻塞 55 项 |

这不是全仓审阅完成证明。coverage 中多个模块仅做声明扫描，Editor/Dgui/Render 等大族及
tools 持久边界尚未给出实际改名。后续继续补全，不能把“未提案”标为“名字都合理”。
本轮没有重新逐文件审计全部仓库，只对本表及相关实现/调用/测试接线作集中裁定。

关键修正：

- FrameGraphTextureDesc/BufferDesc 有 importedOwnership/lifetime，不能加 Transient 限定。
  改为 frame_graph::TextureDesc/BufferDesc；ResourceKind 同理用 namespace 区分。
- RecordIfDeviceRemoved 会在未发生移除时返回 false，保留 If。
- retirement tracker 跟踪状态，backend 才销毁原生资源；用 PresentationRetirementTracker，
  不把它伪装成资源 Registry。rhi::detail 没有提供 Presentation 限定，相关类型仍保留它。
- 两行 BackendPresentationRetirementServiceResult 提议不同新名，统一为
  PresentationRetirementStatus；后一行仅记录并入，不二次执行。
- 92 行 Result→Outcome 提案不按后缀批准（含上述一条重复）。返回值结构和交互结果用 Result
  是正常写法；此前命名合同残留的“Result 专属模板”规则已纠正。
- 完成 token helper 的 application/runtime namespace 不同，不因同名就宣布冲突。
  RetireAfterCompletedWork 保留“调用前工作已完成”的条件，不改算法或等待策略。

## 连续执行分组

| 顺序 | 文件 | 数量 | 范围 |
|---|---|---:|---|
| G1 | approved-g1-log.tsv | 9 | 上轮六个类型及 RingBuffer/AsyncSink/AsyncSinkConfig 一起完成 |
| G2 | approved-g2-retirement.tsv | 12 | RHI token、GPU runtime helper、presentation retirement 同组迁移 |
| G3 | approved-g3-frame-graph.tsv | 33 | FrameGraph 配套类型及 BuildDebugDump/BuildCompilePlan 一起完成 |
| G4 | approved-g4-platform.tsv | 1 | Window::Impl 的 Win32 最大化切换私有函数 |

组是检查和恢复的边界，**不是四次让用户批准或四次构建**。连续完成四组，再统一验证。
沿用现有工作树，不回退此前成果，不提交、不 push、不 stash/reset/clean。
允许 G1→G2→G3→G4 顺序应用；同组使用同时替换，禁止 A→B→C 的串联替换。

approved-consumers.tsv 列出当前 96 个引用文件（源码/测试/架构正文）。原检索另命中
tools/naming_budget_baseline.txt，已排除；基线是历史扫描数据，不自动重写。
这份文件清单是起始定位，发生并发变化时新增真正消费者可同步迁移并记录，不能遗漏。
不得扩展到 Result、Provider、VFS、ECS、CVar 的结构/行为修复。

## 如何避免改名混入逻辑修改

1. 开始时保存全部允许文件内容及 SHA-256 到 build/verification/repository-naming/before，
   记录当前 HEAD、脏文件、四张执行表的指纹。已有修改是起点，不与 HEAD 盲比整树。
2. 按旧标识符和 owner namespace 定位；普通声明/实现/注释符号引用按表逐词替换。
   文件名、CMake target、宏、TEST 名称不在表中，不改。
3. 同名跨 namespace 不是改领域名的理由。例如 frame_graph::TextureDesc 与 rhi::TextureDesc
   应并存。仅在受影响使用处补明确的限定名，禁止新增 using namespace 来消歧。
   对已有 FrameTextureDesc/FrameBufferDesc 别名，只更新右侧，不新增或删除别名。
4. 构造/析构、friend、forward declaration、virtual override、测试 fake 必须跟随。
   不改字段布局、所有权、token 语义、phase、锁、memory order、清理顺序或失败路径。
5. 字符串中如果是诊断内的 C++ 符号引用，可以只替换该符号并同步相关预期。
   但序列化键、协议/JSON 属性、反射稳定名、shader/native API 字符串不按表盲改；
   命中后保留原文并记录来源。若类型改名会改变自动生成的持久身份，停该符号并报告，
   继续无关映射，不能擅自兼容迁移。
6. 每组完成先做快速文本证明，不构建：用批前快照应用映射应复现结果。
   单独记录必要的 namespace 限定差异（原位置、解析到的同一个类型、修改后用法），
   这些不能靠 checker 的 --allow 直接忽略。真实额外差异必须解释或撤销本批多余编辑。
7. 不整文件格式化，不补镜像测试，不改变无关注释。只换架构正文符号，不动 front-matter
   和生成物；无需 archmap 生成。当前旧名清零检查只限有效代码引用，历史表/日志不算。

## 一次集中验证

四组全部应用之后，使用现有 daily tree。先读 CMAKE_MAKE_PROGRAM，直接 Ninja -n 预览下面
整组目标，记录任务数/编译与链接范围。预览不经 wrapper 转发 cmake 的 -- -n。
不重新 configure，不另开 build tree；发生自动 regeneration 如实记录。

这次影响 RHI/FrameGraph 公共头，不能承诺仅编译几个文件。允许在这个集成点进行一次具名的
广泛增量构建，代替四轮重复构建。预算：构建最多 30 分钟，测试最多 10 分钟；
Windows 长命令用 watchdog，达到预算不重试原命令，记录未完成项交 Codex 安排。
若 dry-run 显示清空缓存式的依赖重建或目标不匹配，先诊断，不启动构建。

构建叶子目标（当前 CMake 已核实）：

```text
duct_editor
duct_runtime
duct_test_log_failure_model
duct_test_editor_output_log_store
duct_test_project_manager
duct_test_project_manager_product_session
duct_test_presentation_target_retirement
duct_test_gpu_runtime
duct_test_gpu_progress
duct_test_rhi_presentation
duct_test_frame_graph
duct_test_frame_graph_physicalize
duct_test_render_core
duct_test_render_runtime
duct_test_application_render_path
duct_test_forward_pipeline
duct_test_postprocess
duct_test_analytic_grid_overlay
duct_test_editor_selection_outline
duct_test_imgui_viewport_backend
```

这些产品叶子覆盖当前 Windows 后端和产品接线编译；测试覆盖名字所属合同与直接消费者。
shared mock 的引用同步靠映射证明，不因所有测试包含它就重跑全仓。
不自动添加其他 target。错误仅是批准改名遗漏/限定名冲突时自行修正，再补编译受影响目标；
发现非命名问题单列，不把修复扩大成另一轮重构。

测试只运行上述 duct_test_*。分别在 build/debug-msvc-ninja/tests/unit 的 core、editor_app、
application、rendering、imgui_backend 目录发现，逐目标锚定前缀确认非零，再集中运行各组。
先确保对应可执行文件已由本批源码编译；报告通过/失败/disabled/skipped，不用总数掩盖漏测。
产品 exe 本批只编译链接，不启动 UI，不声称人工验收。

GPU integration 和 benchmark 源码同步，但不为纯改名启用 GPU/benchmark 配置或重新下载资源，
不跑 WSL；这些未编译配置明确列为验证限制，不声称通过。若改动超出符号迁移，
相应行为门槛恢复适用，不能用此单豁免真正的渲染/平台变更。
最后只跑命名 advisory、git diff --check 和文档链接检查，不跑全量 Python/archmap。

## 交给 Grok 的任务

连续执行四张 approved 映射共 55 项，按本单保存快照和差异证据，全部完成后一次集中验证。
不要重新讨论批准项，不用 repository.tsv 中 proposed_new 覆盖最终 new。
93 个保留行不执行，10 个家族缺口不夹进当前改名，也不把它们标成已完成。
不在每组末暂停等用户，不并行启动多个构建。仅真实合同冲突暂停相关符号。
交付应用数、未完成项、等价证明/限定名差异、实际验证结果与日志路径。
Codex 一次复核这批完整 diff，再安排尚未覆盖的命名家族。
