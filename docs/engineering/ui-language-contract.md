# UI Language Contract

> Status: **draft — not approved**
> Owner: user
> Date: 2026-08-13
> Baseline: `codex/editor-ui-preview@cdbd655b`
> Visual rulings: [`docs/reference/editor-ui/control-catalog.md`](../reference/editor-ui/control-catalog.md)
>
> **Agent 禁令**：你不得把本文件 Status 改成 `approved`。未获用户书面批准前，不得开始
> `UL-1` 及之后的任何实现。批准只能由用户做出。

本文是 UI 表达层的法律。它不设计新类型，只把仓库里**已经存在**的正确 owner 写成唯一合同。
视觉长什么样仍由控件目录（OVR-007）裁定；本文裁定的是**谁拥有什么、数字进哪一类、
标准 UI 能不能手绘**。

---

## 0. 一句话

> 能复用现有正确 owner 就原地强化；重复实现就归并并删除；错误 API 可以直接破坏；
> 领域绘制保持自由；绝不为了迁移制造兼容层，也绝不为了“设计系统”再造一套 UI Framework。

完成后一个新人打开仓库，只能看到一套当前正确设计。他不应该知道这里曾经有过几代 UI。

---

## 1. 四层，到此为止

禁止再增加第五、第六套抽象，禁止新目录承载“公共 UI 工具”。

| 层 | 目录 | 知道什么 | 不知道什么 |
|----|------|----------|------------|
| A Foundation | `engine/ui/ui_theme/` | 颜色、字体、少量共享度量档位 | Hierarchy / Inspector / Console |
| B DGUI Primitive | `engine/ui/dgui/` | 几何、布局、Canvas、文本、图标、交互事实、输入、clip、scroll、window/popup/menu | 产品语义 |
| C Editor Recipe | `engine/ui/editor_widgets/` | Duct 标准 Button / Tab / PanelHeader / SearchField / Row chrome 长什么样 | 这个 Header 属于 Hierarchy 还是 Asset Browser |
| D Surface Composition | `engine/ui/editor_surfaces/` + `editor-app/` | 页面组合、领域绘制、Model / Intent | 重新发明标准控件视觉 |

保留且不得重写的地基：

```
ui_theme
ui_runtime
imgui_backend
DguiRuntime / DguiFrame / DguiContext / DguiCanvas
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

Phase 0 **确认**下列类型，不发明替代品。实现批次只强化或删除消费者，不平行新建。

| 概念 | 唯一类型 | 头文件 | 禁止再造 |
|------|----------|--------|----------|
| Widget / hit ID | `dgui::DguiId` | `engine/ui/dgui/dgui_id.h` | `uint32_t` / `uint64_t` / 字符串 hash 当新 ID 体系 |
| 本帧交互事实 | `dgui::DguiInteractionResult` | `engine/ui/dgui/dgui_id.h` | 各 widget 私有 `struct Interaction` |
| 控件视觉态 | `dgui::DguiButtonInteractionState` | `engine/ui/dgui/dgui_widgets.h` | 第二套 Idle/Hover/Press 枚举 |
| 运行时样式 | `dgui::DguiStyle` + `dgui::DguiMetrics` | `engine/ui/dgui/dgui_style.h` | `FoundationTokens` / `UiSpacingScale` / 第三套默认值表 |
| 样式解析 | `dgui::ResolveDguiStyle()` | `engine/ui/dgui/dgui_style.h` | Theme 一套默认、DguiStyle 再写一套 |
| 颜色打包 | `dgui::DguiColor` + `dgui::PackColor()` | `dgui_color.h` / `dgui_controls.h` | 各文件私有 pack |
| 语义色 / 字体 / 度量源 | `ui_theme::UiColorRole` / `UiFontRole` / `UiMetricRole` | `engine/ui/ui_theme/ui_theme_tokens.h` | 新的全局 token enum |
| 标准按钮 | `dgui::Button` / `IconButton`；产品包装 `DuctTextButton` / `DuctIconButton` / `DuctToolButton` | `dgui_widgets.h` / `duct_button.h` | Surface 手搓 Button |
| 标准搜索 | `dgui::SearchBox`；产品包装待收编为 `DuctSearchField` | `dgui_widgets.h` | Surface 手搓 Search |
| 标准面板头 | `editor_widgets::DuctPanelHeader` | `duct_panel_shell.h` | Surface 手搓 Header |
| 标准密集行 | `dgui::DenseRow` | `dgui_widgets.h` | 再做一个 UniversalRow |

事实链只有这一条：

```
authored ui_theme
        ↓
ResolveDguiStyle()
        ↓
resolved DguiStyle / DguiMetrics
        ↓
DGUI primitive / editor_widgets recipe
```

`UiMetricRole` 是 authored 源。`DguiMetrics` 是 runtime 解析结果。
禁止第三套 “Foundation token 文件”。

---

## 3. Ownership

| 问题 | Owner | 不是 Owner |
|------|-------|------------|
| 颜色 / 字体 / 共享度量档位 | `ui_theme` | widget 局部 `constexpr`、surface 局部 style struct |
| 几何合法性、Inset / Center / Align、最小 Row/Column/Split | `dgui` layout | `editor_surfaces` 匿名 namespace、`*_utils.h` |
| 颜色 alpha / sRGB delta | `dgui_color` | 15 份 `WithAlpha` 拷贝 |
| hit / hover / pressed / focused 事实 | `dgui` interaction（`DguiInteractionResult`） | 每个控件自己读 native last-item |
| 标准控件视觉解释 | `editor_widgets` recipe | surface、product |
| 页面组合、领域 Canvas、Intent | `editor_surfaces` | widget |
| 工作流、窗口行为、产品状态 | `editor-app` / framework / documents | widget、dgui |
| Dock topology / dock tab / dock host | 现有 dock owner（本计划冻结） | UL 批次 |
| 用户可见视觉语言 | 用户 + `control-catalog.md`（OVR-007） | agent 现场发明 |

一个概念只有一个 owner。迁移方便也不能形成第二套。

---

## 4. Widget 合同

### 4.1 Identity

所有新的或被本计划改到的 widget 使用 `dgui::DguiId`。

禁止在新代码或被改到的 API 上继续使用：

```
uint32_t itemId
uint64_t tabId
随机字符串 hash 当身份体系
```

存量 `uint32_t` / `uint64_t` 身份只允许在对应家族 batch 里一次性迁到 `DguiId` 后删除。
禁止长期双轨。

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

Widget 只返回**本帧** `DguiInteractionResult` 以及该控件需要的少量派生字段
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

标准视觉由 Theme + Recipe 决定。调用者最多选择有限语义变体，例如：

```
Normal
Danger
Warning
Success
```

变体集合以 `control-catalog.md` 已裁定条目为准。目录没有的变体：停下问用户。
禁止因为“这个 panel 比较特殊”现场加颜色参数。

### 4.4 形状

不要求所有函数签名字节级相同。被本计划改到的 widget 必须遵守：

```
Desc in
Result<T> out
stable DguiId
explicit rect 或由 DGUI layout 分配的明确区域
explicit semantic state
不拥有业务状态
视觉走 theme / recipe
```

概念形状：

```
struct DuctXxxDesc {
    dgui::DguiId id;
    dgui::DguiRect rect;   // 或由当前 DGUI layout 明确占用的区域
    /* 语义字段，不是 raw style */
};

struct DuctXxxResult {
    dgui::DguiInteractionResult interaction;
    /* 仅该控件需要的派生字段 */
};
```

禁止为了“统一”发明万能 `DuctXxxDesc` 基类或 widget 继承树。
禁止兼容 overload、`Legacy*`、`*V3`、`Compat*`。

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
| A Foundation | `UiMetricRole` → `DguiMetrics` | spacing 档、radius 档、stroke、标准 control / icon size | HierarchyHeaderHeight |
| B Recipe | 该标准组件的 desc / 内部 metric | Tab 的 indicator 厚度、Search 的 icon gap | 全局 Theme |
| C Product / Domain | 该产品 owner | Chrome 高度、StatusBar 高度、Timeline ruler、Graph pin、Thumbnail 比例 | Foundation |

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

`UiMetricRole::DockTabPadding` 在 Dock 解冻前不得被 UL 批次重新解释成普通 Tab padding。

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
Surface 自己画标准 Tab
Surface 自己画普通 PanelHeader
Surface 自己画普通 Row chrome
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
`DguiCanvas` / `dgui_draw` 原语。提取它们会制造第五层。

---

## 7. 一个概念一份实现

| 概念 | 完成后只准剩 | 当前重复（基线事实，不是授权继续） |
|------|--------------|------------------------------------|
| `WithAlpha` | `dgui_color` 一处 | 15 个文件各写一份 |
| Rect 合法性 | `dgui_layout` 一处 | 15 个文件各写一份 |
| Inset / Center / Align | `dgui_layout` | 各文件手算 `(h - size) * 0.5F` |
| 标准 Button 交互 + 视觉 | `dgui::Button` + `duct_button` | `duct_tool_rail` 手搓 HitTarget |
| 标准 Search | `dgui::SearchBox` + `DuctSearchField` | Hierarchy / Asset Browser / Project Manager 手绘 |
| 标准 PanelHeader | `DuctPanelHeader` | Console / Hierarchy / Animation / Material / Work Tray |
| Tab 视觉核心 | 一个 shared tab core | `duct_tab_bar` + `duct_workspace_tab_strip` |
| 普通 Row chrome | 一个 shared row foundation | Hierarchy / Inspector / Console / DenseRow |
| Raised / Inset relief | 批准的少量 recipe | `duct_raised_surface` / Inspector header / `duct_pane_surface` |
| Chrome 基础 | 共享 button / title / inset，不是万能 Chrome | 4 个 chrome 文件 |

Console 命令行 **不是** SearchField。它只共享更底层的 TextField / Input primitive。

Inspector 的 Transform / Vector / Asset / Enum 业务行继续存在。
禁止为了去重做 `UniversalRow`。

Tab 禁止 Mega Tab。共享视觉核心，拖拽 / close / overflow / dirty 分属特化。
`duct_dock_tab_style` 在 Dock 解冻前不是 Tab 家族消费者。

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
DguiStyle
DguiLayout
DguiControls
DuctButton
DuctTab
DuctPanelHeader
DuctSearchField
```

批次编号只存在于 `docs/plans/ui-language-convergence-plan.md`，写作 `UL-0` … `UL-13`。
代码注释里不要写 “UL-3 layout engine”。

---

## 9. Dock 冻结

本计划不修复、不收编、不删除 Dock。下列路径默认只读：

```
engine/ui/dgui/dgui_dock_*.h
engine/ui/dgui/dgui_dock_*.cpp
engine/ui/dgui/dgui_scoped_dock_layout.h
engine/ui/dgui/dgui_scoped_dock_layout.cpp
engine/ui/editor_widgets/duct_dock_tab_style.h
engine/ui/editor_widgets/duct_dock_tab_style.cpp
engine/ui/editor_widgets/duct_dock_empty_state.h
engine/ui/editor_widgets/duct_dock_empty_state.cpp
editor-app/app/workspace/editor_scene_workspace_docking.h
editor-app/app/workspace/editor_scene_workspace_docking.cpp
editor-app/app/workspace/editor_dock_region.h
```

唯一例外：某个冻结文件里的 `WithAlpha` / `IsFiniteRect` 局部拷贝，可在 `UL-1`
改成调用唯一 owner。除此之外改 Dock 文件 = 超出范围，停下。

---

## 10. 与既有冻结的关系

| 既有规则 | 本合同时效 |
|----------|------------|
| CV 计划“不做 DGUI / imgui_backend 替换” | 继续有效。本计划不是替换 host，不是重开 ImGui 隔离 |
| OVR-004 DGUI widget 级 API 冻结 | 继续有效。禁止新增 `Dgui*EditDesc` / `Dgui*NodeDesc`。允许在 `dgui_color` / `dgui_layout` / 既有 interaction 事实上做 primitive 收敛。产品 recipe 只进 `editor_widgets` |
| OVR-005 新模块准入 | 继续有效。本计划不得新增 engine 静态库 |
| OVR-007 视觉裁决权 | 继续有效。用户可见画法必须引用控件目录；目录没有的语义先问 |
| Track W / Dock 重做 | 独立问题。本计划不解冻 |

---

## 11. Agent 执行时必须停下的情况

出现下列任一情况，停止实现，向用户问一句具体问题：

1. 需要新的 Foundation 档位或新的颜色语义。
2. 需要新的标准控件家族，而 `control-catalog.md` 没有对应条目。
3. 无法判断一段绘制是标准 UI 还是领域 UI。
4. 正确收敛会改变用户可见外观，且目录没有批准该外观。
5. 看起来必须改 §9 冻结的 Dock 文件（除 UL-1 的 helper 替换）。
6. 看起来必须新增 `Dgui*EditDesc` 或新的 engine 库。
7. 两个现成 owner 都像对的，合同没写死。

禁止用“先做一个适配层以后再删”继续推进。

---

## 12. 批准栏

```
Status: draft — not approved
Approved by:
Approved date:
Approved commit:
```

只有用户能填写以上三行。Agent 填写视为违规。
