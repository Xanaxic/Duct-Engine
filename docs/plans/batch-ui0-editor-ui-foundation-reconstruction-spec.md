# Batch UI0 — 编辑器 UI 地基重建可执行规格

Status: in progress; DGUI Canvas facade, preview extraction, Workbench/PM product closure, and visual
verification gates remain open (2026-07-11)

Date: 2026-07-11

Baseline branch: `codex/project-manager-chrome-visual-pass`

Baseline commit: `38fddeea139be2152ae9165e89b6b355340f31f7`

Scope: 全编辑器 DGUI 单一绘制边界、preview-derived 主题、旧 UI 原型清理；不执行正式 Project Manager 产品迁移

Historical note: 原 PM2 计划于 2026-07-14 归档，后继 PM3 Project Manager UI cutover 已于
2026-07-15 完成并归档；当前实现与架构文档是产品事实来源。

CV-6 activation note（2026-07-26）：本规格或其后继 Editor 重写计划若进入**可编辑
Hierarchy / Delete**，必须先满足
`docs/plans/batch-cv-6-delete-subtree-snapshot-spec.md` 的激活门，并把 ECS 通用组件快照、
Scene 事务恢复、`DeleteEntityCommand` 与默认产品 Delete consumer 作为同一 merge group
交付。本规格中“Hierarchy 可用”或 R9 draw/select 清理不构成独立实施 CV-6 的授权。

## 1. 执行结论

本批次不对现有 UI 架构做增量修补，而是按以下最终方向重建：

1. `duct_imgui_backend` 只负责 Dear ImGui 的底层宿主职责：context、platform input、font/texture 注册、draw-data 生成和 RHI 提交。
2. `duct_dgui` 是编辑器 UI 栈中唯一允许调用 Dear ImGui / ImGuizmo 的控件与绘制边界。
3. `editor_widgets`、`editor_surfaces`、`editor_framework`、`editor_panels`、`editor_tools` 和 `editor-app` 一律只消费 Duct-owned DGUI contract，不得 include、链接或调用 Dear ImGui。
4. 旧 `imgui_theme`、旧 DGUI visual-budget/effect/gallery 体系、旧 UI Lab、旧控件样式和旧编辑器视觉表现都不承担兼容责任；无最终价值的部分直接删除。
5. 新全局主题从已经批准的 `--pm-visual-preview` 可见结果反向提炼。旧主题值只有在它们确实出现在已批准 preview 像素中时，才作为 preview 基线重新登记；不能因为旧代码使用过就自动继承。
6. fake preview 保留为唯一视觉 oracle，并改为通过新 DGUI 绘制；它仍使用 fake state，不接产品 IO。正式 Project Manager 的真实数据、控制器和工作流迁移属于本批次之后的独立批次。
7. 现有 Workbench / Project Manager 的业务能力可以保留，旧视觉实现、旧布局细节和旧 widget API 不保留。重接时以功能闭合和新架构边界为准，不做旧界面像素兼容。
8. 细步骤可以拆细，但提交必须按完整范围切分，禁止一个控件一次提交。

## 2. 执行授权与优先级

本规格的事实与决策优先级如下：

1. 用户在本线程确认的架构方向。
2. `AGENTS.md`、`docs/architecture/CODEBASE_REALITY.md` 和工程规范。
3. 本规格。
4. 当前实现，仅用于确认真实入口和待删除范围，不作为新设计的兼容约束。
5. 旧 UI 计划、旧 DGUI 文档和旧 Lab 行为，不得反向约束本批次。

原 PM2 计划已废弃归档（2026-07-14）；后继 PM3 Project Manager UI cutover 已完成并归档
（2026-07-15）。后续 workflow 接线以当前代码、`CODEBASE_REALITY.md` 和相关模块架构文档为准。

## 3. 目标

### 3.1 架构目标

- 建立可由 checker 自动证明的“DGUI 以上零 Dear ImGui”边界。
- 明确 backend、theme、runtime、DGUI、widget、surface、framework、app 的单一职责和依赖方向。
- 让 DGUI 持有 immediate-mode 的技术智慧：frame/scope 生命周期、稳定 ID、布局、命中、focus、disabled、clip、scroll、popup/modal、menu、table/tree、dock、image、text、canvas 和输入捕获。
- 让 Widget 持有编辑器语义组件的组合智慧：组件内部布局、视觉状态映射、响应式规则和交互 intent，不持有业务 IO。
- 让 Surface 持有页面组合智慧：view model 校验、组件编排和 action 聚合，不持有 controller、filesystem、platform dialog 或 application lifetime。
- 让 App 持有产品智慧：项目状态、文档状态、controller、IO、native dialog、window command 和 intent 执行。

### 3.2 清理目标

- 删除 `labs/ui/dgui_lab/` 和 `labs/ui/tool_shell_reference/`，不迁移任何 gallery、quality matrix、theme editor、tool-shell reference 或 lab runtime host。
- 删除编入 `duct_editor` 的 `--dev-empty-workspace` / `EditorBootstrapMode::DevEmptyWorkspace` 临时产品入口及其专属测试、文档承诺。
- 删除旧 `duct_imgui_theme` target、`duct::imgui_theme` namespace 和 ImGui-bound runtime token。
- 删除与已批准 preview 无关的旧 DGUI effects、visual tiers、visual budgets、frame-stat gallery contracts 及 noise/shadow atlas 资产链。
- 删除空壳 `duct_editor_ui` target；将有价值的 property-field 语义归入明确 owner，不保留一层空泛 UI 包装。
- 删除旧 widget/surface 的视觉测试夹具；纯 model、intent、responsive、identity 和业务状态测试按新 contract 重写或保留。

### 3.3 质量目标

- 所有 fallible UI lifecycle、资源解析、frame ordering 和 model validation 使用 `Result<T>`，不得用 `bool`、空指针或日志代替错误。
- 不得保留 silent fallback、default ImGui font fallback、旧主题 fallback、magic color fallback 或 native API escape hatch。
- 新 public headers 不出现 `ImGui*`、`ImDraw*`、`ImTextureID`、`ImGuizmo*` 或 `imgui.h`。
- fake preview 在新 DGUI 上保持批准后的视觉结果，不接受“架构正确但视觉明显退化”。
- normal Project Manager 和 Workbench 保持业务入口闭合，不得把 fake data 接到正式入口，也不得用空白窗口掩盖缺失 UI。

## 4. 非目标

- 本批次不把 fake preview 的 fake project/template/settings state 接到正式 controller。
- 本批次不执行项目创建、导入、扫描、重命名、删除、模板保存等 PM2 产品工作流迁移。
- 本批次不保留旧 Workbench、旧 Project Manager、旧 DGUI Lab 的视觉一致性。
- 本批次不创建 runtime-game UI 系统；范围仅限 editor UI 栈。
- 本批次不新增 UI designer、theme editor、gallery executable 或替代 UI Lab。
- 本批次不引入另一个 Dear ImGui backend、SDL/Vulkan official ImGui backend 或第二套绘制 API。
- 本批次不为旧 namespace、旧 target、旧 widget 名称提供 deprecated alias、compatibility shim 或双写路径。
- 本批次不重写与 UI 无关的 scene、render pipeline、asset、serialization 或 document 业务基础。
- 本批次不 review 或修改当前未提交的 PM2 文档。

## 5. 当前仓库事实

以下事实来自 baseline `38fddeea` 的源码、CMake、测试和架构文档：

| 现状 | 证据 | 问题 |
|---|---|---|
| ImGui 被定义为 editor-ui 的 public substrate | `docs/architecture/04-editor/imgui-backend.md`；`tools/check_include_boundaries.py` | 与“整个编辑器不得直接调用 ImGui”的最终约束相反 |
| backend PUBLIC 链接 `imgui::imgui` | `engine/ui/imgui_backend/CMakeLists.txt` | native headers 可经传递依赖泄漏到全栈 |
| theme public runtime token 持有 `ImFont*`，并直接写 `ImGuiStyle` | `engine/ui/imgui_theme/imgui_theme.h/.cpp` | theme 不是 backend-neutral 设计 token 层 |
| ui-runtime 内置 resolver 直接读取 ImGui context | `engine/ui/ui_runtime/builtin_imgui_font_resolver.*` | runtime 越过 DGUI/native 边界 |
| DGUI 当前只有少量 draw/layout/widget API | `engine/ui/dgui/` | 无 root/window/region/modal/menu/table/tree/dock/property/image/完整 ID 与 scope contract |
| widget、surface、framework、panel、app 和 UI Lab 均直接调用 ImGui | baseline 扫描在 backend/DGUI 之外命中 51 个文件 | DGUI 不是实际唯一入口 |
| `duct_editor_widgets` 编译 ImGuizmo 并直接依赖 ImGui | `engine/ui/editor_widgets/CMakeLists.txt` | 第三方 native UI 互操作位于错误层 |
| framework public contract 暴露 ImGui dock/texture 语义 | `editor_layout_manager.h`、`editor_texture_id.h`、`viewport_panel.h` | 上层 API 被 native backend 细节污染 |
| `duct_editor_ui` 基本为空壳，仅承载 property renderer | `engine/ui/editor_ui/` | 模块边界没有独立职责 |
| 两个旧 UI Lab 仍参与 opt-in labs 构建 | `labs/ui/dgui_lab/`、`labs/ui/tool_shell_reference/` | 旧风格和旧 DGUI contract 持续制造兼容压力 |
| `--dev-empty-workspace` 编进 `duct_editor` | `editor-app/main.cpp`、`editor_bootstrap.*` | 临时空工作区试跑模式混入产品 executable |
| fake preview 使用 app-local ImGui/DrawList 和局部色值 | `project_manager_visual_preview.cpp` | 视觉已批准，但实现不能成为最终架构先例 |
| 当前 UI checker 主要保护 PM surface seam | `tools/check_ui_architecture_boundaries.py` | 没有证明“DGUI 以上零 ImGui” |

### 5.1 当前 native 触点分布

baseline 在排除 `engine/ui/imgui_backend/**`、`engine/ui/dgui/**` 和 third-party `extern/**` 后，共有 51 个源/头文件包含 native ImGui 类型、调用或 include：

| 区域 | 文件数 |
|---|---:|
| `editor-app` | 6 |
| `engine/ui/editor_framework` | 9 |
| `engine/ui/editor_panels` | 3 |
| `engine/ui/editor_surfaces` | 1 |
| `engine/ui/editor_ui` | 1 |
| `engine/ui/editor_widgets` | 16 |
| `engine/ui/imgui_theme` | 2 |
| `engine/ui/ui_runtime` | 1 |
| `labs/ui` | 12 |

这个数字是迁移清单基线，不是最终架构允许名单。UI0 完成时，除 backend/DGUI 私有实现和它们的 native 边界测试外，结果必须为零。

## 6. 删除与保留决策

### 6.1 直接删除，不迁移

| 范围 | 决策 |
|---|---|
| `labs/ui/dgui_lab/**` | 整目录删除 |
| `labs/ui/tool_shell_reference/**` | 整目录删除 |
| `labs/ui/CMakeLists.txt`、`labs/ui/README.md` | 删除；`labs/CMakeLists.txt` 移除 UI 子目录 |
| `--dev-empty-workspace` parse/bootstrap mode | 删除 |
| dev-empty 专属 bootstrap tests/docs/manual gates | 删除或改写为正式 project/manager contract |
| `engine/ui/imgui_theme/**` | 由 `engine/ui/ui_theme/**` 完整替换后删除 |
| `dgui_effects.*`、`dgui_visual_budget.*`、旧 gallery budget 常量 | 删除，不做兼容映射 |
| 仅为旧 DGUI effect gallery 服务的 noise/shadow atlas 和 catalog | 删除 |
| 旧 UI Lab / old widget pixel-layout tests | 删除，不搬到新测试中 |
| 空壳 `engine/ui/editor_ui/editor_ui.*` 和 target | 删除 |

`DUCT_BUILD_LABS` 选项仍保留，因为 `rendering_lab` 和 `native_chrome_lab` 不在本批次删除范围内。

### 6.2 保留业务语义，重写 UI 实现

- Project Manager controller、surface model、stable identity、responsive resolver 和 action intent 逻辑。
- Workbench 的 document、command、selection、settings、layout persistence policy、input binding、viewport navigation 和 dirty-close 业务语义。
- Editor panel registry、menu registry、command registry 和 concrete panel 业务数据访问。
- icon manifest / atlas 生成链；只迁移 namespace、generated path 和 Duct-owned handle contract。
- backend 的 RHI renderer、platform input、texture registry、asset-backed font loading；只收紧 public facade。
- fake preview 的 approved state matrix、pure layout resolver、visible copy、icon mapping 和视觉结果。
- ImGuizmo 本身及 gizmo transaction semantics；native interop owner 改为 DGUI。

### 6.3 只保留为临时 oracle

`--pm-visual-preview` 在 UI0 中继续存在，仅用于：

- 冻结并复验批准后的视觉结果；
- 证明新 DGUI canvas/control/scope 能复现真实目标；
- 为后续 PM 产品迁移提供单一 oracle。

它不得成为默认启动模式，不得接真实 IO，不得在 UI0 中替代正式 Project Manager。正式 PM 迁移完成后，再由后续规格决定删除该 flag 和 fake state。

## 7. 最终依赖架构

下图中 `A -> B` 表示 `A` 依赖 `B`：

```text
duct_imgui_backend  -> duct_ui_theme + core + platform + RHI + private Dear ImGui
duct_ui_runtime     -> duct_ui_theme + core
duct_dgui           -> duct_ui_runtime + duct_ui_theme + core
                    -> duct_imgui_backend（仅窄 PRIVATE native bridge）
                    -> private Dear ImGui / ImGuizmo

duct_editor_widgets -> duct_dgui + duct_ui_theme + core
duct_editor_surfaces-> duct_editor_widgets + duct_dgui + core
duct_editor_framework/tools/panels
                    -> duct_editor_widgets + duct_dgui + 现有 editor domain 基础
duct_editor_app     -> surfaces + framework + tools + panels + backend/runtime/DGUI
```

依赖只能按该方向向下。`duct_dgui` 对 `duct_imgui_backend` 的依赖必须是 native bridge 所需的窄 PRIVATE 依赖，public contract 只看 Duct-owned token/handle。`duct_ui_runtime` 不拥有 native context；`duct_imgui_backend` 不拥有组件/页面语义；`duct_dgui` 不拥有项目、文档或 app workflow。

### 7.1 模块职责

| 模块 | 必须负责 | 禁止负责 |
|---|---|---|
| `duct_ui_theme` | sRGB authoring token、semantic roles、font specs、icon roles、DPI-independent metrics | ImGui context、`ImFont*`、style 写入、GPU texture、组件状态 |
| `duct_imgui_backend` | context、event translation、font/texture native registry、frame begin/end、draw-data RHI submit、input capture | 控件、页面布局、theme semantic mapping、业务 workflow |
| `duct_ui_runtime` | resolved theme snapshot、opaque font handles、icon atlas views、UI texture policy | Dear ImGui 调用、native pointer、window/frame loop、业务状态 |
| `duct_dgui` | frame/scope/ID/layout/draw/control/dock/image/focus/input/native adapter | editor-specific 文案、project/document IO、controller、persistent product model |
| `duct_editor_widgets` | 通用编辑器组件、组件内部响应式布局、视觉状态、interaction result | raw drawing backend、业务 IO、页面级状态机 |
| `duct_editor_surfaces` | screen composition、view-model validation、intent aggregation | controller、filesystem、native dialog、application quit |
| `duct_editor_framework` | editor registry、layout persistence policy、command/input/document/session orchestration | native dock API、raw texture ID、直接绘制 primitive |
| `duct_editor_panels/tools` | concrete editor panel/tool behavior | raw Dear ImGui / ImGuizmo |
| `duct_editor_app` | backend/frame lifecycle、product state、IO、dialogs、window commands、intent execution | `ImGui::`、`ImDrawList`、native UI ID、局部 hardcoded theme |

### 7.2 “智慧”放置规则

#### DGUI 的智慧

- 稳定 ID 与 label 分离；控件身份不得由可见文本、row index、path hash 或 native ID 隐式决定。
- frame、window、child/region、clip、disabled、ID、menu、popup/modal、table/tree 和 dock scope 保持严格配对。
- hover/pressed/active/focus/edited/deactivated-after-edit 等 immediate-mode 交互归一化成 Duct-owned result。
- DPI、pixel snapping、text measure、font role、scroll、cursor、input capture 和 texture handle 解析集中处理。
- custom canvas 提供 Duct-owned rect/line/text/icon/image/clip/hit-target API；上层不得借出 draw list。
- native stack 不平衡、错误 frame serial、stale texture/font handle 和错误 scope 顺序必须显式失败。

#### Widget 的智慧

- 把 DGUI primitive 组合成 button、icon button、text field、select、toggle、search、badge、toolbar、panel header、card/row、empty state、feedback、modal shell、property field、viewport chrome 等语义组件。
- 组件自行处理 spacing、icon/text alignment、disabled/selected/danger 状态和允许的 responsive variants。
- 输入是 caller-owned desc/state，输出是 typed intent/result；不得直接执行文件操作或修改 controller。
- 不得复制 DGUI 的 frame、scope、ID、font、texture 或 native interaction 机制。

#### Surface 的智慧

- 校验一帧 view model 的 identity 和互斥状态。
- 决定页面区块、列表/详情/工具栏/弹窗的组合。
- 汇总 typed action intents，并在发现 invalid model 时整帧失败；不得先部分追加 action 再报错。

#### App 的智慧

- 把 controller/domain model 适配成 surface view model。
- 执行 action intent、管理 async native dialogs、filesystem、window commands 和 application lifetime。
- 负责错误展示所需的 product state，但错误 UI 仍通过 surface/widget/DGUI 绘制。

## 8. 核心 public contract

以下名称允许执行者按项目命名习惯微调，但职责、所有权和边界不得改变。

### 8.1 Theme contract

目标路径和 target：

- `engine/ui/ui_theme/`
- `duct_ui_theme`
- `namespace duct::ui_theme`

至少提供：

- `UiThemeId`
- `UiColorRole` / `UiMetricRole` / `UiFontRole` / generated `EditorIconRole`
- `UiThemeSourceTokens`：纯数据、可序列化、DPI-independent
- `UiThemeRuntimeTokens`：linear colors、scaled metrics、opaque `UiFontHandle`；不得含 native pointer
- `IUiFontResolver`：返回 Duct-owned `UiFontHandle` 和 resolved size，失败返回 `Result Err`
- `MakeThemeSource()`、`ResolveThemeTokens()`、`TryColor()`、`TryMetric()`、`TryFont()`
- sRGB8 ↔ linear conversion helpers；authoring 到 runtime 只转换一次

删除：

- `ApplyThemeToImGuiStyle()` public API
- `EditorFontBinding::font`
- `ImFont` / `ImGuiContext` forward declarations
- `duct::imgui_theme` namespace 和 `duct_imgui_theme` target

### 8.2 Backend contract

`ImGuiBackend` 可保留实现名称，但 public facade 必须只暴露 Duct-owned 类型：

- `UiBackendFrameToken` / `UiBackendFinalizedFrameToken`
- `UiInputCaptureState`
- `UiTextureHandle`
- `UiFontHandle`
- icon/texture descriptor 和 frame serial

硬约束：

- `imgui::imgui` 必须是 PRIVATE link。
- public facade 不 include 当前拆分的 native internal headers。
- `ImGuiContextOwner`、font native registry、renderer draw data 和 native texture conversion 只在 backend internal headers 中可见。
- 提供只允许 DGUI 私有 `.cpp` include 的 internal bridge；checker 禁止其他路径 include。
- `BeginFrame()` 返回 active frame token；`EndFrame()` 只接受同一 active token并返回 finalized frame token；`Render()` 只接受 finalized token。类型状态本身必须阻止把 active token 当作可提交 draw data。
- input capture 通过 `UiInputCaptureState` 返回，不让 app 读取 `ImGuiIO`。
- backend 不应用 theme，不绘制 widget，不暴露 `GetFontResolver()` 的 native binding。

### 8.3 DGUI frame contract

真实每帧顺序固定为：

```text
Backend Ready
  -> ImGuiBackend::BeginFrame() -> UiBackendFrameToken
  -> DguiRuntime::BeginFrame(token, UiRuntimeSnapshot) -> DguiFrame
  -> root/window/surface/widget/panel drawing
  -> DguiFrame::End() validates all scopes closed
  -> ImGuiBackend::EndFrame(activeToken) -> finalizedToken
  -> ImGuiBackend::Render(commandList, frameSlot, finalizedToken)
  -> Backend Ready
```

早退和错误处理：

- app 必须显式结束或 abort DGUI/backend frame。
- 不得在析构函数里 warning 后吞掉 `EndFrame()` 错误。
- abort 必须恢复内部状态且不得提交部分 draw data。
- frame token/serial 不匹配、重复 begin/end/render、scope 泄漏均返回明确错误；debug build 可额外 assert/fatal。

### 8.4 DGUI API 覆盖

本批次必须覆盖当前真实编辑器和 fake preview 所需能力，而不是只做几个按钮：

1. Geometry/value：`DguiVec2`、`DguiRect`、`DguiColor`、`DguiId`；image 直接消费统一的 Duct-owned `UiTextureHandle`，不得再包一层只改名字的 handle。
2. Frame/root：root canvas、window、child/region、content rect、available size。
3. Stack scopes：ID、clip、disabled、style role、font、group。
4. Layout：row/column、same-line 等价 contract、spacing、separator、absolute rect、pixel snap、scroll region、virtual list。
5. Text：measure、plain/wrapped/clipped/aligned text、semantic font/text roles。
6. Interaction：hit target、button、double click、hover、active、focus、keyboard activation、drag state。
7. Inputs：text、multiline text、integer/float/vector、checkbox/toggle、select/combo、slider。
8. Containers：popup/modal、menu/menu bar、table、tree/collapsing region、tabs、tooltip。
9. Images/canvas：image、icon、filled/stroked rect、line、polyline、gradient only if approved preview requires it。
10. Docking：dockspace handle、layout apply/load/save/reset 的 Duct-owned service。
11. Viewport：opaque UI texture image、viewport rect result、overlay canvas。
12. Gizmo：Duct matrix/rect/operation/result；ImGuizmo 仅在 DGUI 私有实现中出现。
13. Diagnostics：frame contract errors、missing theme/font/icon/texture、scope imbalance；不恢复旧 gallery/quality-tier 系统。

每个 control 都必须接收显式 `DguiId` 或位于显式 ID scope 中；visible label 不能兼任唯一身份。

### 8.5 Dock layout ownership

最终拆分：

- `EditorLayoutManager`：决定 user-project / project-recommended / global / built-in 的优先级，负责 filesystem 读写和 atomic replace。
- `DguiDockLayoutService`：接收/输出 opaque layout blob，执行 native dockspace build/load/save/reset。
- panel registry：提供 stable panel identity 和 default placement，不提供 `ImGuiID`。

禁止在 framework/app 中出现 `DockBuilder*`、`LoadIniSettingsFromMemory`、`SaveIniSettingsToMemory` 或 native dock ID。

### 8.6 Texture 与 font ownership

- RHI texture/sampler 生命周期仍归 render path/backend owner。
- backend 注册后返回 generational `UiTextureHandle`；DGUI `Image()` 消费 handle。
- 删除 `EditorTextureId::Raw()` 和 `viewportTextureRaw`。
- font file/atlas 生命周期归 backend；theme/runtime 只持 opaque handle；DGUI internal bridge 做最终 native resolution。
- stale handle、generation mismatch、missing atlas 或 invalid dimensions 返回 `Err`，不得显示空白占位后继续。

## 9. Preview-derived 新主题

### 9.1 唯一视觉来源

新主题来源固定为 baseline 上已批准的：

```powershell
duct_editor --pm-visual-preview
```

在改动任何 theme/DGUI/preview drawing code 前，先创建 reference ledger，记录：

- baseline commit、build preset、GPU/RHI backend、DPI、窗口 restored/maximized 尺寸；
- Projects、Templates、Settings、New Project、Save as Template、confirmation modal 等批准状态截图；
- source literal、theme-resolved role 和最终可见 sRGB 值；
- typography、radius、border、spacing、scrollbar、modal dim、chrome height 等可见规则；
- 哪些值是 global theme token，哪些是 component metric，哪些只属于 PM page layout。

reference 目标位置：

- `docs/reference/editor-ui/project-manager-preview-baseline.md`
- `docs/reference/editor-ui/project-manager-preview/` 下的批准截图

如果执行环境无法可靠捕获 baseline，必须先停下并让用户提供/确认截图，不得凭记忆重建颜色。

### 9.2 已确认的核心 palette 基线

下面是源码中已确认且在 preview 中直接可见的 sRGB8 值；最终 ledger 仍需以实际批准画面核对：

| 语义 | sRGB |
|---|---|
| shared chrome black | `#131312` |
| canvas | `#161616` |
| panel/navigation | `#1B1B1B` |
| toolbar/footer | `#181818` |
| card/raised surface | `#1F1F1F` |
| card hover | `#252525` |
| control | `#262626` |
| control hover | `#2E2E2E` |
| inset/search/status | `#141414` |
| template/metadata preview | `#191919` |
| thumbnail | `#272727` |
| border | `#333333` |
| border strong | `#424242` |

preview 当前还从旧 theme 读取 text、accent 和 error roles。这些颜色要通过 baseline screenshot/source ledger 重新登记为 preview-derived 值；不能以“旧 theme 兼容”为理由保留旧 theme 结构。

### 9.3 Token 设计规则

- global theme role 使用通用语义命名，不得出现 `ProjectManager*` role。
- PM 的 136 px row、detail column、modal width 等页面几何不得塞进 global theme。
- component 通用 metrics 可进入 widget token/desc；页面结构留在 surface/layout resolver。
- old Workbench look 不作为 token 输入。
- 不支持运行时 fallback 到旧 palette。
- font family/style 缺失必须报错，不回退 ImGui default font。

## 10. 真实产品入口

### 10.1 Project Manager

```text
editor-app/main.cpp
  -> ResolveEditorBootstrap(ProjectManager)
  -> RunProjectManager
  -> ProjectManagerRenderPath owns backend/RHI frame lifecycle
  -> DguiRuntime frame
  -> ProjectManagerSurface receives real view model
  -> widgets/DGUI emit action intents
  -> ProjectManagerRenderPath/controller executes intents and platform IO
```

`--pm-visual-preview` 只在 surface draw 位置选择 fake oracle composition；backend/frame lifecycle 不分叉第二套实现。

### 10.2 Workbench

```text
validated project
  -> EditorRenderPath owns backend/RHI frame lifecycle
  -> DguiRuntime frame
  -> EditorWorkbench owns services and product state
  -> EditorShell / panels / tools consume DguiFrame
  -> typed UI intents
  -> Workbench controllers/commands/documents execute behavior
```

### 10.3 Input

```text
platform::Event
  -> ImGuiBackend::ProcessEvent
  -> UiInputCaptureState
  -> EditorInputSystem routing
  -> DGUI/widget interaction
```

app/framework 不得读取 `ImGuiIO`，不得用 native key/capture flags 做第二套判断。

### 10.4 DPI rebuild

```text
finish/abort active UI frame
  -> save dock blob through DGUI service
  -> reset DGUI runtime
  -> rebuild backend font/texture resources
  -> resolve ui-runtime theme handles at new DPI
  -> initialize DGUI
  -> restore dock blob
```

任何一步失败都返回产品可观测错误；不得继续使用 stale font/texture/dock handle。

## 11. 实施批次

以下每个批次内部可以继续拆成细步骤，但期望按范围提交。若相邻批次之间无法保持默认 build 绿色，禁止添加兼容 shim；应把相邻批次保持在同一工作区，完成后合并成一个绿色提交。

### UI0-A — 冻结 oracle，删除旧原型入口

#### 目标

先保护唯一有价值的视觉结果，再清除不会迁移的 UI Lab 和临时产品入口。

#### 文件范围

Create:

- `docs/reference/editor-ui/project-manager-preview-baseline.md`
- approved preview screenshots under `docs/reference/editor-ui/project-manager-preview/`

Delete:

- `labs/ui/dgui_lab/**`
- `labs/ui/tool_shell_reference/**`
- `labs/ui/CMakeLists.txt`
- `labs/ui/README.md`

Modify:

- `labs/CMakeLists.txt`
- `labs/README.md`
- `editor-app/main.cpp`
- `editor-app/app/bootstrap/editor_bootstrap.h`
- `editor-app/app/bootstrap/editor_bootstrap.cpp`
- `tests/unit/editor_app/test_editor_bootstrap.cpp`
- `tools/build_test/tests/test_cmake_runtime_policy.py`
- direct docs that claim `--dev-empty-workspace` or the deleted UI labs are current

#### 细步骤

1. 从 untouched baseline 构建并运行 fake preview，记录 reference metadata 和状态截图。
2. 从 preview source 和 runtime roles 生成 palette/metric ledger；标注 global/component/page ownership。
3. 删除两个 UI lab 目录和 CMake/README 接入。
4. 保留其他 labs 和 `DUCT_BUILD_LABS`。
5. 删除 CLI `--dev-empty-workspace`、desc field、bootstrap enum/state branch 和 mode-specific error copy。
6. 删除仅验证该模式存在的测试；保留 document controller 的 unsaved/SaveAsRequired 纯业务覆盖。
7. 清理 checker/build-policy 中只为旧 UI Lab 文件名服务的规则。
8. 确认 `--pm-visual-preview` 和正常 Project Manager 入口仍存在。

#### 验收

- baseline reference 可独立复验。
- repo 不再存在 `labs/ui/` 和 `DevEmptyWorkspace` symbol。
- `DUCT_BUILD_LABS=ON` 仍能配置剩余 labs。
- fake preview 未被删除或改色。

#### 期望提交

`chore(ui): remove obsolete editor UI prototypes`

### UI0-B — 建立纯 Duct theme contract

#### 目标

建立不依赖 ImGui 的最终主题模型，并把 approved preview 的可见语言设为全局基准。

#### 文件范围

Create:

- `engine/ui/ui_theme/CMakeLists.txt`
- `engine/ui/ui_theme/ui_theme.h/.cpp`
- `engine/ui/ui_theme/ui_theme_tokens.h`
- `engine/ui/ui_theme/generated/editor_icon_roles.generated.h`
- `tests/unit/ui_theme/CMakeLists.txt`
- `tests/unit/ui_theme/test_ui_theme.cpp`

Modify:

- `engine/ui/CMakeLists.txt`
- `tests/unit/CMakeLists.txt`
- `tools/ui_icon_atlas/build_editor_icon_atlas.py`
- `tools/tests/test_ui_icon_atlas.py`
- `resources/source/design/README.md`

#### 细步骤

1. 定义 preview-derived semantic color/metric/font roles。
2. 保留 sRGB authoring、linear runtime 的单次转换规则。
3. 定义 opaque font handle，不引入 native pointer。
4. 迁移 generated icon role namespace/path，保持 manifest 驱动和 generated check。
5. 对表完整性、role 越界、DPI scale、font resolve failure、精确核心 palette 写单测。
6. 不添加旧 namespace alias，不让任何 product consumer 同时依赖两套 theme。
7. 若该批次作为独立提交会导致无意义的长期双 target，允许与 UI0-C 合并提交。

#### 验收

- `duct_ui_theme` 不查找、不 include、不链接 ImGui。
- public headers 不出现 native types。
- palette tests 以 sRGB8 精确值断言 approved baseline 的核心角色。

#### 期望提交

`refactor(ui): establish preview-derived theme contracts`

### UI0-C — 收紧 backend/runtime native 边界

#### 目标

把 ImGui context/font/texture/input/RHI 细节封闭在 backend，并让 runtime 只保存 Duct-owned resolved resources。

#### 主要文件范围

Modify/rewrite:

- `engine/ui/imgui_backend/**`
- `engine/ui/ui_runtime/**`
- `engine/ui/imgui_backend/CMakeLists.txt`
- `engine/ui/ui_runtime/CMakeLists.txt`
- `editor-app/app/render/editor_product_ui_backend.*`
- `editor-app/app/render/editor_ui_runtime_assets.*`
- related backend/runtime unit and GPU integration tests

Delete:

- `engine/ui/ui_runtime/builtin_imgui_font_resolver.*`
- old effect catalog/policy parts that only serve noise/shadow DGUI gallery
- `resources/source/ui/effects/**`
- `resources/engine/ui/effects/**`

#### 细步骤

1. 缩小 `imgui_backend.h` facade，native subcomponent headers 改为 internal/private include。
2. 把 `imgui::imgui` 改为 PRIVATE link；移除 transitive native include exposure。
3. font registry 对外返回 `UiFontHandle`，native `ImFont*` 只可由 DGUI internal bridge 解析。
4. texture registry 对外返回 generational `UiTextureHandle`，删除上层 packed raw contract。
5. `BeginFrame` / `EndFrame` / `Render` 接入 frame token/serial 状态机。
6. capture flags 合并为 Duct-owned `UiInputCaptureState`。
7. ui-runtime 改为 resolved theme/font/icon/texture snapshot owner，不写 `ImGuiStyle`。
8. 删除 builtin default font resolver 和 effect gallery texture catalog。
9. 保留 icon atlas、viewport texture 和 real font asset 的错误校验与生命周期。
10. backend GPU test 可以直接使用 native API，因为它验证的就是 native boundary；其他高层测试不得照搬。

#### 验收

- backend public header closure 不要求 consumer include path 暴露 `imgui.h`。
- ui-runtime source/header 零 native ImGui token。
- no default font fallback。
- stale texture/font handle 和 frame-order errors 有定向测试。

#### 期望提交

`refactor(ui): contain native ImGui backend contracts`

### UI0-D — 从零重建 DGUI foundation

#### 目标

删除旧的“少量 draw helper + gallery effects”实现，建立足以承载真实 editor 和 fake preview 的单一 facade。

#### 文件范围

Rewrite/delete/create under:

- `engine/ui/dgui/**`
- `tests/unit/dgui/**`
- `engine/ui/dgui/CMakeLists.txt`

Move native gizmo integration from:

- `engine/ui/editor_widgets/editor_gizmo.*`
- `engine/ui/editor_widgets/editor_view_gizmo.*`
- `extern/imguizmo/ImGuizmo.cpp` target ownership

#### 细步骤

1. 删除旧 effects、visual-budget、gallery-specific frame stats 和 label-as-ID control contracts。
2. 建立 `DguiRuntime`、`DguiFrame`、frame serial 和 explicit abort。
3. 建立 Duct-owned geometry/color/id/texture/font/value types。
4. 实现 window/region/clip/ID/disabled/group/font scopes，并在 frame end 校验 stack balance。
5. 实现 canvas、text、icon、image、hit target 和 layout primitives。
6. 实现当前真实消费者所需的 input/container/menu/table/tree/tab/modal/dock APIs。
7. 实现 DGUI-owned docking service 和 opaque layout blob。
8. 把 ImGuizmo 编译和 native adapter 移入 DGUI 私有实现，public API 只暴露 Duct matrices/rects/results。
9. 建立 `tests/support/dgui/` 或等价 internal test host；native context fixture 只在 DGUI/backend 测试边界出现。
10. 测试 invalid ordering、scope leak、stale handles、ID stability、focus/edit results、DPI scaling 和 missing resource errors。

#### 验收

- DGUI public header closure 不暴露 native types。
- `duct_dgui` 是除 backend 外唯一 PRIVATE 链接 `imgui::imgui` 的生产 target。
- DGUI API 覆盖第 8.4 节所有当前必需类别。
- 不恢复 UI Lab 或旧 visual tier/effect abstraction。

#### 期望提交

`refactor(ui): rebuild the DGUI interaction foundation`

### UI0-E — 重建 Widget 与 Surface 层

#### 目标

删除旧 widget 绘制实现和 native fixtures，按新 DGUI contract 重建有实际复用价值的编辑器组件与页面组合层。

#### 文件范围

Rewrite/delete/create under:

- `engine/ui/editor_widgets/**`
- `engine/ui/editor_surfaces/**`
- `tests/unit/editor_widgets/**`
- `tests/unit/editor_surfaces/**`

Delete/move:

- `engine/ui/editor_ui/**`
- `tests/unit/editor_ui/**`
- `duct_editor_ui` CMake target

#### 细步骤

1. 先列出 Workbench、normal Project Manager 和 fake preview 的实际组件需求；不按旧文件一对一搬运。
2. 删除没有复用价值的旧 widget API、internal draw-list helper 和 compatibility behavior。
3. 重建 button/input/select/toggle/search/badge/toolbar/panel/card/row/modal/property/viewport 等语义组件。
4. 所有 widget 接 `DguiFrame&`/`DguiContext&`、typed desc/state 和 explicit ID，返回 typed result/intent。
5. 将 property renderer 归入 `editor_widgets` 的 property-field/property-grid 语义，不保留空 `editor_ui` 层。
6. Project Manager surface 保留 pure model/identity/action contract，重写 draw composition；不得接 controller/IO。
7. fake-preview-specific page geometry 仍在 preview layout/surface 层，不塞进 generic widget/theme。
8. widget/surface tests 通过 DGUI test host 或 pure state seams，不直接 include/link ImGui。
9. 删除旧 pixel/layout assertions；保留 stable ID、invalid model、intent、responsive 和 error propagation 测试。

#### 验收

- `duct_editor_widgets` / `duct_editor_surfaces` 不查找、不 include、不链接 ImGui。
- public APIs 不出现 `UiDrawContext`、raw texture/font/native ID。
- surface 不执行 IO，不拥有 controller，不部分提交 invalid action list。

#### 期望提交

`refactor(editor): rebuild widgets and surfaces on DGUI`

### UI0-F — 重接 Workbench / Panel / Tool

#### 目标

保留编辑器业务能力，删除旧视觉实现；所有 Workbench UI 从新 DGUI/Widget 入口绘制。

#### 文件范围

Modify/rewrite:

- `engine/ui/editor_framework/editor_services.h`
- `engine/ui/editor_framework/editor_shell.*`
- `engine/ui/editor_framework/editor_chrome_controller.*`
- `engine/ui/editor_framework/editor_layout_manager.*`
- `engine/ui/editor_framework/editor_menu_registry.*`
- `engine/ui/editor_framework/editor_panel_registry.*`
- `engine/ui/editor_framework/viewport_panel.*`
- `engine/ui/editor_framework/editor_input_system.*`
- `engine/ui/editor_panels/**`
- `engine/ui/editor_tools/**`
- related unit tests and CMake files

Delete/replace:

- `editor_texture_id.h` raw contract
- framework/panel direct native drawing paths
- editor_widgets-owned ImGuizmo adapter after DGUI replacement is connected

#### 细步骤

1. `EditorServices` 改为借用 DGUI frame/runtime services，不借 `UiDrawContext` 或 mutable theme store。
2. viewport 使用 `UiTextureHandle` 和 DGUI image/overlay result，不暴露 raw packed value。
3. `EditorLayoutManager` 只保留 priority、path、blob IO；native docking 交 DGUI service。
4. shell/menu/panel registry 使用 DGUI window/menu/dock scopes。
5. hierarchy/inspector/project panels 使用新 widgets；不复刻旧 style。
6. tools 使用 DGUI gizmo API，保持 transaction/undo/SceneEntityId 语义。
7. input system 只消费 `UiInputCaptureState`，不引用 ImGui capture wording/types。
8. 删除所有 framework/panel/tool target 的 `find_package(imgui)` 和 `imgui::imgui` link。
9. 重写 visual/native fixture tests；保留 command/document/input/layout persistence 等业务 tests。

#### 验收

- framework、panels、tools 的 direct native scan 为零。
- normal Workbench 可打开 dock shell、viewport、hierarchy、inspector、project panel 和 dirty-close flow。
- 旧 Workbench 视觉不作为验收条件；新 theme 必须统一生效。

#### 期望提交

`refactor(editor): route the workbench through DGUI`

### UI0-G — 重接 editor-app 与 fake preview

#### 目标

关闭真实 app frame path，消除 app 层所有直接 ImGui；用 fake preview 证明新 DGUI 能保持批准视觉。

#### 文件范围

Modify/rewrite:

- `editor-app/app/render/editor_render_path.*`
- `editor-app/app/render/editor_imgui_frame_scope.*`（重命名/重写为 Duct UI frame session）
- `editor-app/app/render/editor_interactive_resize_controller.*`
- `editor-app/app/workbench/editor_workbench.*`
- `editor-app/app/workbench/document/editor_pending_close_surface.*`
- `editor-app/app/manager/project_manager_render_path.*`
- `editor-app/app/manager/project_manager_visual_preview.*`
- `editor-app/app/CMakeLists.txt`
- related editor-app tests

#### 细步骤

1. app 只编排 backend token、DGUI frame、workbench/surface draw 和 RHI submit。
2. interactive resize snapshot、viewport image、root window 和 pending-close modal 全走 DGUI。
3. 删除 `EditorImGuiFrameScope` warning-only cleanup；换成 explicit UI frame session/abort contract。
4. normal Project Manager 继续使用 real controller/model/action adapter，不接 fake state。
5. fake preview 保持 pure layout/state/copy/icon contract，把所有 ImGui/DrawList 调用替换成 DGUI canvas/control/widget。
6. preview 缺少某项能力时扩展 DGUI；禁止在 preview 留 private native exception。
7. 对 baseline state matrix 逐状态截图比较；只接受可解释的抗锯齿/驱动差异，不接受颜色、间距、层级或控件状态偏移。
8. 删除 app target 对 `duct_imgui_theme` 和任何 transitive/raw ImGui 依赖。

#### 验收

- `editor-app/**` direct native scan 为零。
- normal no-arg Project Manager 使用真实数据，fake flag 使用 fake data，两者状态严格隔离。
- Workbench real project path 可用。
- fake preview restored/maximized 和 modal state 与批准 baseline 一致。

#### 期望提交

`refactor(editor): close product UI paths through DGUI`

### UI0-H — 强制边界、同步架构文档、关闭批次

#### 目标

把新架构从约定升级为 CI 可执行规则，并让架构文档与代码现实一致。

#### Tooling

Modify:

- `tools/check_ui_architecture_boundaries.py`
- `tools/tests/test_check_ui_architecture_boundaries.py`
- `tools/check_include_boundaries.py`
- relevant build-graph/runtime-policy tests

Checker 必须证明：

1. production native ImGui only exists under `engine/ui/imgui_backend/**` and `engine/ui/dgui/**` private implementation.
2. DGUI public headers and all upper-layer headers contain no native UI types/tokens.
3. only `duct_imgui_backend` and `duct_dgui` production targets link `imgui::imgui`, both PRIVATE.
4. ImGuizmo source/header is owned and included only by DGUI private implementation.
5. no `duct_imgui_theme` target/namespace/path remains.
6. no `labs/ui/` or `DevEmptyWorkspace` path is reintroduced.
7. high-level tests do not link/include ImGui; backend/DGUI native tests use explicit narrow allowlist by test directory, not filename wildcard.

#### Docs

Update/replace:

- `README.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/architecture/04-editor/imgui-backend.md`
- `docs/architecture/04-editor/ui-runtime.md`
- `docs/architecture/04-editor/dgui.md`
- `docs/architecture/04-editor/editor-widgets.md`
- `docs/architecture/04-editor/editor-framework.md`
- `docs/architecture/05-infrastructure/editor-app.md`
- rename `docs/architecture/04-editor/imgui-theme.md` to `ui-theme.md` and update front matter
- delete or absorb `docs/architecture/04-editor/editor-ui.md` if `duct_editor_ui` is removed
- `labs/README.md`

Regenerate, do not hand-edit as source:

- `docs/architecture/MAP.md`
- `docs/architecture/architecture.json`
- `docs/architecture/05-infrastructure/module-registry.md`

#### 验收

- checker 对每类非法 include/link/call 都有 failing fixture test。
- ArchMap front matter、target count、dependency edges 和 generated outputs 与代码一致。
- `CODEBASE_REALITY.md` 明确 fake preview 仍是 dev-only oracle，正式 PM 产品迁移仍未完成。
- PM2 未提交文档 hash/内容与 UI0 开始前一致。

#### 期望提交

`docs(ui): close the DGUI-first editor architecture`

## 12. 提交策略

期望最多 8 个范围提交，对应 UI0-A 到 UI0-H；不得按单个 button、modal、panel 或文件提交。

硬规则：

- 每次提交前用显式路径暂存，并检查 `git diff --cached --name-only`。
- 当前用户修改的 PM2 文档始终保持 unstaged。
- 不得为了让相邻范围独立编译而加入 deprecated alias、双 theme store、raw native handle wrapper 或旧/new 双绘制。
- 如果一个范围无法独立保持默认 build 绿色，则与后一个范围合并为一个更大的绿色提交。
- 不允许 handoff 中存在默认 build 已知失败的中间提交。
- production headers/comments 不保留 `Batch UI0` 叙述；批次信息只留在计划、commit 和 docs history。

## 13. 测试与验证

### 13.1 每个范围的最小验证

```powershell
python tools\check_include_boundaries.py
python tools\check_ui_architecture_boundaries.py
python -m pytest tools\tests\test_check_ui_architecture_boundaries.py tools\tests\test_ui_icon_atlas.py -q
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
git diff --check
```

对尚未落地最终 checker 的早期范围，至少运行针对该范围的 `rg` native scan 和对应 unit target；UI0-H 后必须运行正式 checker。

### 13.2 Windows 默认构建

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 ctest --preset debug-no-benchmark --output-on-failure
```

长时间命令按 `AGENTS.md` 使用 watchdog。MSVC+Ninja 真正失败或无输出 stall 后才允许回退
clang-cl+Ninja；不得改用其他生成器。

### 13.3 定向 targets

最终至少存在并通过等价 targets：

- `duct_test_ui_theme`
- `duct_test_ui_runtime`
- existing split backend targets：`duct_test_imgui_texture_registry`、`duct_test_imgui_font_atlas`、`duct_test_imgui_platform_input`、`duct_test_imgui_rhi_renderer`
- `duct_test_dgui`
- `duct_test_editor_widgets`
- `duct_test_editor_surfaces`
- `duct_test_viewport_panel`
- `duct_test_editor_shell`
- `duct_test_inspector_panel`
- relevant editor-tools and editor-app targets
- `duct_editor`

被删除的 `duct_test_imgui_theme`、old DGUI effect/gallery tests 和 `duct_test_property_renderer` 不要求保留 target 名称。

### 13.4 GPU / RHI gate

因为本批次修改 backend frame/font/texture contract，必须在本机 GPU-present 环境运行 backend GPU smoke，并确认 Vulkan 与 D3D12 编译路径均未被破坏。若现有 GPU test 只执行一个 runtime backend，至少通过 full build 覆盖另一个 backend，并在交付中明确记录实际运行矩阵。

### 13.5 Linux portability

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

native bridge、opaque handles、scope guards 和 CMake PRIVATE dependency 必须通过 GCC/Clang/Linux 编译验证。

### 13.6 ArchMap

```powershell
archmap check
archmap generate
archmap check --generated
python -m pytest tools\archmap\tests -q
git diff --check
```

若 `archmap` console script 不可用，使用 `python -m archmap.cli`。

### 13.7 最终 native boundary scan

```powershell
rg -n -e 'ImGui::' -e 'ImDrawList' -e 'ImGuiContext' -e 'ImGuiIO' -e 'ImGuiID' -e 'ImTextureID' -e '#include <imgui.h>' -e '#include "imgui.h"' engine\ui editor-app labs --glob '!engine/ui/imgui_backend/**' --glob '!engine/ui/dgui/**' --glob '!labs/native_chrome_lab/**' --glob '!extern/**'
rg -n 'imgui::imgui|find_package\(imgui' engine\ui editor-app --glob 'CMakeLists.txt'
rg -n 'duct_imgui_theme|duct::imgui_theme|engine/ui/imgui_theme|DevEmptyWorkspace|dev-empty-workspace|labs/ui/' . --glob '!build/**' --glob '!.git/**' --glob '!docs/archive/**' --glob '!docs/plans/**' --glob '!tools/tests/**'
```

第一条必须无输出。第二条只能命中 backend/DGUI 的 PRIVATE native dependency。`labs/native_chrome_lab/**` 是明确保留的 native-host 实验叶子，属于非产品路径，因此从第一条扫描中排除，但仍受 labs 只能向下依赖 engine 的规则约束。第三条只能命中明确保留的历史说明或本规格中的迁移记录；active code/docs 不得命中。

## 14. 手工产品验收

### 14.1 Fake preview 视觉 oracle

必须在 freshly built `duct_editor --pm-visual-preview` 上检查：

- restored 与 maximized window；
- Projects default/selected/hover/missing-path/favorite 状态；
- Templates filters/search/selected detail；
- Settings modal；
- New Project modal；
- Save as Template modal；
- confirmation modal；
- interactive resize、DPI change、close/minimize/maximize chrome。

颜色、surface hierarchy、spacing、border、font、icon baseline、scrollbar、modal dim 和 hit targets 必须与 baseline reference 一致。

### 14.2 Normal Project Manager

- no-arg launch 使用真实 recent-project index，不显示 fake records。
- open/import/create/scan/settings 等当前业务入口仍返回真实 typed intents 并由 app/controller 执行。
- cancel 与 error paths 可观察，不 silent fallback。
- surface 不直接触碰 platform dialog/filesystem/window lifetime。

### 14.3 Workbench

- valid project launch 闭合。
- shell/menu/dock layout、viewport texture、hierarchy、inspector、project panel、toolbar/tool/gizmo 可用。
- dirty document close 的 Save/Discard/Cancel 可用。
- input capture、viewport navigation 和 DPI rebuild 可用。
- 视觉采用新 preview-derived theme；不比较旧 Workbench 截图。

## 15. Stop conditions

遇到以下情况必须停下报告，不得自行添加例外：

1. 某个上层功能只能通过暴露 raw ImGui/ImGuizmo 类型才能实现。
2. fake preview parity 需要 DGUI 当前没有的能力；应先扩展 DGUI，不能留 app-local native escape。
3. 正式 Project Manager 为保持可运行而必须接 fake data。
4. normal Workbench/PM 业务行为在 repo 中无法确定，且两个方向会形成不同长期 contract。
5. backend PRIVATE link 无法成立，必须让 imgui header transitive 泄漏。
6. font/icon/texture 缺失只能靠 silent fallback 才能继续。
7. 删除 UI Lab 影响了 `rendering_lab`、`native_chrome_lab` 或非 UI 产品模块。
8. 需要修改当前用户未提交的 PM2 文档才能继续。
9. baseline screenshot/颜色无法可靠复验。
10. 为保持中间提交绿色只能引入旧/new 双栈；应合并提交，不得造兼容层。

## 16. 风险与控制

| 风险 | 控制 |
|---|---|
| 全栈改动面大 | 按 owner 分范围，先冻结 oracle，最后用 checker 证明边界 |
| 主题重写导致 preview 偏色 | sRGB ledger + exact token tests + real screenshot gate |
| 删除旧 UI 时误删业务逻辑 | 视觉代码按 native call inventory 删除；model/intent/controller tests 先分类 |
| DGUI 变成薄 wrapper | API 必须封装 ID/scope/lifecycle/error/layout/interaction，不接受一一转发函数 |
| DGUI 变成产品业务层 | surface/app ownership checker + dependency rule |
| 高层偷偷重新链接 ImGui | CMake scanner + source scanner + fixture tests |
| preview 为追求像素再次手搓 native | DGUI canvas/hit-target contract，app-local escape 零容忍 |
| 中间提交红 build | 相邻范围合并提交，不用 compatibility shim |
| 旧 PM2 继续基于错误架构执行 | UI0 完成前明确阻塞；完成后重新 review/rewrite |

## 17. 完成定义

只有同时满足以下条件，UI0 才能标记完成：

- 两个旧 UI Lab 和 dev-empty product entry 已删除。
- `duct_imgui_theme` / `duct::imgui_theme` / old effect-gallery contracts 已删除。
- 新 `duct_ui_theme` 以 approved preview 为唯一视觉基准，且不依赖 ImGui。
- backend public facade 只暴露 Duct-owned handles/tokens，`imgui::imgui` PRIVATE。
- DGUI 覆盖真实 editor/fake preview 所需 control、scope、dock、canvas、image、gizmo 能力。
- DGUI 是整个 editor stack 唯一 native UI 调用层。
- widget/surface/framework/panel/tool/app source 和 CMake 均无 Dear ImGui 依赖。
- normal Project Manager 使用真实数据，Workbench real project path 功能闭合。
- fake preview 通过 DGUI 保持批准视觉。
- automated tests、GPU gate、Windows build/CTest、Linux portability 和 ArchMap 全部通过。
- architecture docs 与 code reality 一致。
- 当前用户未提交的 PM2 文档内容保持不变。
- 交付明确声明：PM2 正式产品视觉/工作流迁移尚未执行，必须基于 UI0 新架构重新审定。

## 18. UI0 之后

UI0 通过并由用户确认后，下一步才是重新审定 Project Manager productionization：

1. 以 DGUI-backed fake preview 作为唯一视觉 oracle。
2. 把 fake surface view state 替换为真实 Project Manager view model/controller intents。
3. 复用 UI0 已建立的 theme/DGUI/widgets，不再设计第二套 PM 私有绘制系统。
4. 正式 cutover 完成后删除 `--pm-visual-preview`、fake records 和 preview-only state。
5. 再决定旧 PM2 文档是重写、替换还是废弃；UI0 不预先替用户做该决定。
