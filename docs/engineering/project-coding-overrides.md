# 项目级代码准则覆盖

更新时间：2026-09-08
适用范围：仅覆盖 `docs/engineering/agent-coding-guidelines.md` 中不适合本项目的差异项。

## 使用原则

1. 只写差异，不复制 Base 全文。
2. 未在本文档声明的规则，默认沿用 Base。
3. 规则优先级统一见 `AGENTS.md` 的 `Task Authority and Scope`；本文的适用覆盖项优先于 Base。
4. 所有覆盖项必须写明原因与生效范围。

## 按改动范围选读

以下是定位索引，实际约束以各条正文为准。所有模型都遵守适用条目，不把不相关条目施加到当前任务。

| 改动范围 | 对应条目 |
|---|---|
| 身份、持久化、跨模块基础 | OVR-000 |
| 布局敏感的数据类型 | OVR-001 |
| 渲染路径、FrameGraph、后端与资源合同 | OVR-002 / OVR-010 |
| 启动呈现 | OVR-003 |
| DGUI primitive/widget/backend | OVR-004；可见 UI 同时核对 OVR-007/008 |
| 新增 engine 静态库 | OVR-005 |
| 新增或修改测试断言 | OVR-006 |
| UI 视觉/交互与表达层 | OVR-007 / OVR-008 |
| 中央枚举/清单/EngineContext 扩展 | OVR-009 |
| Windows 构建与验证 | OVR-011 |

覆盖项只保存真实项目差异、范围与理由，不添加没有实际冲突的仪式。

## 覆盖清单

### OVR-000: 正规引擎方案优先，禁止为阶段目标走捷径

- Base Rule: `AGENTS.md` Non-Negotiable Rules；Base 第 5 章 架构与设计约束
- Override: Duct Engine 以正规游戏引擎架构为目标。实现任何 runtime/editor/tooling 功能时，不能因为当前缺少 GUI、Editor、Asset Database、Project System、cook/pack 管线或其他前置能力，就用路径 hash、运行时 handle、硬编码 ID、临时映射、silent fallback、测试专用约定来替代本应存在的稳定概念。缺前置能力时，在已授权范围补齐正规基础或拆分工作；改变产品/架构等合同则报告所缺决定，不自行造替代模型。只有确实需要设计时才另写计划。
- Scope: 全仓库，尤其是 `engine/core/**`、`engine/resource/**`、`engine/scene/**`、`tools/asset_importer/**`、序列化/manifest/持久文件格式、跨资源引用、跨场景引用、editor-facing 数据模型
- Reason: 引擎核心模型一旦被临时捷径污染，后续资源、场景、Prefab、Editor、Cook、Pack、Save、Network 都会继承错误身份和生命周期语义，导致反复返工。
- Risk: 正规 foundation 可能让单个 batch 变慢、拆分更多；但这是有意取舍，优先避免未来推翻核心契约。
- Verification: Review 时必须检查新增 public API、持久格式、跨模块引用是否使用正规身份/生命周期/边界模型；若出现 `AssetId`、`EntityHandle`、GUID/UID、path hash、fallback、temporary mapping、test-only ID 等词，必须明确其语义域、生命周期、迁移策略和是否允许进入 public contract。

### OVR-001: 成员布局与标志位意识

- Base Rule: 第 4.1 章 C++ 可维护性习惯；第 4.2 章 C++20 写法取舍
- Override: 新增或修改布局敏感类型时，应留意成员顺序、对齐填充和多个独立布尔状态带来的空间浪费；可在不损害语义清晰度的前提下，将大对齐成员优先放置，或把多个可组合标志合并为类型安全 flags。互斥生命周期状态仍应使用窄底层类型的 `enum class`，不要为了压缩空间表达出无效组合。
- Scope: `engine/**/*.h`、`engine/**/*.cpp` 中的组件、资源元数据、RHI/GPU 描述、序列化布局、热路径批量数据结构
- Reason: 引擎代码中存在 ECS 组件、渲染命令、资源描述等高频或批量存储类型；保持布局意识可减少无意 padding 和缓存浪费。
- Risk: 过度追求紧凑布局可能破坏字段语义顺序、designated initializer 可读性、序列化/反射/GPU/外部 ABI 兼容性。
- Verification: 对有协议含义的布局使用 `static_assert(sizeof/alignof/offsetof)` 或对应序列化/GPU 测试锁定；普通类型以代码评审确认语义清晰、未引入无效状态组合。

### OVR-002: RF-00 渲染地基架构锁

- Base Rule: `AGENTS.md` Non-Negotiable Rules；Base 第 5 章 架构与设计约束；Base 第 6 章 错误处理与可观测性
- Override: 渲染相关 runtime/editor/tooling 改动必须遵守 RF-00 锁定方向：`duct::app::IRenderPath` 只是 application adapter，renderer 内部主抽象是 `IRenderPipeline` / `RenderPipelineInstance`；产品 scene rendering 必须经 `RenderSetup` / `RenderFrameLifecycle`；clear/triangle/textured_quad 只能是 lab/test/sample/backend smoke；D3D12 是 public backend parity target；FrameGraph 是 frame resource state/pass scheduling/barrier/lifetime/aliasing 的最终 owner；旧 material/mesh/shader/cook schema 只能由显式 migration/cook 工具升级，runtime 不做 silent compatibility；plugin 必须是 manifest/version/lifecycle/extension registry，不得退化为 callback list。
- Scope: `engine/rendering/**`、`engine/application/**`、`runtime-app/**`、`editor-app/**`、`labs/rendering_lab/**`、`tools/**` 中涉及 rendering/cook/plugin 的改动，以及对应 `docs/architecture/**`、`docs/plans/**`
- Reason: 渲染地基正在从当前 preview/Vulkan-forward 路径迁移到长期工业化 contract；如果继续扩大 app render path、Vulkan-only 假定、局部 barrier、runtime 双读旧 schema 或 callback 插件，会把后续 RF 批次锁进短期架构。
- Risk: 某些短期 demo 或迁移批次需要更多前置工作；但这是有意取舍，优先保证 renderer public contract 不被临时路径污染。
- Verification: Review 时必须检查真实产品入口、owner、状态机、D3D12 parity 信号、FrameGraph ownership、schema migration 路径和 plugin lifecycle。出现 fallback、unsupported、compatibility、callback、RenderPath、barrier、schema、D3D12、FrameGraph 等词时，必须确认它们没有形成 RF-00 禁止的 public contract。

### OVR-003: 启动呈现层功能冻结

- Base Rule: `AGENTS.md` Non-Negotiable Rules 第 1、4、5 条；Base 第 5 章 架构与设计约束；Base 第 7 章 变更策略
- Override: 收敛期内仅允许修复 `startup_presentation` 的 bug、安全问题、Linux typed-unavailable 契约，以及满足既有 gate 所必需的问题。禁止新增视觉特性、DPI tier、动画类型或平台后端；任何功能扩张必须先提交带明确产品理由和默认产品路径消费者的独立计划。
- Scope: `engine/platform/startup_presentation/**` 及其架构文档、测试和产品接线
- Reason: 当前启动呈现层已经闭合 Editor 启动消费路径，但其实现规模与产品收益不匹配；收敛期应维持既有契约与正确性，不继续扩大非核心表面积。
- Risk: 新的启动视觉需求或平台实现会被推迟；这是有意取舍，避免在核心产品闭环完成前继续增加独立 native presentation 成本。
- Verification: Review 时区分 bug、安全、typed-unavailable/gate 修复与功能扩张；出现新的视觉状态、DPI 分级、动画种类或平台实现时，必须有独立计划及真实默认产品路径证据。

### OVR-004: DGUI widget 级表面积冻结

- Base Rule: `AGENTS.md` Non-Negotiable Rules 第 1、4、5、10 条；Base 第 5 章 架构与设计约束；Base 第 7 章 变更策略
- Override: 收敛期内冻结 widget 级 public API 的增长，不得在 `duct::dgui` 中新增 `*EditDesc`、`*NodeDesc` 等“一个控件一个入口”的 API。canvas primitive 层不冻结：rect、line、text、icon、image、clip、hit-test、style scope 等 primitive 在编辑器 UI 重写确有需要时可以新增，但 PR 必须说明为何不能由现有 primitive 组合实现。允许 bug 修复、安全修复和既有契约收敛。UI 表达层可以把已有颜色/几何/交互 helper 收进 `dgui_color` / `dgui_layout` / 既有 `dgui::InteractionResult`，产品 recipe 只进 `editor_widgets`；这仍不是授权新增 widget 级 DGUI API，也不是授权替换 imgui_backend。
- I1 定向准入：用户批准 `dgui::NumberEdit`，用于全部 Inspector 数值与 ColorPicker。
  原生文字输入、3 logical px 点击/拖动判定与会话状态不能用纯 Canvas 绘图组合替代；
  视觉仍只由 `editor_widgets::NumberField` 提供。仅准入此数值控件，其他 widget 表面积继续冻结。
- Scope: `engine/ui/dgui/**`、`engine/ui/imgui_backend/**` 及其直接测试和架构文档
- Reason: DGUI primitive 层是正确的 Duct-owned 可替换边界；继续扩大 widget 级 API 会加深仓库内两种 UI 构建模式，而冻结整个 DGUI 又会阻断建立在 primitive 上的编辑器 UI 重写。
- Risk: 个别语义控件需要在调用侧组合更多 primitive；若误把真实 primitive 缺口当作 widget 需求，可能产生重复代码。
- Verification: Review 新增 DGUI public API 时必须先分类为 primitive、widget 或 host seam；widget 增长应被拒绝，primitive 增长必须附带不可由现有 primitive 组合的证据，bug 修复不得被误判为功能扩张。

### OVR-005: 收敛期新模块准入

- Base Rule: `AGENTS.md` Non-Negotiable Rules 第 4、5 条；Base 第 5 章 架构与设计约束第 4 条
- Override: 收敛期内新增 engine 静态库 target 时，PR 必须指出当期默认产品路径中的真实消费者，包括执行它的用户操作或帧阶段。只有模块、CMake target、单元测试、lab 或未来文档，不构成产品消费者；没有当期消费者的新库不得合入。
- Scope: 全仓 `engine/**` 中新增的 `add_library` target，以及对应产品接线、测试和架构文档
- Reason: 仓库已有“设施已建、无人消费”的系统性问题；新模块准入必须从源头证明真实产品承重，而不是继续积累待接线基础设施。
- Risk: 前瞻性 foundation 可能需要拆成先接消费者再抽模块的不同批次，短期吞吐降低。
- Verification: Review 新增 engine target 时必须沿默认产品入口追到该 target 的运行时调用路径，并记录用户操作或帧阶段、owner、失败行为和自动化证据；无法追到真实消费者时拒绝合入。

### OVR-006: 测试断言必须可诊断

- Base Rule: Base 第 8 章 构建与测试门槛；Base 第 11 章 Definition of Done（实际验证结果）
- Override: 全仓新增或修改的测试断言必须满足三条规则，且无例外条款。第一，禁止用 `EXPECT_TRUE(a == b)`、`EXPECT_TRUE(a < b)` 等布尔表达式隐藏比较值；整数和精确值使用 `EXPECT_EQ`，浮点使用 `EXPECT_FLOAT_EQ`、`EXPECT_DOUBLE_EQ` 或带显式容差的 `EXPECT_NEAR`，`EXPECT_TRUE` 只用于本身返回 bool 的谓词。第二，禁止新增测试私有的 `AlmostEqual`、`NearlyEqual`、`ApproxEq` 等浮点近似 helper；使用 `EXPECT_NEAR` 或 `tests/shared/` 中的共享 helper。第三，一个 `TEST` 只覆盖一个可命名行为，禁止新增 `TEST(X, CoversBehavior)` 式整 API 面巨测。本次新增或修改的断言、测试用例遵守本规则；相邻整改仅限同一行为且风险低的部分，不因触及文件扩大为整文件迁移，也不只为转换发起独立批量重写。
- Scope: 全仓 `tests/**` 中新增或修改的断言、测试 helper 和测试用例组织
- Reason: `tests/unit/math/` 已有 39 个单 TEST 文件和 1,025 个 TRUE 类断言，失败时主要只报告 `Actual: false`；这些测试有覆盖价值，但诊断能力不足。该模式已批量复制，必须阻止它扩散到 rendering、editor 等新测试，而不是返工现有覆盖。
- Risk: 自定义类型可能需要逐字段断言或提供可打印表达，单个测试会比布尔比较更啰嗦；这是为了换取失败时可定位证据而接受的成本。
- Verification: Review 新增或修改断言时检查比较宏、容差来源、私有近似 helper 与测试命名；出现 `EXPECT_TRUE(` 或 `ASSERT_TRUE(` 且表达式内包含 `==`、`!=`、`<`、`>` 时必须质询。当前不增加脚本强制；若后续出现规则漂移，再在 `tools/` 增加轻量检查。

### OVR-007: UI 视觉语言裁决权

- Base Rule: `AGENTS.md` Non-Negotiable Rules 第 5、6 条；Base 第 5 章 架构与设计约束；Base 第 7 章 变更策略
- Override:
  > **UI 视觉语言裁决权**:所有 UI 视觉/交互语言决策——语义控件的样式、变体集合、
  > 变体与产品区域的映射、颜色语义分配、affordance 契约——由用户裁定,以控件目录
  > 规范文档为唯一裁决源。AI 执行方仅负责盘点、按已裁定规范实现与迁移。规范未覆盖
  > 的视觉决策一律停下询问,禁止现场发明画法。新增或修改任何用户可见控件时,必须
  > 引用控件目录中的对应条目;目录中不存在的控件语义,先提交目录变更请求。
- Scope: 全仓所有用户可见 UI，重点包括 `editor-app/**`、`engine/ui/dgui/**`、`engine/ui/editor_widgets/**`、`engine/ui/editor_surfaces/**`、Project Manager、Editor、runtime UI、工具与辅助窗口。本文所称控件目录规范文档固定指向 [`docs/reference/editor-ui/control-catalog.md`](../reference/editor-ui/control-catalog.md)。
- Reason: 将 UI 裁定入口固定到 AGENTS 强制阅读链中的单一仓库文档，避免不同会话、产品区域或实现层各自形成未获批准的视觉与交互约定。
- Risk: 控件目录尚未覆盖的用户可见改动必须等待明确裁定，因此可能阻塞原本可直接实现的局部 UI 需求；该阻塞用于保护裁决边界。
- Verification: Review 任何新增或修改用户可见控件的变更时，必须核对提交说明引用 [`docs/reference/editor-ui/control-catalog.md`](../reference/editor-ui/control-catalog.md) 中的现有条目；引用缺失、条目不存在或实现自行扩展条目语义时拒绝合入。

### OVR-008: UI Language 收敛执行锁

- Base Rule: `AGENTS.md` Non-Negotiable Rules 第 1、4、5、6、10 条；Base 第 5 章；Base 第 7 章
- Override: Editor UI 表达层收敛只允许按 [`docs/engineering/ui-language-contract.md`](ui-language-contract.md) 的单个 UL batch 推进。合同 Status 不是 `approved` 时禁止 UL-1+ 实现。禁止 `V3` / `Legacy` / `Compat` / `NewXxx` 生产命名；禁止新增 `surface_utils.h`、`ui_common.h`、第三套 token 文件或 engine UI 静态库；禁止把标准 Select / Button / Search / Tab / PanelHeader / Toolbar / 普通 Row chrome 再手绘一份；禁止把 ImGui cursor 死 API 当 canvas drop-in；禁止把目录已登记的区域按钮视觉族抹成一种皮；禁止借本工作改 Dock 冻结文件（UL-1 替换局部 `WithAlpha` / `IsFiniteRect` 除外）。新旧 API 并存或兼容包装视为该 batch 未完成。Surface-facing 家族公开 API 必须是合同 §2.1（`editor_widgets::Select` 形状：`context + canvas + rect + dgui::Id`）。
- Scope: `engine/ui/**`、`editor-app/**` 中与 Editor/Project Manager 可见 UI 相关的改动，以及对应测试和文档
- Reason: 当前 UI 的病灶是同一视觉多种绘制、没有家族合同，而不是缺少另一套框架。开放式“重构 UI”会让 agent 再造 token、layout engine、兼容层，或把 Tab/Toolbar 收进万能 Header。
- Risk: 未批准的视觉决策和跨家族大改会被挡住；这是有意取舍。
- Verification: Review 时核对该 PR 是否只覆盖一个 UL 主题、owner 是否符合合同（含死 API 必须改形状或删除）、冻结清单是否迁完并删除旧实现、surface-facing API 是否为 §2.1 形状、lookalike 是否分类正确、是否出现迁移命名或新 utils 头。合同未批准却改表达层实现，直接拒绝。

### OVR-009: 中央扩展清单冻结加宽

- Base Rule: `AGENTS.md` Non-Negotiable Rules 第 1、4、5、6、10 条；Base 第 5 章 架构与设计约束
- Override: 下列中央清单在收敛期内**禁止加宽**：`resource::ManifestDependencyUsage`、`resource::MaterialModelId` / `MaterialTextureSlot`、`editor_framework::DocumentType`、`editor_framework::InputContext`、`shader::PipelineLayoutGroupRole`、`Settings` 顶层字段、`editor::EditorPaneKind`、`editor::EditorWorkspaceKind`。同时禁止向 `application::EngineContext` 添加 feature-level 指针（physics / animation / audio / navigation / ocean / terrain / vfx / network 等系统），它只允许暴露 foundation-level execution context。已有的 `camera::CameraSystem*` 与 `scene::ComputeWorldTransforms*` 是祖父条款，允许保留，不得当作继续添加系统指针的样板。需要新增条目时，该需求本身即为"触发点到达"的证据：必须停止加项，改为提交独立 batch 把该清单换成 stable-ID 注册表（照 `render_runtime::RenderRuntimePipelineRegistry` 形状），并在该 batch 内指出当期真实消费者。pane 换 identity 还必须带 Draw/Availability provider，并单独批准布局 schema 与 Dock 冻结例外；禁止只把封闭 enum 换成字符串。禁止引入 `services.Get<T>()` 式全局 ServiceLocator 作为替代。禁止为唯一的 loopback transport 单独抽取 `ITransport`；该抽象并进第一条真实 socket / session batch。
- Asset manifest 种类已按XB解冻：`AssetKindId`保留原9个JSON稳定键，`AssetKindRegistry`持有显示名、扩展名、资源类型和子资产身份前缀。资源/feature注册描述符，组合完成后Freeze；未知ID报错，不增加enum、名称switch或ServiceLocator。ReflectionProbe是本次触发消费者，第5片负责其发布。`ManifestDependencyUsage`仍冻结；DRFL的源Scene/依赖AssetId是烘焙provenance，不新增材质采样usage。当前合同见资源与资产数据库架构文档。
- Scope: `engine/resource/**`、`engine/ui/editor_framework/**`、`engine/rendering/shader_system/**`、`engine/application/engine_context.h`、`engine/networking/**`、`engine/replication/**`、`editor-app/**` 中引用上述类型的改动，以及对应架构文档
- Reason: 这些清单每加一项都要改中心表，是"加一个能力必须回头改引擎中间层"的病根。但它们当前多数只有一个实现（一个 importer、一个 shading model、一个 renderer、一个真实 document type、一套 built-in pane、一个 loopback transport），此时建注册表只会得到一张只有一个注册者的表，焊点从 enum 搬到注册函数、一寸未动。正确做法是冻结加宽、把成本留到第二个实现出现时一次付清；扩展点的正确形状只能由第二个实现验证。
- Risk: 需要新条目的功能批次会被迫先做注册表改造，短期吞吐下降；这是有意取舍，避免继续加深中央耦合。
- Verification: Review 时检查 diff 是否向上述任一 enum / struct / `EngineContext` 添加成员，或新增无第二个实现者的 pane/`ITransport` 注册表。出现加项时拒绝合入，并要求改为注册表 batch。其余冻结项仍按本条执行；Asset manifest的历史触发点与XB处理已同步到归档convergence plan §4。

### OVR-010: runtime 渲染路径禁止动态加载

- Base Rule: `AGENTS.md` Non-Negotiable Rules 第 4、5 条；Base 第 5 章；OVR-002
- Override: 动态加载（DLL / so host、稳定 C ABI、第三方热重载、untrusted sandbox）永久只允许工具链 / 离线 cook。禁止进入 runtime 渲染路径、`gpu_runtime` / `render_residency` / FrameGraph / RHI 产品帧、以及依赖 `Result<T>` / `std::unique_ptr` / generation-checked handle 的 runtime owner。RF-17 即使将来开工，第一批也必须是树内静态链接；不得把动态加载写成该 spec 的实现目标。
- Scope: `engine/rendering/**`、`engine/application/**`、`runtime-app/**`、`editor-app/**`、未来任何 `engine/plugin/**`，以及对应计划和架构文档
- Reason: `Result<T>`、`std::unique_ptr` owner、`std::string` 不能安全跨 DLL 边界。跨边界只能退化成错误码 + opaque handle，而当前最值钱的 GPU owner / transactional physicalization 会是第一批被拆掉的东西。收益只是省一次重启。
- Risk: 第三方 runtime 渲染扩展必须静态链进树内或走 cook；这是有意取舍。
- Verification: Review 出现 `LoadLibrary`、`dlopen`、plugin ABI、hot-reload host、C API sandbox 时，确认其不在 runtime 渲染路径。工具链 / cook 例外必须在 PR 中显式声明。事实依据见 `extension-boundary-convergence-plan.md` §2 / §7.5。

### OVR-011: Windows 本地只走一条构建树

- Base Rule: `AGENTS.md` Build & Test Commands；Base 第 7 章 变更策略
- Override: Windows 日常开发、编辑器 configure/build/test、产品启动、默认 CTest 只允许 `debug-msvc-vcpkg-ninja` → `build/debug-msvc-ninja`，测试 preset 为 `debug-msvc-ninja-no-benchmark`。VS Code / CLion / Visual Studio / agent / 终端必须使用同一组 preset，不得因 IDE 默认值另开 `build/debug`。`debug-msvc-vcpkg-ninja-gpu` 只用于 GPU gate，用完删除除非下一任务仍需要。`debug-clangcl-vcpkg` 只在 MSVC+Ninja 失败时作为编译器回退。Linux/WSL 树只用于移植门禁。禁止使用不存在的 `debug-vcpkg`、裸 `debug` preset、NMake、或临时 `-B build/<new-name>` 作为本地 Windows 工作树。共享依赖只放 `build/debug/vcpkg_installed`；禁止在仓库根再装一份 `vcpkg_installed/`。一次性 verification / parent-profile / 旧 generator 树在任务结束后删除。
- `cmake/vcpkg-triplets/` 保留 `x64-windows` / `x64-linux` 名称和共享依赖路径；只对 DirectXTex 的 Debug 编译启用优化，Windows 保持 `/MDd` 和 `_ITERATOR_DEBUG_LEVEL=2`，移除与 `/O2` 冲突的 `/RTC1`。不得改 Duct 自身或其他端口的编译选项，也不得混用 Release 库。安装与 ABI 重建说明见 [Windows 开发说明](local-windows-setup.md#directxtex-in-debug-builds)。
- Scope: `.vscode/**`、`CMakePresets.json`、`cmake/vcpkg-triplets/**`、本地 `build/**`、agent 构建命令、`docs/engineering/local-windows-setup.md`、README 运行路径
- Reason: 每个 preset 写独立 `binaryDir`。IDE 曾默认不存在的 `debug-vcpkg`，CMake Tools 落到 `build/debug`，与正规 Ninja 树并存，全量越跑越占空间。
- Risk: GPU / clang-cl / WSL 验证需要重配对应树；这是有意取舍，避免三套 Debug 产物常驻。
- Verification: 打开仓库后 CMake Tools 默认 preset 必须是 `debug-msvc-vcpkg-ninja`；日常 exe 来自 `build/debug-msvc-ninja/`；`git grep debug-vcpkg` 在活跃工程文件中不得再作为 Windows 默认。
