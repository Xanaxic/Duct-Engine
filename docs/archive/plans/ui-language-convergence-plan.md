# UI Language Convergence Plan

> Status: active macro plan；**UL-0 已批准（2026-08-13）**
> 立项日期：2026-08-13
> 修订：2026-08-17（UL-12 editor-app composition 收敛完成；自动化与人工验收通过）
> 事实基线：`codex/editor-ui-preview@cdbd655b`
> Batch 前缀：`UL`（UI Language）
> 语言：中文
> 合同：[`docs/engineering/ui-language-contract.md`](../../engineering/ui-language-contract.md)
> 视觉裁决：[`docs/reference/editor-ui/control-catalog.md`](../../reference/editor-ui/control-catalog.md)
> 行数口径：原始行数（`@(Get-Content).Count`）。不要用 `Measure-Object -Line`。
>
> **生产代码禁止出现 `V3` / `Legacy` / `Compat` / `NewXxx`。**
> 本文件里的 `UL-n` 只是计划编号。

---

## 0. 一句话目标

停止扩张 Editor UI。在不替换 DGUI host、不重开 ImGui 隔离、不解冻 Dock 的前提下，
把已经正确的架构留下，把已经发散的表达层收敛成一套**家族语言**。
相似像素不是同一个家族；没有家族卡时每个页面只能当独立插画。

最终验收不是“功能完成”，而是：

```
标准 UI 不允许重复发明
领域 UI 仍然可以直接绘制
Legacy = 0
Compat = 0
old/new 双轨 = 0
```

### 0.1 本计划不是什么

- **不是** DGUI V3，不是第三套 UI。
- **不是** 替换 ImGui / 重写 `imgui_backend` / 重写 `DguiRuntime`。
- **不是** Dock 重做。本地已撤的 Dock 继续视为独立问题。
- **不是** Flexbox / CSS / retained tree / 通用 effect engine。
- **不是** 把所有数字扔进 Theme。
- **不是** 重写 Hierarchy / Inspector / Animation 业务。
- **不是** 把所有顶栏收成一个 PanelHeader，也不是把所有按钮收成一种皮。
- **不是** 把 ImGui cursor 版死 API（当前 `SearchBox` / `DuctToolbar`）当 canvas drop-in。

### 0.2 与既有计划的关系

| 计划 | 关系 |
|------|------|
| OVR-004 | 继续禁止新增 `Dgui*EditDesc`。产品 recipe 只进 `editor_widgets`。本计划强化现有 DGUI primitive / editor_widgets recipe，不替换 host |
| OVR-007 | 用户可见画法必须引用控件目录。目录没有的语义先问用户 |
| Delete / Dock / Splash | 本计划不提前做 Hierarchy Delete，不解冻 Dock，不接盘 Splash 人工验收或 multi-viewport 产品开关 |

---

## 1. 已验证的仓库事实

以下数字均在 `cdbd655b` 用原始行数与全仓搜索核实。**不要用过期审计散文覆盖这些数字。**
实现前若 HEAD 已变，先重跑对应搜索，把清单写进该 batch 的 PR，再改代码。

### 1.1 层规模

| 目录 | 文件 | 原始行 |
|------|------|--------|
| `engine/ui/editor_surfaces` | 88 | 24912 |
| `engine/ui/dgui` | 49 | 11851 |
| `engine/ui/editor_widgets` | 59 | 6779 |
| `engine/ui/editor_framework` | 42 | 5019 |
| `engine/ui/ui_theme` | 4 | 863 |
| `engine/ui/editor_panels` | 0 | 0 |

### 1.2 重复 helper（UL-1 冻结清单）

`WithAlpha(` 局部**定义**，必须收到 `dgui_color`。实现前重搜；基线至少这些文件：

```
engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp
engine/ui/editor_surfaces/editor_asset_browser_surface.cpp
engine/ui/editor_surfaces/editor_console_surface.cpp
engine/ui/editor_surfaces/editor_context_toolbar_surface.cpp
engine/ui/editor_surfaces/editor_global_toolbar_surface.cpp
engine/ui/editor_surfaces/editor_inspector_surface.cpp
engine/ui/editor_surfaces/editor_material_workspace_surface.cpp
engine/ui/editor_surfaces/editor_output_log_surface.cpp
engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp
engine/ui/editor_surfaces/editor_scene_context_deck_surface.cpp
engine/ui/editor_surfaces/editor_scene_hierarchy_surface.cpp
engine/ui/editor_surfaces/editor_scene_viewport_surface.cpp
engine/ui/editor_surfaces/editor_status_bar_surface.cpp
engine/ui/editor_surfaces/editor_work_tray_surface.cpp
engine/ui/editor_widgets/duct_inspector_section_header.cpp
editor-app/app/product/editor_product_surface.cpp
```

`IsFiniteRect` / `IsFiniteNonEmpty` 局部定义，必须收到 `dgui_layout`。基线至少这些文件：

```
engine/ui/dgui/dgui_draw.cpp                  （匿名 namespace，可上提为唯一实现）
engine/ui/dgui/dgui_frame.cpp
engine/ui/editor_framework/editor_chrome_controller.cpp
engine/ui/editor_surfaces/editor_animation_workspace_surface.cpp
engine/ui/editor_surfaces/editor_inspector_surface.cpp
engine/ui/editor_surfaces/editor_material_workspace_surface.cpp
engine/ui/editor_surfaces/editor_profiler_workspace_surface.cpp
engine/ui/editor_surfaces/editor_surface_availability.cpp
engine/ui/editor_surfaces/editor_work_tray_layout.cpp
engine/ui/editor_widgets/duct_dock_empty_state.cpp
engine/ui/editor_widgets/duct_dock_tab_style.cpp
engine/ui/editor_widgets/duct_inspector_section_header.cpp
engine/ui/editor_widgets/duct_pane_surface.cpp
engine/ui/editor_widgets/duct_structured_modal.cpp
engine/ui/editor_widgets/duct_workspace_tab_strip.cpp
editor-app/app/workspace/editor_workspace_shell_layout.cpp
editor-app/app/product/dispatch/editor_scene_intent_dispatcher.cpp
```

`struct DrawContext` 局部定义 12 处（含 `project_manager_surface_internal.h`）。
**不要**把它们提取成公共头。它们在 UL-10 / UL-11 随 Surface 迁移删除。

UL-1 Done 是全仓局部定义 = 1，不是“只改 §1.2 点名的 engine/ui 文件”。
`editor-app` 的 helper 拷贝必须收口。Dock 冻结文件仍只允许这一类替换。

### 1.3 同类多实现（后续家族 batch 冻结清单）

| 概念 | 并存实现 | 共享代码 |
|------|----------|----------|
| Select | `DuctSelect` 已有真实消费者。`DrawDropDownField` 是未接通工作区的展示字段（产品路径画 Unavailable），不是普通 Select。Debug Configuration / Settings 齿轮是目录特例 | `DuctSelect` 路径已共享；手绘普通 Select 为零 |
| Tab | `DuctTab`（§2.1）；`DuctWorkspaceTabStrip` 只保留 drag/overflow/context；Hierarchy / Work Tray 已消费 Basic。`duct_tab_bar` / `DuctTabBarItemId` 已删除。`duct_dock_tab_style` 冻结 | Hierarchy / Work Tray / Workspace 标准 tab chrome |
| Chrome | `duct_shell_chrome` / `duct_window_chrome` / `duct_secondary_window_chrome` / `duct_viewport_chrome`；`editor_product_surface` 手绘标题栏 | 零 |
| Button 交互 | `DuctButton`（§2.1，按目录区域 kind）；`dgui::Button` 只服务 ImGui-layout recipe。ToolRail hit geometry 仍专用 | 区域皮一份；hover/press 走 `DguiButtonInteractionState` |
| PanelHeader | `DuctPanelHeader`（§2.1）；Inspector / Material / Animation / Profiler 已迁。Hierarchy 头、Console/Asset 顶栏、Work Tray strip 不是 PanelHeader | 底板 + 标题；Inspector 另有 more 图标 |
| Toolbar | Asset 29px 条；Console/Output 工具条；Global / Context toolbar；`DuctToolbar` 生产调用 = 0 | 零 |
| Search | `DuctSearchField`（§2.1）；Hierarchy / Asset / PM / Console 工具条搜索 / Output Log 已迁。Console 命令行不是 SearchField。`dgui::SearchBox` 无产品消费者 | Hierarchy / Asset / PM / Work Tray 标准 search chrome |
| Command Menu | Editor `Window` 已走目录 recipe；Asset Add 已迁入同一文法（2026-08-15） | 一份文法 |
| Scrollbar | `DuctScrollbar` 已收口 Console / Output Log / Inspector / Hierarchy / Asset Browser；区域 kind 保持独立 | 一个 canvas owner |
| Relief | workspace inset / raised 已收口；Inspector section header 与 pane relief 是有意特化 | 批准的少量 recipe |

分类以合同 §7.1 为准。Hierarchy 头不是 PanelHeader。Asset 29px 条不是 PanelHeader。

### 1.4 现成正确类型（禁止平行新建）

见合同 §2 / §2.1。这里只重复最容易被 agent 再造或用错的：

- `dgui::DguiId`
- `dgui::DguiInteractionResult`
- `dgui::DguiButtonInteractionState`
- `dgui::DguiStyle` / `dgui::DguiMetrics` / `ResolveDguiStyle()`
- 产品家族公开形状：`DuctSelect`、`DuctTab`、`DuctSearchField`、`DuctPanelHeader`、`DuctButton`（`context + canvas + rect + DguiId`）
- 禁止把 `dgui::SearchBox` / cursor `DuctButton` 当 canvas owner

### 1.5 Dock 只读清单

见合同 §9。UL 批次不得把这些文件算进 Tab / Chrome / Surface 消费者，
除非 UL-1 替换其中的 `WithAlpha` / `IsFiniteRect` 拷贝。

---

## 2. 不可违反的执行法

合同里的原则全部有效。下面是给 agent 的操作法，违反任一条 = 该 batch 失败。

### 2.1 每批只做一个主题

```
1. 读合同 + 本计划对应 UL 节
2. 按本节冻结清单重搜，列出当前重复实现
3. 指定唯一 owner（合同已点名的类型/文件；若当前是死 API / cursor API，本批必须改成合同 §2.1 形状）
4. 强化该 owner，或按合同 §2.2 改形状 / 删除
5. 迁移本批全部**分类正确**的消费者（合同 §7.1）
6. 删除旧实现和旧 API
7. 删除因此失效的测试/文档
8. 构建 + 相关测试
9. 100/125/150% 视觉抽查（用户可见变更必须做）
10. STOP
```

禁止“下一批顺便也做了”。
禁止把 Tab / Toolbar 消费者写进 PanelHeader 提交。

### 2.2 完成条件（默认失败）

出现任一项，默认 **未完成**：

- 新 API + 旧 API 并存
- 新 helper + 旧 helper 仍有消费者
- `Legacy*` / `Compat*` / `*V3` / 兼容 overload
- 本批冻结清单上仍有局部拷贝
- 为了迁移动了合同 §9 的 Dock 文件（UL-1 helper 替换除外）
- 提交里混了两个 UL 主题
- 把 cursor 死 API 当 canvas drop-in，或为同一家族留了 cursor/canvas 双签名
- 把合同 §7.1 标明“不是这一族”的绘制收进本族
- 把目录已登记的区域按钮视觉族抹成一种皮

### 2.3 提交规模红线

正常：

```
5–15 个文件
大约几百到 1500 行生产代码
一个明确主题
```

立刻停，不要“做完”：

```
40+ 文件
5000+ 行
Button + Layout + Chrome + Surface 一起改
```

UL-10 / UL-11 按 **一个 surface 一个提交** 拆，不要一次收 8 个页面。

### 2.4 禁止新增的东西

```
新的 engine 静态库
surface_utils.h / ui_common.h / v3_helpers.h
FoundationTokens 新文件
Flex / Grid / constraint / retained layout tree
UniversalRow / MegaTab / 万能 Chrome / 万能 PanelHeader
Dgui*EditDesc / Dgui*NodeDesc
第二套 ID 体系
第二套 Interaction 结构
SearchBox 包装成 DuctSearchField
```

### 2.5 视觉不变是默认值

helper 收敛、metric 映射、API 改名，默认用户可见像素不变。
若收敛必然改变外观：停下，引用 `control-catalog.md` 问用户。
禁止“先改成统一的，看起来差不多就行”。
禁止把目录已登记的区域按钮视觉族抹成一种皮。

---

## 3. 批次总表

| ID | 主题 | 写代码？ | 依赖 |
|----|------|----------|------|
| UL-0 | 合同批准（含 §2.1 / §7.1 / §7.2） | 否 | 用户签字 |
| UL-1 | 几何 / 颜色重复删除 | 是 | UL-0 |
| UL-2 | Foundation metric 收到现有 `DguiMetrics` | 是 | UL-1 |
| UL-3 | Interaction 收到现有 `DguiInteractionResult` | 是 | UL-1 |
| UL-4 | 家族 A：Select → SearchField → PanelHeader → Button → Toolbar / Command Menu | 是 | UL-2, UL-3 |
| UL-5 | Tab shared core（含 Hierarchy 头） | 是 | UL-4 |
| UL-6 | Row foundation（canvas-rect） | 是 | UL-4 |
| UL-7 | Raised / Inset / Relief + Scrollbar | 是 | UL-2 |
| UL-8 | Chrome foundation | 是 | UL-3, UL-4 |
| UL-9 | 最小 Layout（仅当前面仍痛） | post-UL-10 复评后窄版 Column 已落地 | UL-4 之后评估 |
| UL-10 | Surface A：Hierarchy / Console / Asset Browser | 是 | UL-4..UL-6；UL-9 后置复评 |
| UL-11 | Surface B：其余 | 是 | UL-10 |
| UL-12 | editor-app 组合层 | 是 | UL-8, UL-11 |
| UL-13 | 删垃圾 + 门禁 | 是 | UL-12 |

UL-4 必须按上表箭头顺序提交，每个提交只含一个家族。
**第一个家族提交是 Select**（唯一已闭环的族，用来证明方法），不是 Button，也不是把所有顶栏收进 Header。

UL-9 默认后置。缺的不是 `column.Take()`，是同一套 Header / Search / Row 被画了十几遍。
组件家族落地并完成 UL-10 后复评，当前只准入窄版 `Column`：它由尚未接入正式产品入口的
`BuildEditorWorkspaceHostSurfaceLayout` 消费，用于 tab strip / content 的纯 Rect 纵向切片。
该 Host/Column cluster 是 planned/test-only foundation，不得再称 real product consumer；保留或删除
需要单独产品裁决。
Row、Split、Overlay、Grid、Wrap、Flex 等其他候选 API 没有当期消费者，不准入；本状态不表示
全套 layout 完成。

---

## 4. UL-0 — 合同

**只写规范，不写运行代码。**

交付：

- 本文
- [`docs/engineering/ui-language-contract.md`](../../engineering/ui-language-contract.md)
  （必须含 §2.1 家族 API 形状、§7.1 lookalike 分类、§7.2 家族卡）
- 用户把合同 Status 改成 `approved` 并填写批准栏

没有 §2.1 / §7.1 / §7.2 不得批准。Agent 在批准前开始 UL-1 = 违规。

---

## 5. UL-1 — 几何 / 颜色重复删除

最低风险机械重构。视觉必须不变。

### Owner

| 符号 | 放哪 | 不准放哪 |
|------|------|----------|
| `WithAlpha` | `engine/ui/dgui/dgui_color.h` | `surface_utils.h` |
| `IsFiniteRect` / `IsFiniteNonEmptyRect` | `engine/ui/dgui/dgui_layout.h` | 各文件匿名 namespace |
| `InsetRect` / `CenterInRect` / `AlignInRect` | `engine/ui/dgui/dgui_layout.h` | widget 私有 |

`dgui_draw.cpp` 里已有匿名 `IsFiniteRect`。UL-1 把它变成 `dgui_layout` 的唯一 public 实现，
`dgui_draw.cpp` 改为调用它。不要留两份。

### 做法

1. 重搜 `WithAlpha(` 与 `IsFiniteRect|IsFiniteNonEmpty`，对照 §1.2。
2. 在现有头文件加入唯一实现。
3. 清单上每个文件改为调用唯一实现，删除局部函数。
4. Dock 冻结文件只允许这一类替换。
5. 全仓再搜一次：局部定义必须为 0。

### Done

```
WithAlpha 定义 = 1（含 editor-app）
IsFiniteRect 定义 = 1（含 editor-app）
Inset / Center / Align 定义各 = 1
§1.2 清单文件不再有局部拷贝；全仓重搜无漏网定义
像素不变
无新目录、无新库
```

### 不准做

- 不改 widget 视觉
- 不引入 Layout 语言
- 不提取 `DrawContext` / `Fill` / `Stroke`
- 不改 `DuctToolRail` 交互（那是 UL-3 / UL-4）

---

## 6. UL-2 — Foundation metric 收敛

解决 widget 里到处是 `4 / 6 / 8 / 12 / 22 / 26`，以及
`kToolbarHeight` 在 Console 是 36、在 Asset Browser 是 29 这种打架。

### 先 inventory，再改数

PR 必须先列出：

```
UiMetricRole 现有 9 档
DguiMetrics 现有字段
被改文件里的局部 constexpr 度量
```

然后决定每个数字进合同 §5 的 A / B / C。拿不准就问，不要新开档位。

### Inventory（2026-08-13）

`UiMetricRole` 1x authored（`MakeEditorGraphiteSource`）：

| Role | 1x |
|------|----|
| PanelPadding | 16 |
| ItemSpacing | 8 |
| SectionSpacing | 12 |
| ToolbarPadding | 8 |
| ControlHeight | 32 |
| RowHeight | 40 |
| DockTabPadding | 8（Dock 冻结，不得重解释） |
| BorderRadius | 4 |
| BorderWidth | 1 |

`ResolveDguiStyle()` → `DguiMetrics`（1x）：

| Field | 公式 | 1x |
|-------|------|----|
| grid / padSm / gapSm | ItemSpacing | 8 |
| padXs / gapXs | grid × 0.5 | 4 |
| padMd | PanelPadding | 16 |
| padLg / padXl | PanelPadding + n×grid | 24 / 32 |
| gapMd | **SectionSpacing** | 12 |
| radiusXs/Sm/Md/Lg | BorderRadius × 0.5 / 1 / 2 / 3 | 2 / 4 / 8 / 12 |
| border | BorderWidth | 1 |
| controlHeight / rowHeight | **ControlHeight** / **RowHeight** | 32 / 40 |
| toolbarHeight | RowHeight + 2×ToolbarPadding | 56 |

用户视觉批准（2026-08-13）：`controlHeight` 读 32；`gapMd` 读 12；canvas 面板圆角 4（对齐 `BorderRadius` / `radiusSm`）。`6` 保持 Recipe，不升 Foundation。

分类（不得抹平）：

| 数字 / 概念 | 类 | 处理 |
|-------------|----|------|
| 已等于 `DguiMetrics` 的 4 / 8 / 2 / 1（已有 `Style()` 的路径） | A | 改读取路径 |
| `controlHeight` 读 authored `ControlHeight` 32 | A | 用户已批准 |
| `gapMd` 读 authored `SectionSpacing` 12 | A | 用户已批准；产品路径暂无消费者 |
| canvas `kPanelRounding` = 4（对齐 theme `BorderRadius`） | A | 用户已批准 |
| 6（modal / scrollbar rounding） | B Recipe | 用户已批准：不升 Foundation |
| 22 / 26 dense control / row | B/C | 留下，不折进 32/40 |
| Console 36 / Asset 29 / Output 38 工具条 | C | 留下 |
| Inspector header 27、Hierarchy search 22 | C / recipe | 留下 |
| DockTabPadding、ToolRail / PaneSurface / TabStrip 私有表 | B / 冻结 | 留下 |
| Command Menu 紧凑行高 24 | B recipe | 留下 |

本批实际改动：锁住映射测试；Command Menu padding/rounding/border 改读 `DguiMetrics`；`controlHeight=32`、`gapMd=12`、面板圆角 4 已视觉批准。不平均工具条，不新建 `FoundationTokens`。

### 唯一事实链

```
authored ui_theme
    → ResolveDguiStyle()
    → DguiStyle.metrics
```

禁止 Theme 一套默认、`DguiMetrics` 再手写一套。
禁止新建 `FoundationTokens`。

`UiMetricRole` 可以在本批按合同 §5 收成很少档位，并映射进现有 `DguiMetrics`。
具体像素值必须经用户视觉审查。Agent 不得自行“取平均”。

### 明确不准进 Foundation

```
HierarchyHeaderHeight
ConsoleToolbarHeight
InspectorRowInset
AssetBrowserSearchPadding
DockTabPadding 的重新解释
```

### Done

- 被点名的共享数字走 `DguiMetrics`
- 无第三套默认值表
- 产品 / 领域几何仍留在原 owner
- 视觉审查通过（2026-08-13）：`controlHeight=32`，`gapMd=12`，面板圆角 4；`6` 保持 Recipe

---

## 7. UL-3 — Interaction 收口

统一本帧事实，不是新状态机，不保存跨帧状态。

### Owner

- 事实：`dgui::DguiInteractionResult`
- 视觉解释优先级：`dgui::DguiButtonInteractionState`
  （Disabled > Pressed > Hovered > Selected > Idle）

`duct_button.cpp` 里的 `DuctButtonInteractionState` 若与 DGUI 枚举重复，
本批或 UL-4 删掉包装，直接用 DGUI 类型。禁止再造第三套。

### 特别处理 ToolRail

- hit geometry 可以保持专用
- hover / pressed **事实**必须来自标准 interaction
- hover / pressed **视觉**不得再有第二套颜色规则

### Done

- 本批点名的 button-like 路径共用同一套事实类型
- `duct_tool_rail` 不再私有一套 hover/press 语义
- 没有新的 `ResolveInteractionState` 框架文件，除非它只是对现有 DGUI 函数的薄封装且马上被唯一使用

### 不准做

- 不重写 ToolRail 布局
- 不统一全部 widget 函数签名（那是各家族 batch）
- 不上 Layout

本批（2026-08-13）：删除 `DuctButtonInteractionState`；`DuctButton` / Toolbar 改用
`DguiButtonInteractionState`；公开 `ResolveDguiButtonInteractionState()`；`DuctToolRail`
hover/press 不再接受调用方颜色表，改由该状态 + `DguiStyle`（`CardHover` / `Inset`）解释。
Canvas surface 里的局部 `struct Interaction` 留给 UL-10/11，不在本批抹平。

视觉审查（2026-08-13）：用户确认 ToolRail / button-like 收口没有看出问题。锁定。

---

## 8. UL-4 — 家族 A（按提交顺序，一个家族一个提交）

这是第一批产品家族。**禁止**一次提交里混两个家族。
**禁止**把 Hierarchy 头 / Asset 29px 条 / Console 工具条写进 PanelHeader。

Surface-facing API 必须是合同 §2.1（`DuctSelect` 形状）。
目录还没有完整视觉条目的家族：默认像素不变；要改外观先问。

### 状态（2026-08-15）

UL-4 全部提交结案：Select / SearchField / PanelHeader / Button（2026-08-14）、Toolbar（2026-08-14）、
Command Menu（Asset Add 迁入，2026-08-15，见提交 5 状态节）。UL-4 关闭，下一批 UL-6（UL-5 已于
2026-08-13/14 先行完成并锁定视觉）。

### 状态（2026-08-14）

用户在 UL-3 视觉确认后先做了 UL-5，再回来做 UL-4。Select / SearchField / PanelHeader 已结案。本提交只做 Button。

**提交 1 — Select：Done（2026-08-14）**

重搜后普通下拉已经全部走 `DuctSelect`（PM Sort/Settings、Asset Sort、Console Context、Output Channel、Inspector enum、Context Toolbar Grid/Angle、Context Deck choices）。无漏网 trigger/popup 可迁。

目录特例未动：Debug Configuration、Settings/UI Scale、Asset Filter、Window 菜单、主 chrome Project。

`DrawDropDownField`（Material Domain/Blend/Type、Animation Clip/Rig/Interpolation、Profiler Target/Window）：产品路径上 Materials / Animation / Profiler 画 Unavailable，这些格子只存在于无产品调用的 mock workspace surface。用户裁定保持展示字段，不接通成 `DuctSelect`。Inspector 枚举已是 `DuctSelect`，合同旧写法“Inspector DrawDropDownField”已过时。

**提交 2 — SearchField：Done（2026-08-14）**

**提交 3 — PanelHeader：Done（2026-08-14）**

**提交 4 — Button：Done（2026-08-14）**

### 提交 1 — Select（方法验证，必须先做）

Owner：现有 `editor_widgets::DuctSelect`。已经是正确形状，已有真实消费者。

本提交只收普通 Select 漏网，并遵守目录特例：

```
迁入（若仍手绘普通 trigger/popup）：
  无 DuctSelect、但语义是普通下拉的调用点（重搜后贴进 PR）

保持目录特例，不得收成普通 Select：
  Debug Configuration
  Settings 齿轮 / UI Scale popup
  Asset Filter
  Editor Window 命令菜单
  主 chrome Project trigger（工作流未裁定）

停下问：
  Inspector / Material / Animation / Profiler 的 DrawDropDownField（只绘、无命中）
```

Done：普通 Select 标准路径只剩 `DuctSelect`；特例仍按目录；没有 Mega Select。
`DrawDropDownField` 已裁定为展示字段（见上）。

### 提交 2 — SearchField

Owner：`editor_widgets::DuctSearchField`，**新建或在现有头文件落地唯一 canvas recipe**。
内部：canvas chrome + `dgui::TextInput`。
**不是** `dgui::SearchBox` 的包装。不要叫 `DuctSearchFieldV3`。

必须迁入：

```
Hierarchy filter
Asset Browser search
Project Manager search
Console toolbar search（过滤 transcript，不是命令行）
Output Log search
```

Console 命令行 **不是** SearchField。只允许共享 TextField / Input primitive。

Material / Profiler mock 工作区里只绘、无命中的 search chrome 与 `DrawDropDownField` 同类：产品路径不画这些页，保持展示字段，不接通成 `DuctSearchField`。

`SearchBox` 若无产品消费者，本提交或 UL-13 删除，不要留“将来用”。
本提交核实：`dgui::SearchBox` 只有 `tests/unit/dgui/test_dgui_widgets.cpp` 调用，生产路径为零。删除留给 UL-13，避免本家族提交混进 DGUI widget 删除。

目录 Search 条目待补：kinds 保持现有区域像素（Hierarchy / AssetBrowser / WorkTray / ProjectManager），不要平均成一种皮。

Done：标准 Search 路径只剩 `DuctSearchField`；Console 命令行仍是 TextField；mock 展示 search 未接通；`SearchBox` 无产品消费者，删除留给 UL-13。

### 提交 3 — PanelHeader

Owner：`DuctPanelHeader`。先把它改成 §2.1 形状（或删除 cursor 实现后在同头文件写出唯一 canvas 实现），
再迁**真正的**面板头。不要新建 `duct_panel_header.h`。

只迁合同 §7.1 标为 PanelHeader 的：

```
Inspector DrawPanelChrome
Material / Animation / Profiler DrawPanelHeaderSurface（底板 + 标题，若有）
```

**不准迁：**

```
Hierarchy DrawHeader          → UL-5 Tab
Console DrawHeader            → 本批后续 Toolbar
Asset Browser 29px 条         → Toolbar
Work Tray tab strip           → UL-5 Tab
```

若改形状后视觉与产品面板头不一致：停下问。禁止偷偷改外观，禁止再写一个“真正的” header。

目录 PanelHeader 条目待补：Inspector / Workspace kinds 保持现有像素（共享 toolbar 底板 + rounding 4 + shadow 线；Inspector 另绘 more；Workspace 标题可选）。Deck collapse chevron 和 viewport toolbar 上的多段正文仍留在 surface。

Work Tray `DrawHeaderSurface` 未迁（合同：Tab + 可选底板；tab strip 已是 Tab）。`DuctEmptyState` 仍是同文件里的 cursor API，不是本家族。

Done：标准 PanelHeader 路径只剩 canvas `DuctPanelHeader`；Inspector / Material / Animation / Profiler 已迁；Hierarchy / Console / Asset / Work Tray 未收进 Header。

视觉审查（2026-08-14）：用户确认 Inspector 顶栏（`CONTEXT INSPECTOR` + more）没有看出问题。锁定。Materials / Animation / Profiler 产品路径仍画 Unavailable，未作为本批像素验收面。

### 提交 4 — Button

Owner：`editor_widgets::DuctButton`（`duct_button.h`，§2.1）。按目录区域 kind 分皮，不是一种按钮。
`dgui::Button` / `IconButton` 只做 ImGui-layout primitive，供 dialog row / EmptyState / Toolbar 内部使用。不新增 `Dgui*EditDesc`。
已删除 cursor `DuctTextButton` / `DuctIconButton` / `DuctToolButton`。

收进去：interaction、state 解释、icon/text 对齐、padding、disabled、动作角色×后果映射。

视觉必须走目录已登记的**区域视觉族**，不是一种皮：

```
Project Manager 主 surface
PM modal footer
标准 dialog button row
Asset Browser toolbar
Console / Output toolbar
Workspace Empty
modal header 关闭钮
```

迁完删除手搓**标准按钮**路径。ToolRail 的 hit geometry 可保持专用，hover/press 事实走 UL-3 已收口的类型。
Global / Context toolbar 与窗口 chrome 按钮不是本族。`DuctDialogButtonRow` / `DuctEmptyState` / `DuctToolbar` 仍是 ImGui-layout recipe，内部走 `dgui::Button`。

Done：标准 Button 路径只剩 canvas `DuctButton`；目录点名的区域消费者已迁；cursor
`DuctTextButton` / `DuctIconButton` / `DuctToolButton` 已删除。

视觉审查（2026-08-14）：用户确认 Button 本批产品路径视觉通过。锁定。Global / Context toolbar、
窗口 chrome、ToolRail hit geometry 与 Toolbar / Command Menu 仍不属于本提交。

### 提交 5 — Toolbar / Command Menu（可再拆成两个提交）

Toolbar owner：canvas Toolbar recipe。cursor `DuctToolbar` 已在本提交改为 §2.1 canvas
`DuctToolbar(context, canvas, desc)`，并以 `DuctToolbarItem` 覆盖标准 Global / Context 工具项；不再
保留 cursor state / item-id API。Command Menu 仍按本节允许的独立提交处理。

迁入标准工具条 chrome（不是 PanelHeader）：

```
Asset Browser 29px 条
Console / Output 工具条底板与工具项
Global / Context toolbar 里的标准工具项（Debug Configuration / Settings 特例除外）
```

Command Menu：Editor `Window` 已有目录 recipe。Asset Add 手绘菜单迁入同一文法。
Asset Filter 仍是独立目录条目，不是 Command Menu，也不是 Select。

### 状态（2026-08-15）

Toolbar 已提交（2026-08-14，`40dc95ec`）。Command Menu 独立提交已结案（2026-08-15）：

- Asset Add 菜单从 `editor_asset_browser_surface.cpp` 手绘 Fill/Stroke/Hit 行迁入 DGUI
  命令菜单文法（`DguiStylePreset::CommandMenuPopup` + `DguiPopupScope` + `dgui::MenuItem`，
  与 Editor `Window` 菜单同一目录视觉合同：PanelTitle 12px、行高 24、SurfaceChrome、
  按最长命令紧凑求宽）；开合状态由 native popup 拥有，trigger selected 态读 `IsPopupOpen`。
- `EditorAssetBrowserMenu` 枚举删除 `Add` 值：产品 `openMenu` 状态机只保留 Filter；
  dispatcher 的 Add 菜单 capability 前置检查随之删除（菜单项 disabled 态与
  `EditorRequestAssetBrowserActionIntent` 的 `ActionEnabled` 校验仍在）。
- Asset Filter 未混入：仍是目录“命令型 Filter”独立条目，手绘 popup 保留；Add 打开时
  显式提交 `SetOpenMenu{None}` 关闭 Filter，维持互斥。
- 单测：Add trigger 打开 popup 无 intent、菜单命令恰好提交一次 typed action intent、
  Add 打开时关闭 Filter 菜单。

视觉抽查待用户执行（100/125/150%）：Add 菜单现为目录命令菜单视觉（紧凑求宽、
SurfaceChrome 底、24 行高），不再是旧手绘 154px 宽 popup 色 shell——这是本批目标视觉，
依据目录“Editor 命令菜单”既有裁定，非像素不变迁移。

### Done（每个提交）

- 该家族标准路径只剩一个实现，且是 §2.1 形状（Select 已满足）
- 点名消费者已迁完；§7.1 排除项未误迁
- 旧手绘 / 旧 cursor API 已删除
- 控件目录已有条目则必须引用；没有条目则像素不变或先问
- 未把区域按钮族抹平

---

## 9. UL-5 — Tab family

禁止 Mega Tab。

```
Shared Tab Core
       ↓
 ┌─────┼─────────┐
Basic  Workspace  （Dock 冻结，不在本批）
```

共享：height、padding、font、icon layout、hover / selected / pressed、clip。
分属：drag、close、dirty、overflow、context menu。

`duct_tab_bar` 与 `duct_workspace_tab_strip` 迁完后，重复的那份删除。
不保留 old tab / new tab。

`DuctTabBarItemId`（`uint32_t`）本批一次性迁到 `dgui::DguiId` 后删除。禁止双轨。

Hierarchy `DrawHeader` 的 Scene/Prefabs tabs 是本批 Basic Tab 消费者，**不是** PanelHeader 漏网。
Work Tray tab strip 同样。

`duct_dock_tab_style` **不是**本批消费者。

### Done

- 普通 Tab 视觉核心一份，surface-facing 为 §2.1 形状
- Workspace 特化只保留自己的 drag/overflow
- Hierarchy / Work Tray 标准 tabs 不再手绘一份核心
- `DuctTabBarItemId` 删除
- Dock tab 文件未改（除早已完成的 UL-1 helper）

本批（2026-08-13）：新增 `DuctTab`（`duct_tab.h`，§2.1）。删除 cursor `DuctTabBar` / `DuctTabBarItemId`。
Hierarchy Scene/Layers/Sets 与 Work Tray Asset/Console/Output 消费 Basic；`DuctWorkspaceTabStrip` 的 tab chrome 走 Workspace kind，drag/overflow/context menu/ghost outline 留在 strip。
目录 Tab 本体待补：Basic 无 icon 保持 Hierarchy 像素（`SurfaceActive`、圆角 2、居中标注字），有 icon 保持 Work Tray 像素（`SurfaceSelected`、圆角 1.5、icon+label）；Workspace 保持 idle `TabInactive` + 选中 accent。Work Tray 折叠态底边 accent 与 error count 仍是 surface 特化。
`DuctWorkspaceTabId` 仍是工作区产品身份（`uint64`），不是 widget hit ID；命中走 `DguiId`。

视觉审查（2026-08-14）：用户确认 Hierarchy / Work Tray / Workspace Tab 没有看出问题。锁定。

---

## 10. UL-6 — Row foundation

统一普通 Row chrome：

```
row height
padding
hover / selected
icon / text
action area
indent base
```

保留语义组件：

```
TreeRow
PropertyRow
DenseRow
LogRow
```

禁止 `UniversalRow`。

Inspector 的 Transform / Vector / Asset / Enum 业务行继续存在。
它们只是不再各自重画一遍普通 chrome。

Owner：`editor_widgets` 的 canvas-rect Row recipe（合同 §2.1）。
`dgui::DenseRow` 是 primitive，**不是** Hierarchy / Inspector canvas 页的 drop-in owner。
不要在 `editor_surfaces` 里长出 row 库。不要新增 `Dgui*EditDesc`。

### 状态（2026-08-16）

UL-6 默认产品路径已关闭：

- `82a9e242` 新增 §2.1 `DuctRow(context, canvas, desc)` owner，并把 Hierarchy 普通树行迁为
  `Tree` 语义；chevron、label、visibility / lock action 与产品 expansion / selection 状态仍由
  Hierarchy surface 持有。
- `ffb11c95` 增加 `Property` / `Log` 语义。Inspector 的 Bool / Integer / Float / Float3 只把
  editable field hit area 交给 Row，业务字段 chrome 和 edit intent 状态机不变；Console 与
  Output Log 的交替底色、hover、header hit / expanded detail 保持迁移前像素与行为。
- 当前没有默认产品 canvas 路径消费 `DenseRow`。现存三处 `dgui::DenseRow` 仅位于无产品调用的
  ImGui cursor-layout recipe；按 convergence admission rule 不新增无消费者的 `DuctRowKind::Dense`。
  若未来出现真实 canvas consumer，再以单独批次准入；旧 cursor recipe 是否删除留到 UL-13。

验证：`duct_editor` MSVC + Ninja 构建通过；`duct_test_editor_widgets` 69 / 69、
`duct_test_editor_surfaces` 138 / 138；Hierarchy 与 Property / Log 迁移均于 2026-08-16 通过用户
人工视觉验收。UL-6 关闭，下一执行单元为 UL-7。

---

## 11. UL-7 — Raised / Inset / Relief + Scrollbar

只处理真正重复的视觉基础。可以拆成 Relief 一个提交、Scrollbar 一个提交。

Owner：现有 `duct_raised_surface`、已批准的 inset、`duct_compact_divider`。
多份 `DrawInsetSurface`（Hierarchy / Asset Browser / Context Deck / Material / Animation / Profiler）
必须收到唯一 inset recipe。

Inspector section-header relief 继续是 Inspector 专用，**禁止**扩散到普通 panel
（`CODEBASE_REALITY.md` 已写死）。

Scrollbar owner：一个 `editor_widgets` canvas-rect recipe。迁入：

```
editor_console_surface.cpp DrawScrollbar
editor_output_log_surface.cpp DrawScrollbar
editor_inspector_surface.cpp DrawScrollbar
```

theme 已有 `ScrollbarBackground` / `Track` / `Grab` / `GrabHovered`。不要新开颜色角色。
默认像素不变。

禁止：

```
Elevation 0–24
general shadow graph
effect framework
通用 overlay scrollbar 框架
```

`duct_raised_surface.cpp` 里的 12 个 delta 若要保留，应收成该 recipe 的内部常量，
不要提升为全局 Theme。

### 状态（2026-08-16）

- Relief 已由 `92c07139` 收口：批准的 workspace inset 与 raised recipe 继续单点拥有现有明暗算法，
  Inspector section-header relief 保持专用，没有扩散成 elevation/effect framework。
- Scrollbar 实现已新增 §2.1 `DuctScrollbar(context, canvas, desc)`，只登记 `WorkTray` 与
  `Inspector` 两种既有非 overlay 区域 recipe。Console / Output Log / Inspector 的本地
  `DrawScrollbar` 已删除；surface 继续拥有 overflow、gutter、wheel、单位换算、typed intent 与
  Output auto-scroll。
- Asset Browser / Hierarchy 的区域视觉没有在本批猜测，继续留给 UL-10 surface migration。
- `duct_editor` 构建、UI architecture gate、`duct_test_ui_theme` 与 217 个定向
  editor_widgets/editor_surfaces 测试通过。正式 Editor 的 Inspector、Console、Output Log
  视觉与拖动/滚轮于 2026-08-16 通过用户人工验收；验收中发现的 Inspector section 边界空 hit
  已由 `e3a8a15e` 独立修复并回归覆盖。UL-7 关闭，下一执行单元为 UL-8。

---

## 12. UL-8 — Chrome foundation

最后再碰 Chrome。不合成万能 Chrome。

只共享：

```
window control button recipe
title visual
font / alignment
separator
standard inset
hover / press semantics
```

产品层继续拥有：

```
drag area
document / project title
菜单结构
window behavior
```

`editor_product_surface.cpp` 的标题栏手绘放到 UL-12，不要在本批顺手重写产品壳。

### UL-8 当前实现状态（2026-08-16）

- 已落地窄的 §2.1 `DuctWindowChromeButton(context, canvas, desc)`，`Desc` 持有稳定
  `DguiId`、显式 `DguiRect` 与封闭的 `ProjectManager` / `MainWindow` / `SecondaryWindow`
  region kind。
- PM、主 `DuctWindowChrome` 和 `DuctSecondaryWindowChrome` 已删除各自私有的
  `DrawChromeButton`，主/Secondary drawing API 均改为 `DguiContext + DguiCanvas + Desc`；几何
  仍由 PM route、`DuctWindowChromeButtonStrip` 与 `BuildDuctSecondaryWindowChromeLayout` 持有。
- 未触碰 `editor_product_surface.cpp`、Dock/native tabs、structured modal close 或
  shell/viewport chrome。Secondary runtime 当前在仓库中可证实的生产消费是 layout/action 与
  hit-test 路由；没有凭空新增一条未存在的绘制组合路径。
- 自动化编译/定向测试已通过；正式 Project Manager 的窗口控制区静止、hover、最大化/
  还原与关闭语义已于 2026-08-16 通过用户人工像素验收。Secondary window chrome 当前没有
  可供人工验收的生产绘制组合路径，因此不虚构该项视觉证据。

---

## 13. UL-9 — 最小 Layout（可选）

仅当 UL-4..UL-6 之后，标准控件已在，surface 仍大量手算 `y +=`，再开本批。

### 允许的无状态函数（放进现有 `dgui_layout.h`）

```
Inset
Align
Center
Row
Column
Split
Overlay
```

现有 `Split3` / `RowColumns` 是特例。能用新的通用 Split/Row 表达就迁并删除特例；
不能无痛替换就留着，不要并行两套通用布局。

### 禁止

```
Grid / Wrap / Flex grow-shrink
Constraint solver
Layout tree / retained node
fluent 引擎
新目录
```

目标调用形状可以是：

```
auto header = column.Take(height);
auto search = column.Take(height);
auto body   = column.Remaining();
```

这只是 Rect 数学。无产品状态，无 ImGui 状态。

UL-9 状态（2026-08-17）：post-UL-10 复评后以窄版 `Column` + workspace-host real consumer
落地。`Column` 只保存剩余 `DguiRect`，不拥有产品或 ImGui 状态；其他候选 API 因无真实消费者
不准入。该落地不是全套 layout 完成，也不解除 Grid / Wrap / Flex / constraint solver / layout
tree / fluent engine 禁止项。

---

## 14. UL-10 — Surface Migration A

语言稳定以后才收 Surface。第一批：

```
Hierarchy
Console
Asset Browser
```

每个 surface 单独提交。

### UL-10 当前状态（2026-08-16）

三个 surface 的自动化迁移已完成，人工视觉验收为 **pending**：

- Hierarchy：`EditorSceneWorkspaceComposer → DrawEditorSceneHierarchy → DuctScrollbarKind::Hierarchy → EditorSetSceneHierarchyScrollIntent`。Hierarchy 仍持有 overflow、gutter/reveal、wheel、physical offset 与 tree-domain 自绘。
- Console：`EditorSceneWorkspaceComposer → DrawEditorConsole → DuctScrollbarKind::WorkTray → EditorSetConsoleScrollIntent`。toolbar、button、row、scrollbar 已由既有 owners 消费；command line 继续是领域 `DguiTextInput`，未改成 SearchField。
- Asset Browser：`EditorSceneWorkspaceComposer → DrawEditorAssetBrowser → DuctScrollbarKind::AssetBrowser → EditorSetAssetBrowserSourceScrollIntent / EditorSetAssetBrowserContentScrollIntent`。source/content 两处保持各自 overflow、gutter、wheel、logical/physical offset 与 typed intent；AssetBrowser kind 与 WorkTray public kind 分开，即使共享 gutter recipe。人工验收使用显式 dev-only `--editor-asset-browser-visual-review` fixture 形成两处真实 overflow；普通项目路径仍只消费 `Content` 扫描结果。
- Output Log 未纳入 UL-10，仍留在 Work Tray / UL-11 边界；本批不修改 `editor_output_log_surface.cpp`。

自动化证据覆盖 widget kind contract、三条真实 surface intent/scroll 路径、build、CTest 与架构
边界检查；在用户完成实际界面检查前，不记录人工通过。

### 绝对不重写业务

保持不动：

```
Model
Intent
Projection
Dispatcher
Selection
Filter behavior
Scroll behavior
Domain behavior
```

主要删除：

```
local DrawContext
local WithAlpha（若 UL-1 漏网）
local rect helpers
local Fill / Stroke / Text wrapper
hand-made Search
hand-made 普通 PanelHeader（Inspector 那种，不是 Hierarchy Tab）
hand-made 普通 Toolbar chrome
hand-made generic Row
hand-made 普通 Select / Command Menu / Scrollbar（若 UL-4/UL-7 已落地）
```

Hierarchy 头必须调用 Tab 家族，不得改成 PanelHeader。
Asset Browser 顶栏必须调用 Toolbar 家族，不得改成 PanelHeader。

成功的 diff：

```
大量删除重复视觉代码
+
少量调用标准组件
```

失败的 diff：

```
重新实现 Hierarchy
```

---

## 15. UL-11 — Surface Migration B

逐个区分标准 UI 与领域 UI：

```
Property row       → Widget
Search             → Widget
Select             → Widget
Panel header       → Widget（仅 §7.1 的 PanelHeader）
Toolbar chrome     → Widget
Command menu       → Widget
Scrollbar          → Widget

Graph curve        → Canvas
Timeline tick      → Canvas
Profiler graph     → Canvas
Gizmo              → Canvas
Viewport grid      → Canvas
DrawDropDownField 展示字段 → 已裁定保持展示；产品路径不画这些页
```

范围：

```
Inspector
Material
Animation
Profiler
Work Tray
Project Manager
Viewport supporting UI
```

仍然一个 surface 一个提交。拿不准是标准还是领域：停下问。

### UL-11 当前状态（2026-08-17）

本批先沿正式入口完成 source-level owner / caller 复核。UL-4..UL-10 已经在真实路径
完成的标准控件不造空改动；目录未覆盖的 lookalike 保留其业务或领域 owner。下表中的
“关闭”表示该 surface 的 UL-11 标准控件残留已经由既有实现收口，或经合同判定无需迁移；
不替代此前批次尚未完成的人工视觉门。

| Surface | 已登记标准控件与唯一 owner | 保留的领域 Canvas / lookalike 及排除理由 | 真实产品路径 / availability | UL-11 结论 |
|---|---|---|---|---|
| Inspector | `DrawEditorInspector` 直接消费 `DuctRowKind::Property`（业务 property editor 只借 row 的 hit/chrome）、`DuctSelect`（Enum）、Inspector kind `DuctPanelHeader`、Inspector kind `DuctScrollbar`。 | Transform / Vector / Asset / Enum 业务 editor、section-header 四向 relief、row field chrome、identity status 展示字段继续由 Inspector surface/model 拥有；`DrawDropdownField` 是无命中展示字段，不是 Select。 | `EditorProductSurface::Draw` → `ComposeEditorSceneWorkspace` → `DrawPaneContent(EditorPaneKind::Inspector)` → `DrawEditorInspector`；真实 Inspector model 来自 product projection（scene visual review 仅是显式审查入口）。 | 关闭；无代码 patch。 |
| Work Tray shell | Tab strip 直接消费 `DuctTab`；header 底板是合同允许的可选 PanelHeader/Tab 组合，不另造普通 Header；Work Tray 内容由各 child surface 消费其已登记 widget。 | `DrawHeaderSurface` 的 tray shell 底板/分界线、折叠 chevron、resize handle/cursor、background-task 状态属于 Work Tray domain；目录未登记为 Button，不强迁。Dock tab/accessory 不在本批范围。 | `DrawEditorWorkTrayRegion` 只由 `DrawEditorWorkspaceSurface` 调用，而该 shared/legacy surface 在仓库中没有正式产品 caller；正式 `EditorSceneWorkspaceComposer` 不绘制 Work Tray shell，而是按 pane 直接绘制 child surface。 | 无正式产品 caller；无代码 patch，保留现状，不把未调用 helper 当产品闭环。 |
| Output Log | `DuctToolbar(OutputLog)`、`DuctButton(ConsoleToolbar)`、`DuctSearchField(WorkTray)`、`DuctSelect`（Channel）、`DuctRow(Log)`、`DuctScrollbar(WorkTray)` 均位于真实 draw path。 | 列头、severity marker、expanded detail/source action、auto-scroll/status summary 是 Output Log domain；Console 命令行仍是 TextField primitive，未误收为 SearchField。 | 正式 Scene Workspace composer 的 `DrawPaneContent(EditorPaneKind::OutputLog)` 直接调用 `DrawEditorOutputLog`，由 `EditorProductSurface::Draw` → `ComposeEditorSceneWorkspace` 进入；`DrawEditorWorkTrayRegion` 仅是未被正式产品调用的 shared/legacy 包装。 | 关闭；无代码 patch。 |
| Project Manager | 普通 action 通过 PM 区域 kind `DuctButton`，普通 search 通过 `DuctSearchField(ProjectManager)`，sort/settings 选择通过 `DuctSelect`；Projects 条目消费 `DuctRow(ProjectManagerProject)`，Templates 条目消费 `DuctCard(ProjectManagerTemplate)`；structured modal shell/close 已由既有 PM owner 承担。 | row/card 的 thumbnail、favorite、文字、metadata、tag/status，以及 drawer、path/text field、checkbox/toggle、navigation、status bar、PM 主内容/模板 toolbar 仍由 PM domain 持有；drawer close 不等于 `StructuredModal` `ModalClose`。 | `ProjectManagerSurfaceRoute` → `DrawProjectManagerSurface` → PM product session；真实 ProjectIndex/Create/Open/Import/Scan/Browse/Reveal/Remove/reset 由 finalized intents 执行，preview mock 仅 dev-only route。 | 用户于 2026-08-17 补充裁决 Row/Card 家族归属；按既有像素迁移。 |
| Material | Workspace kind `DuctPanelHeader` 已由 deck、viewport toolbar、parameters、node inspector 的现有 `DrawPanelHeader` 调用消费；tool rail 已由 `editor_widgets::DuctToolRail` 消费。 | graph/node/preview、section header、toggle、parameter field 与 graph overlays 属 domain Canvas；`DrawDropDownField` 只绘制无命中展示字段，已按目录裁定不迁 Select。不得为 Unavailable 产品路径注入 mock/fixture。 | `DrawEditorMaterialWorkspace` 仅从没有正式产品 caller 的 `DrawEditorWorkspaceSurface` shared/legacy surface 可达；正式 `EditorProductSurface::Draw` 在 Materials page 走 `DrawUnavailable`，原因是 “Material document and graph services are not implemented on the product path”。 | 保持 Unavailable；无代码 patch。 |
| Animation | Workspace kind `DuctPanelHeader` 已由 deck、viewport toolbar、track list、key inspector 的现有调用消费；tool rail 已由 `editor_widgets::DuctToolRail` 消费。 | rig/track/timeline/curve、section header、selection/key overlays 属 domain Canvas；`DrawDropDownField` 是展示字段，不迁 Select。`DrawTransport` 是带命中与 intent 的 button-like placeholder，但正式路径没有 caller、目录也没有对应 Button region：本批不准入、不迁；未来接入产品前须先目录裁定并迁为 Button。不得为 Unavailable 产品路径注入 mock/fixture。 | `DrawEditorAnimationWorkspace` 仅从没有正式产品 caller 的 `DrawEditorWorkspaceSurface` shared/legacy surface 可达；正式 `EditorProductSurface::Draw` 在 Animation page 走 `DrawUnavailable`，原因是 “Animation clip and timeline services are not implemented on the product path”。 | 保持 Unavailable；无代码 patch。 |
| Profiler | Workspace kind `DuctPanelHeader` 已由 capture deck、viewport toolbar、hotspots、frame inspector 的现有调用消费；tool rail 已由 `editor_widgets::DuctToolRail` 消费。 | frame graph/thread lanes/hotspots graph、timeline ticks、domain overlays 属 domain Canvas；`DrawDropDownField` 只展示 target/window。`DrawTextButton` capture 是带命中与 intent 的 button-like placeholder，但正式路径没有 caller、目录也没有对应 Button region：本批不准入、不迁；未来接入产品前须先目录裁定并迁为 Button。不得为 Unavailable 产品路径注入 mock/fixture。 | `DrawEditorProfilerWorkspace` 仅从没有正式产品 caller 的 `DrawEditorWorkspaceSurface` shared/legacy surface 可达；正式 `EditorProductSurface::Draw` 在 Profiler page 走 `DrawUnavailable`，原因是 “Profiler capture and sample-query services are not implemented on the product path”。 | 保持 Unavailable；无代码 patch。 |
| Viewport supporting UI | Scene Context Deck 的已登记 choices 继续消费 `DuctSelect`；其余 viewport supporting UI 没有目录标准控件证据。 | grid/gizmo/selection overlay/viewport image、navigation tools、transport/HUD、scene context section/segment controls 是 viewport/domain Canvas；`DrawEditorSceneViewportPane` 只投影 texture 或 typed unavailable reason，不把图像当标准 widget。 | `EditorSceneWorkspaceComposer` → `DrawEditorSceneViewportPane`；同一 composer 的 `DrawEditorToolbox` → `DrawEditorSceneContextDeck`。正式 Scene page 由 product scene/domain owner 提供 model，缺能力沿显式 unavailable/error 路径。 | 关闭；无代码 patch。 |

本批未修改 Console（UL-10 已关闭，除 Work Tray 联动外不属于 UL-11）、Dock 或 UL-12
点名文件；未新增 widget kind、颜色角色、layout API、helper header、fixture、dev flag 或
兼容 API。`docs/reference/editor-ui/control-inventory.md` 中对应事实仍与源码一致，无客观
stale claim 需要同步。

---

## 16. UL-12 — editor-app 组合层

产品层负责产品组合，不负责重新实现基础视觉。

允许：

```
Chrome 在哪里
Toolbar 在哪里
错误何时显示
Workspace 占多大区域
```

不允许：

```
重新 Canvas 手搓 Button
重新 Canvas 手搓 standard Banner
重新 Canvas 手搓已有 Chrome button
```

点名文件：

```
editor-app/app/product/editor_product_surface.cpp
editor-app/app/product/composition/editor_scene_workspace_composer.cpp
editor-app/app/render/editor_render_path.cpp
```

领域 overlay / 诊断若没有标准 Banner recipe，先问要不要立条目，不要先发明。

### UL-12 当前状态（2026-08-17，关闭）

- 正式 `EditorProductSurface` 的 minimize / maximize-or-restore / close 已迁入既有
  `DuctWindowChromeButton(MainWindow)` owner；产品层只保留 brand、菜单、document/project title、
  native drag/hit-test 与窗口 action 映射。MainWindow recipe 保留迁移前的 20px 图标、静止透明底、
  中性 hover 与 close danger hover，并显式接收产品级 interaction enabled 状态。
- `EditorSceneWorkspaceComposer` 的 tab-group leading accessory 已由 dock runtime owner 绘制；Utilities
  末端 chevron 是已盘点的 dock accessory / workspace collapse domain control，不是已有标准 Button、
  Chrome 或 Banner 的重复实现，本批不强迁。
- 用户已批准登记 Editor UI 帧恢复诊断 Banner。`DuctFeedbackBanner` 已改为 §2.1 canvas-rect owner，
  保留原有 `SurfacePopup`、Error border/rail、固定标题与裁剪诊断正文；
  `EditorRenderPath::DrawUiFrameErrorPresentation` 只保留恢复背景、显示时机、rect 与清除生命周期。
- `duct_editor` 与 `duct_test_editor_widgets` 构建通过；editor_widgets/editor_surfaces 定向 223 tests
  通过，UI architecture gate 通过。正式 Editor 主窗口 Chrome 的静止、hover、关闭 danger hover、
  最大化/还原图标与窗口动作已于 2026-08-17 通过用户人工像素验收；UL-12 关闭。

---

## 17. UL-13 — 删除垃圾与门禁

不是兼容期。主动扫：

```
dead helpers
old widget implementation
duplicate style structs
unused style fields
duplicate geometry
unused adapters
obsolete tests
stale docs
```

没有 consumer：直接删除。

### 门禁只做高价值检查

保持：生产 UI 禁 raw ImGui（现有 `check_ui_architecture_boundaries.py`）。

增加，且必须带 pytest：

1. **Widget identity**：禁止新 widget 再引入任意整数 ID 体系。
2. **Duplicate helper**：阻止 `WithAlpha` / `IsFiniteRect` / `CenterInRect` 局部定义长回来。
3. **Numeric audit（report only）**：报告新增 magic literal / 局部 style struct /
   control-like Canvas 路径。**看到 `8.0F` 不得自动 fail。**

Architecture review 规则写入本计划和合同即可：
已有 `DuctSearchField` 时，新 Surface 再手画标准 Search，review 必须拒绝。
不要为每种控件写脆弱的正则警察。

执行结果（2026-08-17）：

- 删除零消费者的旧 editor_widgets cursor API、`dgui::SearchBox` 与 cursor shell primitives；
- 删除正式产品路径已绕开的绝对布局 bridge，保留 Console / Output 真实消费的 Work Tray
  scroll metrics 与 style types；
- 合并 Asset recessed divider 到唯一 `DuctCompactDivider`，删除重复 rect helper 与确认未读字段；
- checker 新增 widget integer identity 与 duplicate-helper 硬失败规则；numeric/style/control-like
  changed-lines audit 使用独立 `AuditFinding`，只报告、不因 finding 返回失败；CI 运行 checker 自测、
  hard gate 与 PR-base audit。
- 用户补充裁决 PM Projects / Templates 分别归入 Row / Card；正式 surface 已消费
  `DuctRow(ProjectManagerProject)` / `DuctCard(ProjectManagerTemplate)`，删除两处重复 hit/chrome，
  领域内容与产品选择状态仍由 PM surface 持有。

---

## 18. 最终验收表

| 项 | 最终状态 |
|----|----------|
| Theme | Foundation 唯一 authored 源 |
| Spacing | 很少档位，经 `ResolveDguiStyle` |
| Geometry helpers | 单一实现 |
| Layout | 窄版 Column 仅服务 workspace-host；其他候选 API 未准入，未声称全套 layout 完成 |
| Interaction | 单一 `DguiInteractionResult` |
| Widget ID | 单一 `DguiId` |
| Widget API | 家族内统一为 §2.1 形状，无 cursor/canvas 双轨 |
| Button | 一个家族入口；区域视觉 recipe 按目录，不是一种皮 |
| Select | 一个 `DuctSelect`；目录特例仍在 |
| Search | 一个 `DuctSearchField`（canvas + TextInput） |
| PanelHeader | 一个 canvas `DuctPanelHeader`；不含 Tab/Toolbar lookalike |
| Toolbar | 一个 canvas Toolbar recipe |
| Command Menu | 一个目录文法；Asset Add 不再手绘一份 |
| Tab | 一个 shared core；`DuctTabBarItemId` 已删除 |
| Row | 一个 shared canvas foundation，无 UniversalRow |
| Card | 一个 §2.1 canvas recipe；当前只准入 PM Template，不做万能容器 |
| Scrollbar | 一个标准 recipe |
| Chrome | 共享 foundation，无万能组件 |
| Surface | 不重复实现标准控件 |
| Canvas | 保留领域绘制 |
| Product | 不重新造 Widget |
| Dock | 仍冻结，未被本计划“顺便修好” |
| Legacy / Compat / `*V3` | 0 |
| old/new 双轨 | 0 |

---

## 19. Agent 开工检查单

每个 UL 实现 PR 的描述必须逐条回答：

```
[ ] 合同 Status 已是 approved（含 §2.1 / §7.1 / §7.2）
[ ] 本 PR 只覆盖一个 UL 主题；UL-4 还只覆盖一个家族
[ ] 重搜过本节冻结清单，清单贴在 PR
[ ] 唯一 owner 符合合同；死/cursor API 已改成 §2.1 或已删除
[ ] Surface-facing 家族 API 是 DuctSelect 形状（context + canvas + rect + DguiId）
[ ] 遵守 lookalike 分类：未把 Tab/Toolbar 收进 PanelHeader
[ ] 未把目录区域视觉族抹成一种皮
[ ] 旧实现已删除，不是 deprecated，无 cursor/canvas 双签名
[ ] 未新增 engine 库 / utils 头 / V3 命名 / Dgui*EditDesc
[ ] 未改 Dock 冻结文件（UL-1 helper 除外）
[ ] 用户可见变更已引用 control-catalog，或家族卡写明像素不变，或已询问
[ ] 文件数与主题规模未踩 §2.3 红线
[ ] 相关测试已跑
```

缺一项就不要声称完成。
