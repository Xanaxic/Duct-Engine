# UI Language Contract

> Status: **approved**
> Owner: user
> Date: 2026-08-13
> Amended: 2026-08-14（Select 展示字段裁定；SearchField / PanelHeader / Button 结案）；2026-08-15（Command Menu：Asset Add 迁入目录文法）；2026-09-05（Command Menu：canvas recipe `DuctCommandMenu`；家族最低外宽；shell `SurfaceChrome`；Window 贴芯片下沿）
> Baseline: `codex/editor-ui-preview@cdbd655b`
> 批次迁移与逐项验收历史：[ui-language-convergence-plan.md（已归档）](../archive/plans/ui-language-convergence-plan.md)；正文只保留当前合同。
> Visual rulings: [`docs/reference/editor-ui/control-catalog.md`](../reference/editor-ui/control-catalog.md)
>
> **Agent 禁令**：未获用户书面批准前，不得把 Status 改成 `approved`，也不得开始 `UL-1+`。
> 用户已于 2026-08-13 书面批准。批准栏只能记录用户批准，Agent 不得伪造批准。

本文是 UI 表达层的法律。它不设计新类型，只把仓库里**已经存在**的正确 owner 写成唯一合同。
视觉长什么样仍由控件目录（OVR-007）裁定；本文裁定的是**谁拥有什么、数字进哪一类、
一个家族的 API 形状是什么、标准 UI 能不能手绘**。

---

## 0. 一句话

> 能复用现有正确 owner 就原地强化；重复实现就归并并删除；错误 API 可以直接破坏；
> 领域绘制保持自由；绝不为了迁移制造兼容层，也绝不为了“设计系统”再造一套 UI Framework。

完成后一个新人打开仓库，只能看到一套当前正确设计。他不应该知道这里曾经有过几代 UI。

相似像素不是同一个家族。没有家族卡（共享什么、变体是什么、谁不准被抹平）时，
每个页面只能当独立插画。本计划要补的是族，不是第三套 UI。

---

## 1. 四层，到此为止

禁止再增加第五、第六套抽象，禁止新目录承载“公共 UI 工具”。

| 层 | 目录 | 知道什么 | 不知道什么 |
|----|------|----------|------------|
| A Foundation | `engine/ui/ui_theme/` | 颜色、字体、少量共享度量档位 | Hierarchy / Inspector / Console |
| B DGUI Primitive | `engine/ui/dgui/` | 几何、布局、Canvas、文本、图标、交互事实、输入、clip、scroll、window/popup/menu | 产品语义 |
| C Editor Recipe | `engine/ui/editor_widgets/` | Duct 标准 Select / Button / Tab / PanelHeader / SearchField / Toolbar / Row chrome 长什么样 | 这个 Header 属于 Hierarchy 还是 Asset Browser |
| D Surface Composition | `engine/ui/editor_surfaces/` + `editor-app/` | 页面组合、领域绘制、Model / Intent | 重新发明标准控件视觉 |

保留且不得重写的地基：

```
ui_theme
ui_runtime
imgui_backend
dgui::Runtime / dgui::Frame / dgui::Context / dgui::Canvas
font / icon / texture lifecycle
DPI / UI Scale pipeline
Editor Widgets 分层
Surface Model → Intent
Projector / Dispatcher
Draw → Finalize → Commit / Abort
Domain Session
```

“不重写”不是保护错误代码。某个具体 widget 内部如果大部分是错的，可以删除重做。
禁止重写的是上表这些**架构边界**。

---

## 2. 现成类型就是语言

Phase 0 **确认**下列类型，不发明替代品。实现批次只强化、改成家族形状、或删除消费者，
不平行新建。

| 概念 | 唯一类型 | 头文件 | 禁止再造 |
|------|----------|--------|----------|
| Widget / hit ID | `dgui::Id` | `engine/ui/dgui/dgui_id.h` | `uint32_t` / `uint64_t` / 字符串 hash 当新 ID 体系 |
| 本帧交互事实 | `dgui::InteractionResult` | `engine/ui/dgui/dgui_id.h` | 各 widget 私有 `struct Interaction` |
| 控件视觉态 | `dgui::ButtonInteractionState` | `engine/ui/dgui/dgui_widgets.h` | 第二套 Idle/Hover/Press 枚举 |
| 运行时样式 | `dgui::Style` + `dgui::Metrics` | `engine/ui/dgui/dgui_style.h` | `FoundationTokens` / `UiSpacingScale` / 第三套默认值表 |
| 样式解析 | `dgui::ResolveStyle()` | `engine/ui/dgui/dgui_style.h` | Theme 一套默认、Style 再写一套 |
| 颜色打包 | `dgui::Color` + `dgui::PackColor()` | `dgui_color.h` / `dgui_controls.h` | 各文件私有 pack |
| 语义色 / 字体 / 度量源 | `ui_theme::UiColorRole` / `UiFontRole` / `UiMetricRole` | `engine/ui/ui_theme/ui_theme_tokens.h` | 新的全局 token enum |
| 标准数值字段 | `editor_widgets::NumberField`；`dgui::NumberEdit` 处理点击/拖动/原生文字输入 | `duct_number_field.h`；Inspector 全部数值和颜色弹层 | Surface 自写数值手势或单位解析 |
| 标准下拉 | `editor_widgets::Select` | `duct_select.h` | Surface 手搓 Select / `DrawDropDownField` 再发明一份 trigger |
| 标准按钮 | 产品 recipe `editor_widgets::Button`（§2.1；按目录区域 kind 分皮）。`dgui::Button` 只是 ImGui-layout primitive，不是 canvas surface owner | `duct_button.h` / `dgui_widgets.h` | Surface 手搓标准 Button；为 canvas 再包一套 Compat overload |
| 标准 Checkbox | 产品视觉 recipe `DuctCheckbox`；Surface 保留整行命中和 typed intent | `duct_checkbox.h` | Inspector / Project Manager 各自用线段拼对勾或保留专属选中填色 |
| 标准搜索 | 产品 recipe `SearchField`（`editor_widgets`，canvas chrome + `dgui::TextInput`） | `duct_search_field.h`；零消费者 cursor `SearchBox` 已删除 | Surface 手搓 Search；重新引入 `SearchBox` 当 drop-in |
| 标准 Tab | 产品 recipe `Tab`（§2.1）。Workspace 拖拽/overflow 仍由 `WorkspaceTabStrip` 特化 | `duct_tab.h` | Surface 手搓普通 Tab；`DuctTabBarItemId`；Mega Tab；Dock tab |
| 标准面板头 | 产品 recipe `PanelHeader`（§2.1；`duct_panel_shell.h`）。Inspector / Workspace kind 保持现有像素 | `duct_panel_shell.h` | Surface 手搓普通 PanelHeader；把 Hierarchy Tab / Asset Toolbar 收进 Header |
| 标准密集行 | 产品 recipe `Row`（§2.1，canvas-rect）当前承载 Tree / Property / Log / Project Manager Project | `duct_row.h`；零消费者 cursor `DenseRow` 已删除 | 再做一个 UniversalRow；无产品消费者时先造 `Dense` kind |
| 标准卡片 | 产品 recipe `Card`（§2.1，canvas-rect）当前承载 Project Manager Template | `duct_card.h`；零消费者 cursor `dgui::Card` 与旧 `DuctProjectCard` 已删除 | 万能 Card；让 Card 拥有缩略图、标签或产品选择状态 |
| 标准命令菜单 | 产品 recipe `CommandMenu`；`PopupScope` 只做 overlay 宿主 | `duct_command_menu.h` | Surface 手搓命令菜单；`MenuItem` / `BeginMenu` 当产品 recipe；做成 Select |

事实链只有这一条：

```
authored ui_theme
        ↓
ResolveStyle()
        ↓
resolved Style / Metrics
        ↓
DGUI primitive / editor_widgets recipe
```

`UiMetricRole` 是 authored 源。`Metrics` 是 runtime 解析结果。
禁止第三套 “Foundation token 文件”。

### 2.1 产品家族 API 形状

`editor_surfaces` 消费的标准家族，公开 API **必须**是 `Select` 这一套，不是 ImGui cursor widget：

```
DuctXxx(const dgui::Context& context,
        dgui::Canvas& canvas,
        const DuctXxxDesc& desc) -> Result<DuctXxxResult>

struct DuctXxxDesc {
    dgui::Id id;
    dgui::Rect rect;
    /* 语义字段，不是 raw style */
};
```

现存正确样板：`engine/ui/editor_widgets/duct_select.h` 的 `Select`。

这不是“再造一套控件系统”。这是把已经在产品路径上工作的那一种调用形状写成唯一合同。

禁止：

- 重新引入 `dgui::SearchBox` / cursor 版 `Button` 当 canvas surface 的 drop-in owner
- 为同一家族同时提供 cursor overload 与 canvas overload（那是 Compat 双轨）
- 新增 `Dgui*EditDesc` 来承载这些产品 recipe（OVR-004）。产品 recipe 只进 `editor_widgets`
- 把 canvas Button / Search / Header 塞回 DGUI widget 级 API

仍走 ImGui cursor 的内部 primitive（`dgui::Button`、`dgui::TextInput`）可以留在
DGUI 层，供 modal / dialog 等已经是 ImGui layout 的 recipe **内部**使用。它们不是 canvas 页的
公开家族入口。若同一家族必须同时服务 canvas 页和 ImGui-layout recipe，公开 API 仍是
canvas + rect；ImGui-layout 调用方先得到明确 rect 再调，不另开第二套签名。

### 2.2 死 API / 错误形状

下列名字可以保留，但**当前实现不是 canvas 家族 owner**。对应家族 batch 必须把它改成 §2.1
形状并接上真实消费者，或删除该 API。禁止“先包一层以后再删”。

| 当前符号 | 基线事实 | 家族 batch 怎么处理 |
|----------|----------|---------------------|
| `PanelHeader` | canvas-rect §2.1；Inspector / Workspace kind。生产消费者：Inspector | 已改形状并接上消费者；零消费者 cursor `DuctEmptyState` 已在 UL-13 删除 |
| `Button` | canvas-rect §2.1；按目录区域 kind 分皮。生产消费者：PM / Asset / Console·Output / Workspace Empty / modal close | 已改形状并接上消费者。cursor `DuctTextButton` / `DuctIconButton` / `DuctToolButton` 已删除。`dgui::Button` 只服务 ImGui-layout recipe |
| `DuctCheckbox` | canvas-rect 纯视觉 recipe。生产消费者：Inspector / Project Manager | 已统一 18px inset、正式 check icon 与 indeterminate 状态；行交互仍由 Surface 拥有 |
| `dgui::SearchBox` | 已删除；产品 Search 走 `SearchField` | UL-13 已删除零消费者 API 与对应单测 |
| `Toolbar` / `ToolbarItem` | canvas-rect §2.1；生产消费者：Asset、Console/Output、Global/Context | Toolbar chrome、标准工具项和 Context segmented group 已迁；Settings / workspace Tab / Command Menu 保持各自家族 |
| `FeedbackBanner` | canvas-rect §2.1；正式 `EditorRenderPath` 消费 | UL-12 经用户批准登记为 Editor UI 帧恢复诊断 Banner；只拥有纯显示的恢复诊断内部视觉，不扩展为通用通知系统 |
| `DuctTabBarItemId`（`uint32_t`） | 已删除 | UL-5 已迁到 `dgui::Id` 并删除；禁止再引入 |

“合同点名了这个类型” ≠ “当前函数签名可以直接拿去迁 Hierarchy”。

---

## 3. Ownership

| 问题 | Owner | 不是 Owner |
|------|-------|------------|
| 颜色 / 字体 / 共享度量档位 | `ui_theme` | widget 局部 `constexpr`、surface 局部 style struct |
| 几何合法性、Inset / Center / Align、最小 Row/Column/Split | `dgui` layout | `editor_surfaces` 匿名 namespace、`*_utils.h` |
| 颜色 alpha / sRGB delta | `dgui_color` | 各文件 `WithAlpha` 拷贝（含 `editor-app`） |
| hit / hover / pressed / focused 事实 | `dgui` interaction（`InteractionResult`） | 每个控件自己读 native last-item |
| 标准控件视觉解释 | `editor_widgets` recipe（§2.1 形状） | surface、product |
| 页面组合、领域 Canvas、Intent | `editor_surfaces` | widget |
| 工作流、窗口行为、产品状态 | `editor-app` / framework / documents | widget、dgui |
| Dock topology / dock tab / dock host | 现有 dock owner（本计划冻结） | UL 批次 |
| 用户可见视觉语言 | 用户 + `control-catalog.md`（OVR-007） | agent 现场发明 |

一个概念只有一个 owner。迁移方便也不能形成第二套。

Canvas 的 `HitTarget` 命中受当前有效裁剪区约束；嵌套裁剪取交集，只有可见部分参与 hover 和按下，
交集为空时返回无交互，不报错。已经 active 的 capture 仍继续接收移动和释放，指针离开裁剪区不打断拖拽。
绘制裁剪行为不变。
命中裁剪矩形由 DGUI 现有的 Clip scope 记录持有，按绑定的 DrawList 隔离；同一 DrawList 的多个
Canvas 共享约束。End、析构及帧 Abort 沿现有 scope 生命周期移除记录，不读取 ImGui 私有裁剪栈。

重叠命中时，按下和 active 归先登记者；hover 不独占，未按下及释放时多个重叠区域可以同时报告 hover。
控件不应重叠；有意嵌套时内层先登记，外层同时显示 hover 高亮可以接受。不另设 hover 独占仲裁。

---

## 4. Widget 合同

### 4.1 Identity

所有新的或被本计划改到的 widget 使用 `dgui::Id`。

禁止在新代码或被改到的 API 上继续使用：

```
uint32_t itemId
uint64_t tabId
随机字符串 hash 当身份体系
```

存量 `uint32_t` / `uint64_t` 身份只允许在对应家族 batch 里一次性迁到 `dgui::Id` 后删除。
禁止长期双轨。`DuctTabBarItemId` 已在 UL-5 删除。

### 4.2 State

Widget **不拥有**产品状态。

调用者传入：

```
selected
expanded
enabled / disabled
value
dirty
```

Widget 只返回**本帧** `InteractionResult` 以及该控件需要的少量派生字段
（例如 `clickedActionId`）。禁止 widget 在 draw 阶段改写调用方 model。

### 4.3 Visual API

标准 widget 不再接受 raw style 大礼包：

```
background
hoverBackground
pressedBackground
border
text
textMuted
radius
padding
```

标准视觉由 Theme + Recipe 决定。调用者最多选择有限语义变体。
变体集合以 `control-catalog.md` 已裁定条目为准。目录没有的变体：停下问用户。
禁止因为“这个 panel 比较特殊”现场加颜色参数。

**一个家族不是一种像素皮。** 家族共享：交互事实、身份、chrome 文法、有限变体。
区域视觉 recipe 以目录为准。目录已登记的动作按钮区域族（Project Manager 主 surface、
PM modal footer、标准 dialog row、Asset Browser toolbar、Console/Output toolbar、
Workspace Empty、modal header 关闭钮）**禁止**收成同一种皮肤。

### 4.4 形状

Surface-facing 家族遵守 §2.1。被本计划改到的 widget 还必须遵守：

```
Desc in
Result<T> out
stable Id
explicit rect
explicit semantic state
不拥有业务状态
视觉走 theme / recipe
```

禁止为了“统一”发明万能 `DuctXxxDesc` 基类或 widget 继承树。
禁止兼容 overload、`Legacy*`、`*V3`、`Compat*`。
禁止用“或由 DGUI layout 分配的区域”当 canvas 页的公开入口——那会把错误的 cursor API 合法化。

错误 API 被替换后：

```
改所有消费者
→ 删除旧 API
→ 删除旧实现
→ 修改测试
→ 提交
```

新旧并存 = 该 batch 未完成。

---

## 5. 数字只分三类

看到数字只问一次，没有第四类。

| 类别 | 进哪 | 例子 | 不准进 |
|------|------|------|--------|
| A Foundation | `UiMetricRole` → `Metrics` | spacing 档、radius 档、stroke、标准 control / icon size | HierarchyHeaderHeight |
| B Recipe | 该标准组件的 desc / 内部 metric | Tab 的 indicator 厚度、Search 的 icon gap | 全局 Theme |
| C Product / Domain | 该产品 owner | Chrome 高度、StatusBar 高度、Timeline ruler、Graph pin、Thumbnail 比例、Console 36px 工具条、Asset 29px 工具条 | Foundation |

第一版 Foundation 只允许很少档位：

```
Spacing: 约 5–7
Radius:  约 3
Stroke:  约 2–3
Control: 约 2–3
Icon:    约 3
```

具体数值由用户视觉审查确定。Agent 不得自行把 36.0F / 29.0F / 27.0F 收成“新档位”。
档位不够：停下问。禁止几十档。

字号同样是 Foundation：文字只通过 `FontRole` 对应的 `FontBinding` 取得实际字号，surface 与
widget 不写 `kFontBody = 11` 一类本地字号，也不向 Canvas 传字号参数。半径、内距、间距若已有
`Metrics` 档（`radiusSm`、`padSm`、`gapSm` 等），从 `Style().metrics` 读取，不再复制同值常量。

`UiMetricRole::DockTabPadding` 在 Dock 解冻前不得被 UL 批次重新解释成普通 Tab padding。

PanelHeader 的高度不是 Foundation 档，也不是把所有“看起来像头”的条子收成 27px。
分类见 §7.1。

---

## 6. Canvas 规则

Canvas **不禁止**。禁止的是用 Canvas 重复实现已经存在的标准语言。

### 允许（领域绘制）

```
Viewport grid
Gizmo
Graph / node connection
Timeline / curve
Profiler graph
Selection overlay
该 surface 独有、控件目录未覆盖的视觉
```

### 禁止（标准 UI）

```
Surface 自己画标准 Button
Surface 自己画标准 SearchField
Surface 自己画标准 Select
Surface 自己画标准 Tab
Surface 自己画普通 PanelHeader
Surface 自己画普通 Toolbar chrome
Surface 自己画普通 Row chrome
Surface 自己画普通 Command Menu
Surface 自己画普通 Scrollbar
Product / Composer 自己画已有 Chrome button / Banner
```

判断句：

> 已有标准 UI 语言能表达，就必须使用标准组件；真正领域专有视觉才直接 Canvas。

拿不准时停下问，不要先画再解释。

### 禁止用“共享 surface 工具箱”绕过

下列名字一律禁止新增：

```
surface_utils.h
ui_common.h
v3_helpers.h
editor_surface_draw_utils.h
DrawContext 公共头
Fill / Stroke / Text 公共包装层
```

Surface 里的本地 `Fill` / `Stroke` / `DrawContext` 不是提取对象。
它们在对应 Surface migration batch 里删除，改为调用 widget 或直接使用
`Canvas` / `dgui_draw` 原语。提取它们会制造第五层。

---

## 7. 一个概念一份实现

| 概念 | 完成后只准剩 | 当前重复（基线事实，不是授权继续） |
|------|--------------|------------------------------------|
| `WithAlpha` | `dgui_color` 一处 | surface/widget 多份 + `editor_product_surface.cpp` |
| Rect 合法性 | `dgui_layout` 一处 | dgui/widget/surface 多份 + `editor_workspace_shell_layout.cpp`（已随 workspace ownership 收口删除，历史条目） + `editor_scene_intent_dispatcher.cpp` |
| Inset / Center / Align | `dgui_layout` | 各文件手算 `(h - size) * 0.5F` |
| 标准 Select | `Select` | `DrawDropDownField` 是未接通工作区展示字段，不是普通 Select。Settings 齿轮是目录特例 |
| 标准 Button 交互 + 视觉 | `Button`（§2.1，按目录区域 kind） | PM / dialog / Asset / Console·Output / Workspace Empty / modal close 已迁。ToolRail hit geometry 仍专用 |
| 标准 Checkbox 视觉 | `DuctCheckbox` | Inspector / Project Manager 已迁；两处局部线段对勾与 `CheckboxOnFill` 专属颜色已删除 |
| 标准 Search | `SearchField`（canvas + `TextInput`） | Hierarchy / Asset / PM / Console 工具条搜索 / Output Log 已迁。`SearchBox` 不是 owner |
| 标准 PanelHeader | `PanelHeader`（§2.1） | Inspector `DrawPanelChrome`。**不含** Hierarchy Tab、Console/Asset Toolbar、Work Tray strip |
| 标准 Toolbar | `Toolbar` + `ToolbarItem` canvas recipe | Asset 29px 条、Console/Output 工具条、Global / Context toolbar 的标准工具项已迁。Settings / workspace Tab / Command Menu 不属于本族 |
| Tab 视觉核心 | `editor_widgets::Tab`；`PaneTabStrip` 拥有 Pane strip；Workspace 特化只保留 drag/overflow/dirty/context menu | 已收口 Hierarchy 头、Work Tray tab strip、Pane tab strip、`WorkspaceTabStrip` 的 tab chrome。`duct_tab_bar` / `DuctTabBarItemId` 已删除 |
| 普通 Row chrome | `editor_widgets::Row` canvas foundation | Hierarchy / Inspector / Console / Output Log / PM Projects 已迁；零消费者 cursor `dgui::DenseRow` 已删除 |
| 标准 Card chrome | `editor_widgets::Card` canvas recipe | Project Manager Template 已迁；内容仍由 PM surface 持有 |
| Command Menu | `CommandMenu` canvas recipe | Editor `Window`、Asset Add、资产右键与 Workspace Tab 右键走目录文法 |
| Scrollbar | `editor_widgets::Scrollbar` canvas recipe | Console / Output Log / Inspector / Hierarchy / Asset Browser 已迁；区域 public kind 保持独立 |
| Raised / Inset relief | 批准的少量 recipe | workspace inset 已收口；Inspector 分组按目录 NumberField / Inspector 条目使用 26px 标题、无橙色条与 8px 组间距；pane relief 仍特化 |
| Chrome 基础 | 共享 button / title / inset，不是万能 Chrome | 4 个 chrome 文件 + `editor_product_surface` 手绘标题栏 |

Console 命令行 **不是** SearchField。它只共享更底层的 TextField / Input primitive。

Inspector 的 Transform / Vector / Asset / Enum 业务行继续存在。
禁止为了去重做 `UniversalRow`。

Tab 禁止 Mega Tab。共享视觉核心，拖拽 / close / overflow / dirty 分属特化。
`PaneTabStrip` 是正式 Workspace Pane strip 的当前消费者；它不拥有产品布局状态或 Dock
事务。

### 7.1 Lookalike 分类（禁止收错族）

| 当前绘制 | 位置 | 家族 | 不是 |
|----------|------|------|------|
| Hierarchy `DrawHeader`（Scene/Prefabs + more） | `editor_scene_hierarchy_surface.cpp` | **Tab** | PanelHeader |
| Console `DrawHeader`（toolbar 底板 fill） | `editor_console_surface.cpp` | **Toolbar** chrome | PanelHeader |
| Inspector `DrawPanelChrome`（标题 + more） | `editor_inspector_surface.cpp` | **PanelHeader**（`PanelHeader` Inspector kind） | Toolbar / Tab |
| Asset Browser 29px 条（Add/Import/Filter/Sort） | [editor_asset_browser_surface_toolbar.cpp](../../engine/ui/editor_surfaces/asset_browser/editor_asset_browser_surface_toolbar.cpp#L187) | **Toolbar**（目录已有 Asset toolbar 视觉族） | PanelHeader |
| Work Tray `DrawHeaderSurface` + tab strip | `editor_work_tray_surface.cpp`（已删除，历史条目） | Tab + 可选 PanelHeader 底板 | 万能 Header |
| Hierarchy / Asset Browser / PM `DrawSearch` | 各 surface | **SearchField**（`SearchField`） | Console 命令行 |
| PM project row / template card | `engine/ui/editor_surfaces/project_manager/project_manager_surface_controls_*.cpp` | **Row / Card**（区域 recipe） | PM surface 自绘标准 hit/chrome；万能 selectable item |
| Console 工具条搜索 / Output Log 搜索 | `editor_console_surface.cpp` / `editor_output_log_surface.cpp` | **SearchField**（WorkTray kind） | Console 命令行 |
| Console 命令输入 | `editor_console_surface.cpp` | TextField primitive | SearchField |
| `Select` 已迁调用 | PM / Asset Sort / Console Context / Output Channel / Inspector enum / Context Toolbar·Deck | **Select** | — |
| Settings 齿轮 / UI Scale popup | 同上 | 目录临时入口 | 普通 Select |
| Asset Filter | [Filter popup](../../engine/ui/editor_surfaces/asset_browser/editor_asset_browser_surface_toolbar.cpp#L383) | 目录 **命令型 Filter** | Select |
| Editor `Window` 菜单 | 产品 chrome | **Command Menu**（`CommandMenu`） | Select |
| Asset Add 菜单 | Asset Browser | **Command Menu**（`CommandMenu`） | Select / Filter |
| 资产右键菜单 | Asset Browser | **Command Menu**（`CommandMenu`） | Select / Filter |
| Workspace Tab 右键 | Workspace tab strip | **Command Menu**（`CommandMenu`） | Select |
| `Scrollbar` | Console / Output Log / Inspector | **Scrollbar** | native DGUI child scrollbar；Asset / Hierarchy 尚未批准的区域皮 |
| 多份 `DrawInsetSurface` | Deck / Material / Animation / Profiler / Console 命令行 | **Inset relief** | Inspector section-header relief（禁止扩散）；SearchField chrome 已进 `SearchField` |

Agent 不得把“有一条顶栏”当成 PanelHeader 家族。

### 7.2 家族卡最低集（UL-0 交付，批准前必须在本文）

视觉像素仍由 `control-catalog.md` 裁决。目录还没有完整条目的家族，**默认像素不变迁移**；
要统一外观必须先补目录。家族卡锁的是 owner、形状、消费者、禁区。

| 家族 | Owner | 形状 | 共享 | 变体 / 区域 recipe | 禁区 | Catalog |
|------|-------|------|------|---------------------|------|---------|
| Select | 现有 `Select` | 已是 §2.1 | trigger、chevron、popup、不可交互的section标题、option row、打开/取消不提交 | 普通 Select | 不得收 Filter / 命令菜单 / 未接通的展示字段 | 已裁定普通 Select |
| SearchField | `SearchField`（`duct_search_field.h`） | §2.1；内部用 `dgui::TextInput`，不用 `SearchBox` | inset/filled chrome、search icon、placeholder、focus 线 | Hierarchy / AssetBrowser / WorkTray / ProjectManager 保持各页现有像素直到用户批目录 | Console 命令行；mock 展示 search | 待补；本批默认像素不变 |
| PanelHeader | `PanelHeader`（`duct_panel_shell.h`） | §2.1 | 底板、标题、font、separator、Inspector more | Inspector / Workspace 保持现有像素直到用户批目录；高度是 recipe/product | Hierarchy Tab、Console/Asset Toolbar、Work Tray strip | 待补；本批默认像素不变 |
| Button | `Button`（`duct_button.h`） | §2.1 | 身份、本帧 interaction、disabled/selected、角色×后果映射 | **按目录已登记区域视觉族**，不是一种皮 | 不得把 PM 主按钮、modal footer、Asset toolbar、Console toolbar 画成同一皮肤；Global/Context chrome 与 ToolRail 不是本族 | 已裁定动作角色/后果与区域族 |
| Checkbox | `DuctCheckbox`（`duct_checkbox.h`） | canvas-rect 纯视觉 recipe | 18px inset、checked icon、indeterminate bar、DPI 对齐 | Inspector / Project Manager 共用；Surface 保留行命中与业务 intent | 不得局部手绘对勾、重新引入整块 Accent 填色或让控件拥有产品值 | 已裁定标准 Checkbox |
| Toolbar | `Toolbar` + `ToolbarItem` canvas recipe | §2.1 | 工具项几何、hover/selected、组内间距 | Asset / Console·Output / Global·Context 保持目录或既有像素 | 不是 PanelHeader，不是万能 Button；不收 Settings / workspace Tab / Command Menu | Asset/Console 工具条视觉已部分登记 |
| Tab | `Tab`（单 Tab chrome）+ `PaneTabStrip`（Pane strip） | §2.1 | height、padding、font、icon、hover/selected/pressed、clip；Pane strip 另拥有排列、省略、间距和命中 | Workspace 保留 drag/overflow/dirty；Hierarchy / Work Tray 是 Basic 消费者；Pane 使用正式 strip owner | Mega Tab；让 Tab 控件拥有产品布局状态 | Pane Tab 与 Tab Group Drag 已裁定 |
| Row | `Row`（`duct_row.h`） | §2.1 | row rect、primary action rect、hover/selected、交替底色、indent/action 边界 | Tree / Property / Log / ProjectManagerProject 已有默认产品消费者；Dense 仅在出现真实 canvas consumer 后准入 | UniversalRow；Inspector 业务行控件；把 `dgui::DenseRow` 当 canvas drop-in | PM Project 已裁定；其余默认像素不变 |
| Card | `Card`（`duct_card.h`） | §2.1 | card rect、整块 interaction、hover/selected chrome | ProjectManagerTemplate 保持目录登记的 PM 像素 | 万能 Card；业务内容、layout、选择状态；重新引入 cursor `dgui::Card` | 已裁定 PM Template 区域 recipe |
| Command Menu | `CommandMenu` canvas recipe | Editor `Window`、Asset Add、资产右键、Workspace Tab 右键 | popup shell、行高、hover、勾选槽、分隔线、group 子菜单；Ordinary 使用 `SurfaceChrome` 和160px最低外宽，Viewport 使用控件目录的半透明区域样式并与 SelectPopup 共源；行高亮以行矩形 vs 指针为准，不把被 child popup 挡住的 native `hovered` 当 chrome 事实 | Filter 仍是独立目录条目 | 不得做成 Select；不得再走 ImGui `MenuItem` | 已裁定 Editor 命令菜单 |
| Tooltip | `editor_widgets` 唯一 Tooltip recipe（由 ToolRail 私有实现提升） | 纯绘制；调用方传锚点矩形与内容 | 底板/边框、标题、右对齐快捷键、说明行、求宽与翻边 | ToolRail 固定尺寸与位置；CommandMenu 行右侧 | 不可命中、不拥有状态、不提交 intent；不得各消费者各留一份绘制 | 已裁定 2026-09-30 |
| Scrollbar | `Scrollbar`（`duct_scrollbar.h`） | §2.1 | gutter/track、thumb、hover、drag 后物理 offset | WorkTray / Inspector 保持既有非 overlay 像素；Asset / Hierarchy 延后 | 不得拥有 overflow/wheel/typed intent；不得做通用 overlay scrollbar 框架 | 已裁定两种区域 recipe |
| Relief | `duct_raised_surface` + 批准的 inset | recipe 内部常量 | 少量 inset/raised | Inspector section relief 专用 | Elevation 0–24、effect graph | 部分已在 CODEBASE_REALITY 写死 |

没有上表行的新家族：停下问，不要在实现 batch 里发明。

---

## 8. 命名禁令

计划文档可以说 “UI Language Convergence”。

生产代码、测试名、CMake target、public 类型 **永远禁止**：

```
V3
Legacy
Compat
NewXxx
OldXxx
V2ToV3
Deprecated 双轨 API
```

正确名字就是当前名字：

```
Style
DguiLayout
DguiControls
Button
DuctCheckbox
Select
CommandMenu
Tab
PanelHeader
SearchField
```

批次编号只存在于已归档的 `docs/archive/plans/ui-language-convergence-plan.md`，写作 `UL-0` … `UL-13`。
代码注释里不要写 “UL-3 layout engine”。

---

## 9. Dock 冻结

本计划不修复、不收编、不删除 Dock。下列路径默认只读：

```
engine/ui/dgui/dgui_dock_*.h
engine/ui/dgui/dgui_dock_*.cpp
engine/ui/dgui/dgui_scoped_dock_layout.h
engine/ui/dgui/dgui_scoped_dock_layout.cpp
engine/ui/editor_widgets/duct_dock_empty_state.h
engine/ui/editor_widgets/duct_dock_empty_state.cpp
editor-app/app/workspace/editor_scene_workspace_docking.h    # 已删除（workspace product ownership 收口）
editor-app/app/workspace/editor_scene_workspace_docking.cpp  # 已删除
editor-app/app/workspace/editor_dock_region.h                # 已删除
```

上述三个 editor-app 条目已随 workspace product ownership 删除，不再属于冻结范围；当前 pane /
workspace 合同见 `../architecture/04-editor/editor-workspace-runtime.md` 与
`../reference/editor-workspace/README.md`。

`duct_pane_tab_style.*` 与 `duct_pane_tab_strip.*` 属于当前产品 Pane Tab 路径，不属于冻结的
native Dock 拓扑。

唯一例外：某个冻结文件里的 `WithAlpha` / `IsFiniteRect` 局部拷贝，可在 `UL-1`
改成调用唯一 owner。除此之外改 Dock 文件 = 超出范围，停下。

---

## 10. 与既有冻结的关系

| 既有规则 | 本合同时效 |
|----------|------------|
| CV 计划“不做 DGUI / imgui_backend 替换” | 继续有效。本计划不是替换 host，不是重开 ImGui 隔离 |
| OVR-004 DGUI widget 级 API 冻结 | 继续有效。禁止新增 `Dgui*EditDesc` / `Dgui*NodeDesc`。允许在 `dgui_color` / `dgui_layout` / 既有 interaction 事实上做 primitive 收敛。产品 recipe 只进 `editor_widgets` |
| OVR-005 新模块准入 | 继续有效。本计划不得新增 engine 静态库 |
| OVR-007 视觉裁决权 | 继续有效。用户可见画法必须引用控件目录；目录没有的语义先问。像素不变迁移可以在家族卡写明“待补目录”后进行 |
| Track W / Dock 重做 | 独立问题。本计划不解冻 |

---

## 11. Agent 执行时必须停下的情况

出现下列任一情况，停止实现，向用户问一句具体问题：

1. 需要新的 Foundation 档位或新的颜色语义。
2. 需要新的标准控件家族，而本文 §7.2 没有对应家族卡。
3. 无法判断一段绘制是标准 UI 还是领域 UI。
4. 正确收敛会改变用户可见外观，且目录没有批准该外观（像素不变迁移除外）。
5. 看起来必须改 §9 冻结的 Dock 文件（除 UL-1 的 helper 替换）。
6. 看起来必须新增 `Dgui*EditDesc` 或新的 engine 库。
7. 两个现成 owner 都像对的，合同没写死。
8. 准备把 cursor 版 `SearchBox` / `Button` 当 drop-in 塞进 canvas surface。
9. 准备把 Hierarchy 头、Asset 29px 条、Console 工具条收进同一个 PanelHeader。
10. 准备把目录已登记的区域按钮视觉族抹成一种皮。
11. ~~无法判断 `DrawDropDownField` 是展示字段还是未接通的 Select。~~ 2026-08-14 已裁定：展示字段。

禁止用“先做一个适配层以后再删”继续推进。

---

## 12. 批准栏

```
Status: approved
Approved by: user
Approved date: 2026-08-13
Approved commit: 54a4dac88ceffbc616977e4bc3d4a34683a34545
```

以上由用户 2026-08-13 书面同意后记录。Agent 不得在没有新的用户批准时改写本栏。
批准意味着 §2.1、§7.1、§7.2 一并生效。缺这三节的旧合同文本不得当批准依据。

## Inspector 数值字段与版式

用户已批准 I1（当前修复之后、B11 之前）。具体交互和尺寸的唯一来源为
[NumberField / Inspector](../reference/editor-ui/control-catalog.md#numberfield点击输入横拖调值)。
本次允许补充 DGUI 的 NumberEdit primitive，消费点是全部 Inspector 数值字段与 ColorPicker；不新增 UI 库或主题 token。

- NumberField 是 canvas-rect recipe，DGUI 只承担输入状态、严格十进制解析与原生文字编辑。
- Inspector 展示允许 NaN/±Inf，按目录显示警告文字；非有限值不能拖动，只能以有限文字输入修复。
  旋转和颜色的修复初值、取消与 Undo 合同见同一目录，不扩大提交数据域。
- Shift 只影响之后的位移；Ctrl 从未吸附的 raw 派生显示/提交值，松开恢复 raw，再钳制。不得反向写回吸附误差。
- Body 正文字号贯穿数值、颜色弹层的 Original/Current 与通道标签；米前留空格、度不留空格。
- Inspector 不再自写整数/浮点/向量拖动或轴色竖条。label/value 边界复用 CompactDivider 凹槽线；
  分组标题复用 InspectorSectionHeader 的凸起底板、外阴影与内缘高光，尺寸与留白按目录，不恢复橙色竖条。只读状态不是输入框。
- 身份区非交互状态不伪装成 Select：Editable 隐藏，Read only / Has unknown components 为 TextSecondary 纯文字。
- 交付按 Vulkan、D3D12 真实 Editor 截图和实际 Inspector 操作核对；样稿、单测和构建不替代视觉证据。
