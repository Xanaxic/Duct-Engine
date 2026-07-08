# UI Designer Lab 专业设计系统工作台计划

## 目标

建设一个面向 UI 美术的引擎原生 UI 设计系统工作台。它不是程序员调参面板，也不是
`ui_lab` 里的展示页，而是让 UI 美术直接设计 Duct Engine 最终会渲染的控件、状态、
屏幕故事和视觉资产。

工具必须支持从设计系统到控件细节的完整工作流：

- 设计系统：颜色、字体、间距、圆角、阴影层级、密度、质量档位。
- 控件工作室：按控件、variant、state、layer 编辑。
- 屏幕故事：把控件放回 Project Manager 等真实产品上下文中检查。
- 资产和特效：检查图标、阴影、噪声、纹理预算、阻塞能力。
- 发布交付：snapshot、对比、验证、设计意图备注、导出审查包。

最终产物不是 lab 私有代码，而是可毕业到 `engine/ui/dgui`、`engine/ui/editor_widgets`
和产品 Project Manager 的真实 style contract。

## 非目标

- 不继续往当前 `labs/ui_lab` 的浮动窗口集合里堆功能。
- 不让任何生产代码 include 或调用 `labs/**`。
- 不做完整 Figma、矢量绘图工具、时间轴动画编辑器或 runtime game UI 系统。
- 不把孤立控件编辑当成专业工具的全部目标。
- 不伪造未实现能力：真实 thumbnail cache、offscreen blur pass、资产浏览器数据、
  runtime UI 等需要单独 batch。
- 不用未版本化草稿、路径 hash、运行时 handle 或 enum ordinal 作为持久 public contract。

## 当前仓库事实

- `labs/ui_lab` 是 opt-in lab executable，当前混合了承载验证矩阵、workflow fixture、
  Project Manager showcase、Diagnostics、DGUI quality views 和最近新增的 widget inspector。
- `labs/README.md` 和 `AGENTS.md` 规定 labs 是隔离实验可执行程序，只能向下依赖
  `engine/`；生产代码不得依赖 lab。
- `duct_dgui` 是 Duct-owned editor UI visual foundation，已经有 Duct-owned geometry、
  `DguiContext`、style resolution、draw primitives、visual budget、quality policy、
  effects gate、base widgets 和 virtual list。
- `duct_editor_widgets` 拥有 editor-specific / certified product widgets，例如
  `DuctTextButton`、`DuctIconButton`、`DuctBadge`、`DuctTabBar`、`DuctProjectCard`、
  shell/status/panel/feedback widgets、viewport widgets 和 gizmo adapters。
- 当前 `DuctProjectCardStyle` 只是少量几何 override，不能满足“每个小控件都能设计”的要求。
- `ProjectManagerSurface` 是 `engine/ui/editor_surfaces` 下的无状态产品 surface。
  Project I/O、native dialog、recent index、启动路径仍归 `editor-app`。
- `imgui_theme` 当前是全局低层 token：color roles、spacing roles、font specs、rounding、
  border size、disabled alpha。它不是专业 component-level authoring 模型。

## 架构决策

新建 opt-in lab executable：`ui_designer_lab`。

保留 `ui_lab`，但把它重新限定为认证实验室：

```text
labs/ui_lab
  验证矩阵、workflow fixture、图标/按钮/反馈/viewport chrome/DGUI quality 认证。

labs/ui_designer_lab
  面向 UI 美术的设计系统工作台。

engine/ui/dgui
  通用设计系统、component style schema、style registry、draw primitive contract。

engine/ui/editor_widgets
  editor/product 复杂控件和 Project Manager 组件，如 ProjectCard。

engine/ui/editor_surfaces
  产品 surface，只消费控件和 style，不拥有业务状态。

editor-app
  Project Manager controller、project I/O、native dialog、应用生命周期和启动决策。
```

这个方向不是捷径：lab 只做 authoring 工作台；真正可复用的 style schema、验证、控件绘制
contract 必须毕业进 engine UI 层并配测试。产品路径永远不依赖 lab。

## 用户和工作流

### 主要用户：UI 美术

需要：

- 能直接看到真实引擎渲染结果。
- 选中具体控件、状态和 layer，而不是面对一堆工程 token。
- 能看状态矩阵：Idle、Hover、Pressed、Selected、Disabled、Focused、Error、Missing。
- 能放回真实屏幕中看密度、层级和整体质感。
- 能保存草稿、做 A/B 对比、写设计意图、导出交付包。

要避免：

- 一堆散开的浮动 debug 窗口。
- 只能调全局颜色/间距，无法设计具体控件。
- 每改一个形状/颜色都要重新编译。
- 魔法数散在 C++ 里，无法追踪设计来源。
- 导出内容需要工程师猜测如何落地。

### 次要用户：Engine/UI 程序员

需要：

- 稳定、版本化、可测试的 style schema。
- public header 不暴露 Dear ImGui internal 类型。
- 明确 owner：lab 编辑 draft，engine 拥有 contract，product 拥有 workflow。
- 可审查 diff、验证命令和渐进式推广路径。

### 审核用户：产品负责人 / Art Lead

需要：

- 屏幕级预览。
- before/after snapshot。
- validation report。
- 设计意图说明。
- 可批准的 review candidate，而不是散乱参数。

## 产品体验总览

工作台是一个单一、有秩序的界面，不是多窗口堆叠。

```text
+--------------------------------------------------------------------------------+
| Top: System | Components | Screens | Assets | Publish                          |
|      Preset / Save / Undo / Redo / Compare / Validate / Export                 |
+----------------------+--------------------------------+------------------------+
| 左侧 Domain Panel    | 中间 Preview / Story Canvas    | 右侧 Inspector         |
| - token groups       | - single component             | - selection breadcrumb |
| - widget catalog     | - state matrix                 | - variant / state      |
| - screen stories     | - Project Manager story        | - layer tree           |
| - assets/effects     | - impact preview               | - properties/source    |
| - publish checklist  | - zoom / pan / fit             | - validation           |
+----------------------+--------------------------------+------------------------+
| Bottom: state matrix / snapshots / diff / design notes / validation / export   |
+--------------------------------------------------------------------------------+
```

首次打开应该已经可用：默认进入 `Components`，选中 `Project Manager / ProjectCard`，
中间显示专业预览，右侧 Inspector 可编辑当前选中 layer。

## 五个工作域

### 1. System：设计系统

这是专业工具的根，不是附属功能。UI 美术先定义体系，再精修控件。

可编辑内容：

- 色彩体系：base、semantic、status、interaction、accent。
- 字体体系：Title、Heading、UI、Small、Mono。
- 间距体系：compact / regular / spacious 下的 spacing scale。
- 圆角体系：xs、sm、md、lg。
- 层级体系：flat、raised、floating、modal。
- 密度体系：compact、regular、spacious。
- 质量档位：basic、refined、product、cinematic。

关键交互：

- 调一个 token 时，显示它影响哪些控件、状态、layer 和 screen story。
- 可以从 token impact 列表跳转到具体控件。
- 可以重置单个 token、token group 或整个 design system。
- 可以标记某些 token 为 locked，避免随意局部 override。

### 2. Components：控件工作室

控件不是裸属性堆，而是有结构的设计对象。

示例：

```text
Button
  Variants: Primary / Secondary / Danger / Ghost
  States: Idle / Hover / Pressed / Focused / Disabled / Selected
  Layers: Surface / Border / Shadow / Text / Icon / Focus Ring / Hit Rect

ProjectCard
  Variants: Recent / Missing / Corrupt / NeedsUpgrade / Favorite
  States: Idle / Hover / Selected / SelectedHover / Disabled
  Layers: Surface / Shadow / SelectedAccent / Thumbnail / Text / Badges / Favorite / HitRect
```

选择方式：

- 左侧 catalog 选择控件。
- 点击画布里的 layer。
- 点击状态矩阵的某个 state cell。

右侧 breadcrumb 必须清楚，例如：

```text
ProjectCard > Selected Hover > Status Badge > Stroke
```

### 3. Screens：屏幕故事

屏幕预览不是随机 fake page，而是 story library。它类似 Storybook，但跑在 Duct Engine
真实 UI 渲染路径里。

第一批 Project Manager stories：

- `RecentProjectsDefault`：正常最近项目列表。
- `DenseRecentProjects`：多项目、紧密密度压力。
- `EmptyIndex`：无最近项目。
- `IndexError`：recent index 损坏。
- `MissingProject`：missing files row。
- `CorruptProject`：corrupt project row。
- `NeedsUpgrade`：老版本项目警告。
- `LongNamesAndPaths`：长项目名、长路径、长 metadata。
- `CompactWindow`：最小宽度。
- `WideWindow`：宽屏布局。
- `HighDpi`：1.5x / 2.0x DPI。

每个 story 必须定义：

- fixture data。
- 默认选中组件/layer。
- viewport size。
- validation expectations。
- blocked capabilities。

### 4. Assets：资产和特效

图二那种质感不是只靠颜色和圆角。专业工具必须把图标、纹理、阴影、噪声和预算暴露出来。

需要的视图：

- Icon Roles：role 列表、预览、alpha、optical bounds、tint、disabled tint。
- Icon State Matrix：normal、hover、selected、disabled、danger/warning tint。
- Effect Textures：shadow atlas、noise atlas、尺寸、可用性。
- Shadow Quality：no shadow、cheap shadow、texture shadow、blocked blur。
- Noise / Surface Texture：强度和质量档位。
- Thumbnail Placeholder：真实 thumbnail cache 前的占位风格。
- Texture Budget：max textures、used textures、Product/Cinematic 需求。

重要规则：不能伪造能力。real blur、真实项目 thumbnail cache、超预算 Product effect 都必须标记
为 blocked 或 validation finding。

### 5. Publish：发布和交付

专业工具必须有交付流程，而不是“复制一段 C++”。

状态机：

```text
Draft -> Review Candidate -> Approved -> Exported / Integrated
```

Publish 需要：

- named snapshots。
- before/after compare。
- changed property list。
- validation report。
- design intent notes。
- blocked fields。
- ready / lab-only / blocked 标记。
- export review summary。
- export production proposal。

早期可以导出 C++ patch instructions，但 UI 上必须表现为专业交付包：改了哪些组件、哪些状态、
哪些 layer、为什么改、是否通过验证、目标文件在哪里。

## Inspector 设计

Inspector 按控件/状态/layer 编辑，不直接暴露一堆 raw token。

分组：

- `Selection`：widget、variant、state、layer。
- `Inheritance`：Global token -> component token -> variant override -> state override -> local draft。
- `Surface`：fill、gradient、opacity、elevated。
- `Stroke`：color、thickness、alignment、hover/selected behavior。
- `Shape`：radius、corner policy、min size、padding、gap。
- `Shadow`：type、opacity、spread、offset、quality requirement。
- `Typography`：font role、color、alignment、line count、ellipsis。
- `Icon`：icon role、tint、size、placement、gap。
- `Layout`：row height、thumbnail size、rail width、badge spacing、density。
- `Interaction`：hit rect、focus ring、pressed offset、disabled behavior。
- `Validation`：contrast、overflow、min target、invalid state。

每个属性都要显示来源：

- `Inherited`
- `Component Override`
- `Variant Override`
- `State Override`
- `Changed from Source`
- `Invalid`
- `Requires Engine Support`

## 约束编辑

专业 UI 设计不是只有 slider。很多关键设计是策略：

- thumbnail policy：fixed pixels / relative to row height / fill square。
- tag behavior：wrap / clip / collapse / overflow warning。
- title behavior：one line / two lines / ellipsis / reserved height。
- right rail behavior：fixed width / content width / responsive。
- density behavior：compact / regular / spacious。
- min/max size。
- focus ring inside/outside/overlay。
- shadow clipping policy。
- icon optical alignment。

这些应该是结构化选项，不应该散落成硬编码。

## Layer 模型

复杂控件必须暴露 layer tree。ProjectCard 第一批 layer：

- Card Surface
- Card Shadow
- Selected Accent
- Hover / Focus Outline
- Thumbnail Frame
- Thumbnail Image or Icon
- Title Text
- Path Text
- Meta Text
- Tag Badge Group
- Status Badge
- Favorite Glyph
- Interaction Hit Rect

美术可以从 layer tree 选择，也可以点击 preview 里的区域选择。

第一版不要求像矢量编辑器那样做 subpixel hit testing。可以通过 widget 注册的 layer rect metadata
完成点击选择。metadata 必须是 tool/debug 路径，不能无条件进入产品热路径。

## 状态矩阵

状态矩阵是核心，不是附加窗口。

基础状态：

- Idle
- Hover
- Pressed
- Selected
- Selected Hover
- Disabled
- Focused
- Error
- Warning
- Missing / Corrupt

交互：

- 点击 state cell 切换当前编辑 state。
- 从一个 state 复制样式到另一个 state。
- link/unlink 属性。
- reset 单个 state 到 inherited。
- 如果两个状态视觉不可区分，显示 warning。

## Token 依赖和 Impact Preview

工具必须能回答两个方向：

- “我改这个 token，会影响谁？”
- “这个视觉属性来自哪里？”

例如修改 `Accent` 时，应列出：

- Primary Button 状态。
- Selected ProjectCard accent。
- Active Tab underline。
- Favorite Icon。
- Focus Ring。
- 受影响 screen stories。

这能防止局部调爽但体系崩掉。

## Design Intent Notes

设计交付不能只有数值。需要支持备注：

- draft 级备注。
- component 级备注。
- variant/state/layer 备注。
- validation finding 备注。
- snapshot 备注。

示例：

- “Selected ProjectCard 要暖，但不能像 warning。”
- “Missing project 要明显，但不能比 destructive action 更抢眼。”
- “Open Project 是 detail panel 的主动作。”
- “Hover 要轻微抬起，不要 glow。”

备注随 review summary 导出。

## 数据和代码架构

### Engine 层新增概念

建议在 `engine/ui/dgui` 增加：

- `DguiDesignSystem`
- `DguiDesignSystemTokenId`
- `DguiDesignSystemScale`
- `DguiTokenDependencyGraph`
- `DguiComponentStyleId`
- `DguiStylePropertyId`
- `DguiStyleVariant`
- `DguiStyleState`
- `DguiStyleLayerId`
- `DguiBoxStyle`
- `DguiStrokeStyle`
- `DguiTextStyle`
- `DguiIconStyle`
- `DguiShadowStyle`
- `DguiConstraintStyle`
- `DguiInteractionStyle`
- `DguiComponentStyleManifest`
- `DguiComponentStyleRegistry`
- `DguiStyleValidationResult`

要求：

- 全部是 Duct-owned 类型。
- public header 不暴露 `ImRect`、`ImDrawList`、`ImTextureID` 等 ImGui internal。
- stable ID 用稳定字符串或强类型 ID，不把 enum ordinal 写进持久文件。
- manifest 描述 UI 可编辑内容，designer UI 不能每个属性都硬编码在 lab 面板里。

### Style 解析顺序

```text
Theme Source Tokens
  -> DguiStyle base roles / metrics
  -> Design System tokens
  -> Component default style
  -> Variant override
  -> State override
  -> Lab draft override
```

解析必须可检查。每个最终值都要能说明来源。

### Component Manifest

每个可设计控件应有 manifest：

- component id。
- artist-facing name。
- variants。
- states。
- layers。
- editable properties。
- default source token references。
- constraints。
- validation rules。
- blocked capabilities。

这样 catalog、inspector、state matrix、impact preview 都可以从 manifest 生成，而不是在 lab
里写成一次性代码。

### Story Model

Screen story 初期归 lab 所有，但数据模型必须结构化：

- story id。
- 显示名称。
- screen family。
- fixture data。
- viewport presets。
- 默认 selection。
- validation expectations。
- blocked capabilities。

Story 不调用 `ProjectManagerController`，不启动 native dialog，不碰 project I/O。

### Asset / Effect Inventory

Designer 需要借用运行时已有信息：

- icon role 和 atlas rect。
- effect texture catalog。
- texture budget。
- quality-tier availability。
- blocked asset/capability。

GPU texture 注册仍归 `duct_imgui_backend` 和 `duct_ui_runtime`。Designer 只做检查和呈现。

## `ui_designer_lab` 目录结构

新增：

```text
labs/ui_designer_lab/
  CMakeLists.txt
  main.cpp
  ui_designer_app_state.h/.cpp
  ui_designer_render_path.h/.cpp
  runtime/ui_designer_runtime_host.h/.cpp

  model/ui_designer_document.h/.cpp
  model/ui_designer_catalog.h/.cpp
  model/ui_designer_selection.h/.cpp
  model/ui_designer_style_draft.h/.cpp
  model/ui_designer_design_system.h/.cpp
  model/ui_designer_token_graph.h/.cpp
  model/ui_designer_component_manifest.h/.cpp
  model/ui_designer_story_library.h/.cpp
  model/ui_designer_asset_inventory.h/.cpp
  model/ui_designer_design_notes.h/.cpp
  model/ui_designer_validation.h/.cpp

  persistence/ui_designer_draft_io.h/.cpp
  persistence/ui_designer_snapshot_io.h/.cpp
  persistence/ui_designer_export.h/.cpp

  publish/ui_designer_publish_pipeline.h/.cpp
  publish/ui_designer_review_summary.h/.cpp

  workbench/ui_designer_workbench.h/.cpp
  workbench/ui_designer_top_bar.h/.cpp
  workbench/ui_designer_system_panel.h/.cpp
  workbench/ui_designer_catalog_panel.h/.cpp
  workbench/ui_designer_canvas_panel.h/.cpp
  workbench/ui_designer_inspector_panel.h/.cpp
  workbench/ui_designer_state_matrix_panel.h/.cpp
  workbench/ui_designer_screen_stories_panel.h/.cpp
  workbench/ui_designer_assets_panel.h/.cpp
  workbench/ui_designer_compare_panel.h/.cpp
  workbench/ui_designer_diagnostics_panel.h/.cpp
  workbench/ui_designer_publish_panel.h/.cpp

  fixtures/ui_designer_project_manager_fixture.h/.cpp
```

不要 include `labs/ui_lab/**`。两个 lab 都是叶子。若 runtime host glue 真有复用价值，先判断
是否应该毕业进 engine；否则宁可少量重复 lab app glue，也不要 lab-to-lab 依赖。

## 持久化

### Draft 格式

建议文件：`ui_designer_draft.ductuistyle.toml` 或等价版本化格式。

要求：

- 必须有 version。
- stable string IDs，不写 enum ordinal。
- 支持 snapshots 和 notes。
- atomic save。
- unknown section 可带 warning 后忽略。
- invalid known value 返回 `Err`，显示在 designer diagnostics。
- 草稿损坏时保留内存中最后一个 valid draft，提供 reset/import。

### Production Style Package

早期不要急着承诺 runtime public package。可以先导出：

- review summary。
- changed property list。
- C++ built-in default patch instructions。

等 schema 稳定后再定义正式 style package，并补版本和迁移策略。

## 验证

Validation 必须映射到 component/state/layer/property。

检查：

- 文本对比度。
- disabled 对比度和透明度。
- 最小点击目标。
- 文本 overflow / clipping。
- 图标缺失。
- radius 超过 rect。
- shadow 被裁切。
- Product/Cinematic effect 无预算。
- 状态矩阵缺状态或状态视觉不可区分。
- DPI：1.0、1.25、1.5、2.0。
- draw commands、vertices、texture switches、effect usage。
- token impact regression。
- story-specific failure。

Validation 不阻止探索，但 Publish 阶段必须清楚标记 ready/lab-only/blocked。

## 实施批次

### Batch 0：阻止当前 `ui_lab` 继续漂移

- 文档明确：`ui_lab` 是 certification lab，`ui_designer_lab` 是 authoring lab。
- `widget_inspector_*` 不再扩展，除非 bug fix。
- 保持 `ui_lab` 可构建。

验收：

- 有明确方向记录。
- 没有生产代码依赖 lab。

### Batch 1：Design System / Manifest / Token Graph foundation

目标：先建体系，不先做孤立控件。

新增/修改：

- `engine/ui/dgui/dgui_design_system.*`
- `engine/ui/dgui/dgui_token_graph.*`
- `engine/ui/dgui/dgui_component_manifest.*`
- `tests/unit/dgui/*`
- `docs/architecture/04-editor/dgui.md`

首批 manifest：

- Button
- Badge
- ProjectCard 的最小 layer/state 元数据

验收：

- stable ID lookup。
- manifest validation。
- token -> affected property。
- property -> source token。
- blocked capability reporting。

### Batch 2：Engine component style schema

目标：建立 component-level style contract。

新增：

- `dgui_component_style.*`
- `dgui_style_registry.*`
- `dgui_style_validation.*`

要求：

- 不暴露 ImGui internal。
- 支持 variant/state/layer/property。
- 解析值能报告来源。
- 无 registry 时保持旧默认行为。

### Batch 3：`ui_designer_lab` shell

目标：先做有秩序的专业工作台壳。

UI：

- 顶部五域：System / Components / Screens / Assets / Publish。
- 左侧 domain panel。
- 中间 preview/story canvas。
- 右侧 inspector placeholder。
- 底部 state matrix / notes / diagnostics / export placeholder。

验收：

- `DUCT_BUILD_LABS=ON` 时能构建 `ui_designer_lab`。
- 启动后是单一 coherent workbench。
- 初始化 DGUI、字体、icon atlas、effect textures。
- 不依赖 `editor-app`、`runtime-app`、`labs/ui_lab`。

### Batch 4：Button + Badge 纵向切片

目标：证明完整美术 workflow。

能力：

- System impact preview 能看到 Button/Badge 受影响项。
- Button/Badge catalog。
- 单控件预览。
- variant/state selector。
- state matrix。
- Inspector 支持 surface、stroke、shape、shadow、text、icon、padding。
- copy/reset/link/unlink。
- draft persistence。

验收：

- UI 美术可以不重编译调 Primary Hover Button 和 Warning Badge。
- 重启后 draft 可恢复。
- 单测覆盖 style resolution 和默认兼容。

### Batch 5：专业交互层

能力：

- Undo/redo。
- property dirty marker。
- snapshot create/rename/delete。
- A/B compare。
- keyboard shortcuts。
- inspector property search。
- layer overlay/bounds。
- design intent notes。

验收：

- color/radius/padding/state override 可撤销重做。
- compare 按 component/state/layer 分组显示变化。

### Batch 6：ProjectCard 分层 authoring

目标：支持当前最关键的 Project Manager 视觉组件。

ProjectCard layers：

- Card surface
- Shadow
- Selected accent
- Hover/focus outline
- Thumbnail frame
- Thumbnail placeholder/icon
- Title text
- Path text
- Meta text
- Tag badge group
- Status badge
- Favorite glyph
- Hit rect

约束编辑：

- thumbnail policy。
- tag wrap/clip/collapse。
- title overflow。
- right rail width。
- density。
- focus ring placement。
- shadow clipping policy。

验收：

- 美术可调卡片轮廓、阴影、选中 accent、缩略图框、badge、favorite、文字层级、密度。
- ProjectCard 全状态矩阵可见且可编辑。
- 现有 `DuctProjectCard` 测试继续通过。

### Batch 7：Project Manager story library

目标：把控件放回真实产品上下文。

Stories：

- default recent projects。
- dense recent projects。
- empty index。
- index error。
- missing project。
- corrupt project。
- needs upgrade。
- long names/paths。
- compact window。
- wide window。
- high DPI。

验收：

- 单控件和整页 story 使用同一 draft style。
- compact/long text story 能触发布局 validation。
- story 不调用 product controller。

### Batch 8：Search / Tabs / Detail Buttons / Panel family

目标：补齐 Project Manager 控件族。

组件：

- SearchBox
- Tab item / tab bar
- Detail action buttons
- Detail panel surface
- Metadata rows
- Feedback banner
- Empty state

验收：

- Project Manager 的主要视觉可不重编译完成设计。

### Batch 9：Assets / Effects Studio

目标：让图标、纹理、阴影、噪声、预算透明。

能力：

- Icon role browser。
- alpha / optical bounds / tint / disabled tint。
- effect texture browser。
- shadow quality comparison。
- thumbnail placeholder editor。
- texture budget panel。
- blocked blur / blocked thumbnail cache 标记。

验收：

- 不可用效果不会 fake fallback。
- 超预算 Product/Cinematic 请求产生 validation finding。

### Batch 10：Persistence / Publish / Export / Handoff

能力：

- versioned draft。
- snapshots。
- atomic save。
- corrupt draft recovery。
- review summary。
- design notes export。
- ready/lab-only/blocked 分类。
- Draft -> Review Candidate -> Approved -> Exported / Integrated。

验收：

- 美术可保存、重启、恢复、对比、导出可审查交付包。

### Batch 11：Validation and Quality Gates

目标：把专业质量门槛接入工具。

验收：

- validation panel 按 component/layer/property 分组。
- finding 可点击并更新 selection。
- invalid draft 显式错误，不崩溃，不 silent fallback。

### Batch 12：Project Manager 产品接入

目标：稳定 style contract 推进真实产品路径。

要求：

- `ProjectManagerSurface` 消费正式 style registry / built-in style package。
- `ProjectManagerController`、project I/O、native dialog 不因视觉接入被重写。
- lab showcase 临时 override 清理。
- 增补 `dgui`、`editor_widgets`、`editor_surfaces` 单测。

验收：

- `duct_editor` Project Manager 使用专业 style path。
- 产品代码不依赖 lab。
- action intent 和 project workflow 行为不变。

### Batch 13：退役过渡 inspector

目标：减少混乱。

- 移除或隐藏 `ui_lab` 的 `Widget Inspector`。
- `ui_lab` 回归认证矩阵。
- 更新 `labs/README.md` 和 `README.md`。

## 当前仍有缺口

有，而且要正视。现在计划方向已经专业化，但仍有这些待决策/待验证点：

1. **第一条纵向切片先做什么**
   Button + Badge 更适合验证通用 schema；ProjectCard 更贴近当前痛点。需要决定优先级。

2. **Draft 格式选择**
   TOML 更贴近现有 config parser；JSON/自定义结构更适合深层 component/state/layer。不能随手定。

3. **直接操作深度**
   第一版是点击选择 layer + inspector 编辑，还是支持在画布上拖 padding/radius/position handle？

4. **Design System 是否第一版可编辑**
   可能第一版 System domain 先做只读 impact preview，避免 token 编辑太早导致范围爆炸。

5. **Design notes 是否进入生产 style package**
   备注可以只在 draft/review 中存在，也可能成为 approved metadata。需要定长期契约。

6. **Story library 的最小验收集合**
   是 default/compact/error 三个先够，还是第一版就要完整 Project Manager story set？

7. **真实 thumbnail cache 缺失**
   只能先做 placeholder authoring，不能假装有项目缩略图生产能力。

8. **真实 offscreen blur 缺失**
   DGUI 目前只有 blur request gate，没有真实 blur pass。Designer 只能标 blocked。

9. **视觉 golden / screenshot diff 缺失**
   专业发布最好有截图对比/golden，但当前计划只写到 validation。后续可能需要单独视觉回归 batch。

10. **谁批准发布**
    是 UI 美术 snapshot sign-off、工程测试 gate，还是两者都要？需要流程决策。

11. **per-project / per-product style 边界**
    现在目标是 editor/project manager style。未来是否支持项目自己的 editor theme 或 runtime UI，
    不应在本 batch 偷偷扩展。

12. **性能预算阈值**
    draw command、texture switch、effect usage 的红线需要有初始标准，否则 validation 只会变成提示。

这些缺口不是阻塞计划成立，但会影响 batch 1-4 的具体实现顺序。

## 层级和依赖约束

- `duct_dgui` 不得依赖 `editor_widgets`、`editor_surfaces`、`editor-app`、runtime app 或 labs。
- `duct_editor_widgets` 可依赖 `duct_dgui`、`duct_ui_runtime`、theme/runtime services，
  但不得依赖 Scene、Application、editor-app、labs。
- `editor_surfaces` 可消费 widgets/DGUI，但不拥有业务状态。
- `editor-app` 拥有 Project Manager workflow、native dialogs、project index、app launch。
- `ui_designer_lab` 可消费 engine UI/application/platform/RHI 必要装配，但不得 include
  `editor-app`、`runtime-app`、`labs/ui_lab`。
- 生产代码不得 include `labs/ui_designer_lab/**`。

## 身份和版本

- Component IDs、property IDs、story IDs、snapshot IDs 必须是 stable string 或强类型稳定 ID。
- 持久文件必须有 version。
- 不把 enum ordinal、path hash、runtime handle 写入持久 contract。
- Product style package 一旦引入，必须有版本和迁移策略。

## 错误处理

- 所有可失败操作返回 `Result<T>` / `Result<void>`。
- invalid style value 不 silent clamp，除非字段明确声明 clamp 语义并产生 warning。
- 缺 icon/font/effect texture、无预算、schema version 错误都必须显示诊断。
- Draft load 失败不能销毁当前有效内存状态。

## 测试和验证命令

新增/扩展测试：

- `tests/unit/dgui/test_dgui_design_system.cpp`
- `tests/unit/dgui/test_dgui_token_graph.cpp`
- `tests/unit/dgui/test_dgui_component_manifest.cpp`
- `tests/unit/dgui/test_dgui_component_style.cpp`
- `tests/unit/dgui/test_dgui_style_registry.cpp`
- `tests/unit/dgui/test_dgui_style_validation.cpp`
- `tests/unit/editor_widgets/test_certified_product_widgets.cpp`
- `tests/unit/editor_surfaces/test_project_manager_surface.cpp`

手工 gate：

- 启动 `ui_designer_lab`。
- 改 design-system token 并检查 impact。
- 调 Button primary idle/hover。
- 调 Badge warning。
- 调 ProjectCard selected/missing。
- 切换 Project Manager stories。
- 检查 icon/effect/texture budget。
- 保存 draft、重启、恢复、对比、导出 review summary。
- 启动 `ui_lab`，确认认证矩阵仍可用。

Windows 验证：

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja -DDUCT_BUILD_LABS=ON
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target ui_designer_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target ui_lab
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_dgui
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_editor_widgets
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_dgui|duct_test_editor_widgets|duct_test_editor_surfaces"
python tools\check_include_boundaries.py
python tools\check_ui_architecture_boundaries.py
python -m pytest tools\tests -q
```

Ninja 失败或卡住时回退：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target ui_designer_lab
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_dgui|duct_test_editor_widgets|duct_test_editor_surfaces"
```

## 文档更新

- `labs/README.md`：区分 certification lab 和 designer lab。
- `README.md`：增加 `ui_designer_lab`。
- `docs/architecture/04-editor/dgui.md`：design system、manifest、style registry、validation。
- `docs/architecture/04-editor/editor-widgets.md`：ProjectCard 和 editor/product widgets authoring。
- `docs/architecture/CODEBASE_REALITY.md`：实现真实落地后再更新。

## 建议提交切片

1. `docs(ui): plan professional ui designer lab`
2. `feat(dgui): add design system and token graph foundation`
3. `test(dgui): lock design system manifests`
4. `feat(dgui): add component style registry foundation`
5. `test(dgui): lock component style resolution`
6. `feat(ui_designer_lab): add domain workbench shell`
7. `feat(dgui): route button and badge through style schema`
8. `feat(ui_designer_lab): add button and badge authoring`
9. `feat(ui_designer_lab): add intent notes and snapshots`
10. `feat(editor_widgets): add layered project card style`
11. `feat(ui_designer_lab): add project card authoring`
12. `feat(ui_designer_lab): add project manager story library`
13. `feat(ui_designer_lab): add assets and effects studio`
14. `feat(ui_designer_lab): add publish export and validation`
15. `refactor(ui_lab): retire transitional widget inspector`

## 风险

- 范围膨胀成 Figma-like 工具。缓解：只做 Duct Engine design-system authoring。
- Design-system foundation 太抽象，看不到成果。缓解：Button、Badge、ProjectCard 必须早期可见。
- Style schema 过度贴合 Project Manager。缓解：通用 DGUI 组件先行，ProjectCard 放 editor_widgets。
- Lab 变成生产依赖。缓解：include-boundary check，生产代码禁止 `labs/**`。
- Export 成为第二套真相。缓解：早期导出 review/patch，正式 package 等 schema 稳定。
- UX 太程序员化。缓解：artist-facing labels 优先，engine token 只作为来源详情。
- Story library 伪装产品 surface。缓解：明确 fixture-only，不调用 product controller。

## Stop Conditions

遇到以下情况停止并重审：

- DGUI style schema 需要依赖 editor_widgets 或 app code。
- 产品路径需要 include/call `labs/**`。
- 持久文件要使用 enum ordinal、path hash、runtime handle 或未版本化 ID。
- 首个纵向切片无法在不硬编码一次性属性面板的情况下支持 state matrix、draft、impact、export。
- Story library 需要真实 product controller/native dialog 才能看起来成立。
- Assets panel 需要伪造 blur、thumbnail、texture budget，而不是标 blocked。

## 完成定义

- UI 美术有完整 `ui_designer_lab`：System、Components、Screens、Assets、Publish。
- Project Manager 核心控件可不重编译完成 style-only 设计。
- Engine UI 拥有测试过、文档化的 style schema。
- `ui_lab` 回归认证矩阵。
- 产品 Project Manager 消费毕业后的 style contract，不依赖 lab。
- 构建、测试、include-boundary gate 通过。
