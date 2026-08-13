# UI Language Convergence Plan

> Status: active macro plan；**UL-0 合同未批准，禁止开始 UL-1+ 实现**
> 立项日期：2026-08-13
> 事实基线：`codex/editor-ui-preview@cdbd655b`
> Batch 前缀：`UL`（UI Language）
> 语言：中文
> 合同：[`docs/engineering/ui-language-contract.md`](../engineering/ui-language-contract.md)
> 视觉裁决：[`docs/reference/editor-ui/control-catalog.md`](../reference/editor-ui/control-catalog.md)
> 行数口径：原始行数（`@(Get-Content).Count`）。不要用 `Measure-Object -Line`。
>
> **生产代码禁止出现 `V3` / `Legacy` / `Compat` / `NewXxx`。**
> 本文件里的 `UL-n` 只是计划编号。

---

## 0. 一句话目标

停止扩张 Editor UI。在不替换 DGUI host、不重开 ImGui 隔离、不解冻 Dock 的前提下，
把已经正确的架构留下，把已经发散的表达层收敛成一套语言。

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

`WithAlpha(` 局部定义，15 处，必须收到 `dgui_color`：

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
```

`IsFiniteRect` / `IsFiniteNonEmpty` 局部定义，至少这些文件，必须收到 `dgui_layout`：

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
```

`struct DrawContext` 局部定义 12 处。**不要**把它们提取成公共头。
它们在 UL-10 / UL-11 随 Surface 迁移删除。

### 1.3 同类多实现（后续家族 batch 冻结清单）

| 概念 | 并存实现 | 共享代码 |
|------|----------|----------|
| Tab | `duct_tab_bar.cpp` 178 行；`duct_workspace_tab_strip.cpp` 465 行；`duct_dock_tab_style.cpp`（Dock，冻结） | 零 |
| Chrome | `duct_shell_chrome` / `duct_window_chrome` / `duct_secondary_window_chrome` / `duct_viewport_chrome` | 零 |
| Button 交互 | `duct_button` → `dgui::Button`；`duct_tool_rail.cpp` 手搓 `HitTarget` | 两套状态机 |
| PanelHeader | Console / Hierarchy / Animation / Material / Work Tray 各画一次；`DuctPanelHeader` 已存在但消费不足 | 分割线 alpha / rounding 各写各的 |
| Search | Hierarchy filter、Asset Browser、Project Manager 手绘；`dgui::SearchBox` 已存在 | 零 |
| Relief | `duct_raised_surface` 硬编码 delta；Inspector section header 渐变；`duct_pane_surface` | 零 |

### 1.4 现成正确类型（禁止平行新建）

见合同 §2。这里只重复最容易被 agent 再造的四个：

- `dgui::DguiId`
- `dgui::DguiInteractionResult`
- `dgui::DguiButtonInteractionState`
- `dgui::DguiStyle` / `dgui::DguiMetrics` / `ResolveDguiStyle()`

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
3. 指定唯一 owner（必须是合同已点名的现成类型/文件）
4. 强化该 owner
5. 迁移本批全部消费者
6. 删除旧实现和旧 API
7. 删除因此失效的测试/文档
8. 构建 + 相关测试
9. 100/125/150% 视觉抽查（用户可见变更必须做）
10. STOP
```

禁止“下一批顺便也做了”。

### 2.2 完成条件（默认失败）

出现任一项，默认 **未完成**：

- 新 API + 旧 API 并存
- 新 helper + 旧 helper 仍有消费者
- `Legacy*` / `Compat*` / `*V3` / 兼容 overload
- 本批冻结清单上仍有局部拷贝
- 为了迁移动了合同 §9 的 Dock 文件（UL-1 helper 替换除外）
- 提交里混了两个 UL 主题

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
UniversalRow / MegaTab / 万能 Chrome
Dgui*EditDesc / Dgui*NodeDesc
第二套 ID 体系
第二套 Interaction 结构
```

### 2.5 视觉不变是默认值

helper 收敛、metric 映射、API 改名，默认用户可见像素不变。
若收敛必然改变外观：停下，引用 `control-catalog.md` 问用户。
禁止“先改成统一的，看起来差不多就行”。

---

## 3. 批次总表

| ID | 主题 | 写代码？ | 依赖 |
|----|------|----------|------|
| UL-0 | 合同批准 | 否 | 用户签字 |
| UL-1 | 几何 / 颜色重复删除 | 是 | UL-0 |
| UL-2 | Foundation metric 收到现有 `DguiMetrics` | 是 | UL-1 |
| UL-3 | Interaction 收到现有 `DguiInteractionResult` | 是 | UL-1 |
| UL-4 | Button / SearchField / PanelHeader | 是 | UL-2, UL-3 |
| UL-5 | Tab shared core | 是 | UL-4 |
| UL-6 | Row foundation | 是 | UL-4 |
| UL-7 | Raised / Inset / Relief | 是 | UL-2 |
| UL-8 | Chrome foundation | 是 | UL-3, UL-4 |
| UL-9 | 最小 Layout（仅当前面仍痛） | 可能跳过 | UL-4 之后评估 |
| UL-10 | Surface A：Hierarchy / Console / Asset Browser | 是 | UL-4..UL-6，UL-9 若做了 |
| UL-11 | Surface B：其余 | 是 | UL-10 |
| UL-12 | editor-app 组合层 | 是 | UL-8, UL-11 |
| UL-13 | 删垃圾 + 门禁 | 是 | UL-12 |

UL-9 默认后置。缺的不是 `column.Take()`，是同一套 Header / Search / Row 被画了十几遍。
组件家族落地后，若手算 y 仍是主痛，再开 UL-9；否则跳过并在本文件记一笔。

---

## 4. UL-0 — 合同

**只写规范，不写运行代码。**

交付：

- 本文
- [`docs/engineering/ui-language-contract.md`](../engineering/ui-language-contract.md)
- 用户把合同 Status 改成 `approved` 并填写批准栏

Agent 在批准前开始 UL-1 = 违规。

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
WithAlpha 定义 = 1
IsFiniteRect 定义 = 1
Inset / Center / Align 定义各 = 1
§1.2 清单文件不再有局部拷贝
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
- 视觉审查通过，或证明只是换读取路径、像素未变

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

---

## 8. UL-4 — Button / SearchField / PanelHeader

先收最高复用、最成熟的三个家族。可以拆成最多 3 个提交，每个提交只含一个家族。

### Button

Owner：`dgui::Button` / `IconButton` + `DuctTextButton` / `DuctIconButton` / `DuctToolButton`。

收进去：interaction、state 解释、icon/text 对齐、padding、variant、disabled。
迁完删除手搓标准按钮路径。

### SearchField

Owner：现有 `dgui::SearchBox`，产品包装放 `editor_widgets`，名字就叫 `DuctSearchField`。
不要叫 `DuctSearchFieldV3`。

必须迁入：

```
Hierarchy filter
Asset Browser search
Project Manager search
```

Console 命令行 **不是** SearchField。只允许共享 TextField / Input primitive。

### PanelHeader

Owner：现有 `DuctPanelHeader`。强化它，而不是新建 `duct_panel_header.h`。

统一：background、title、font、separator、standard padding、optional actions。
Hierarchy / Console / Material / Animation / Work Tray 只传标题、附加 action、可选内容。

若现有 `DuctPanelHeader` 的视觉与产品面板头不一致：停下问用户，不要偷偷改外观，
也不要再写一个“真正的” header。

### Done（每个家族）

- 该家族标准路径只剩一个实现
- 点名消费者已迁完
- 旧手绘删除
- 控件目录已有条目则必须引用；没有条目则先问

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

`duct_dock_tab_style` **不是**本批消费者。

### Done

- 普通 Tab 视觉核心一份
- Workspace 特化只保留自己的 drag/overflow
- Dock tab 文件未改（除早已完成的 UL-1 helper）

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

Owner 优先强化 `dgui::DenseRow` + 新的 `editor_widgets` 语义包装。
不要在 `editor_surfaces` 里长出 row 库。

---

## 11. UL-7 — Raised / Inset / Relief

只处理真正重复的视觉基础。

Owner：现有 `duct_raised_surface`、已批准的 inset、`duct_compact_divider`。
Inspector section-header relief 继续是 Inspector 专用，**禁止**扩散到普通 panel
（`CODEBASE_REALITY.md` 已写死）。

禁止：

```
Elevation 0–24
general shadow graph
effect framework
```

`duct_raised_surface.cpp` 里的 12 个 delta 若要保留，应收成该 recipe 的内部常量，
不要提升为全局 Theme。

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

若评估结论是“不痛”，在本计划记 `UL-9 skipped`，不要硬做。

---

## 14. UL-10 — Surface Migration A

语言稳定以后才收 Surface。第一批：

```
Hierarchy
Console
Asset Browser
```

每个 surface 单独提交。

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
hand-made Header
hand-made generic Row
```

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
Panel header       → Widget

Graph curve        → Canvas
Timeline tick      → Canvas
Profiler graph     → Canvas
Gizmo              → Canvas
Viewport grid      → Canvas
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

---

## 18. 最终验收表

| 项 | 最终状态 |
|----|----------|
| Theme | Foundation 唯一 authored 源 |
| Spacing | 很少档位，经 `ResolveDguiStyle` |
| Geometry helpers | 单一实现 |
| Layout | 单一最小语言，或书面跳过 UL-9 |
| Interaction | 单一 `DguiInteractionResult` |
| Widget ID | 单一 `DguiId` |
| Widget API | 家族内统一，无双轨 |
| Button | 一个基础实现 |
| Search | 一个标准 recipe |
| PanelHeader | 一个标准 recipe |
| Tab | 一个 shared core |
| Row | 一个 shared foundation，无 UniversalRow |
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
[ ] 合同 Status 已是 approved
[ ] 本 PR 只覆盖一个 UL 主题
[ ] 重搜过本节冻结清单，清单贴在 PR
[ ] 唯一 owner 是合同已点名的现成类型/文件
[ ] 旧实现已删除，不是 deprecated
[ ] 未新增 engine 库 / utils 头 / V3 命名
[ ] 未改 Dock 冻结文件（UL-1 helper 除外）
[ ] 用户可见变更已引用 control-catalog 或已询问
[ ] 文件数与主题规模未踩 §2.3 红线
[ ] 相关测试已跑
```

缺一项就不要声称完成。
