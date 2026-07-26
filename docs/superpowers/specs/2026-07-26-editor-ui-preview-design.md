# Editor UI Preview 设计稿

日期：2026-07-26
状态：设计已确认，待实施计划

## 目标

在编辑器里开一条 preview 路线，让 owner 在真实渲染环境里**反复微调 Editor UI 的视觉效果**，直到满意；之后按 Project Manager 的先例逐步迁移进正式代码。

Preview 就是设计效果图的地方，不是"粗糙占位"。`docs/reference/editor-ui/editor-workspace-concepts/duct-editor-industrial-workspace-concept.html`
只提供**信息架构**（什么放上面、什么放左边、什么放右边），不提供尺寸、配色或图标标准。

## 分工

- **工业标准（尺寸、间距、层级、密度）** 由 AI 依据业界惯例（VS Code / Unity / Blender）确定。
- **审美** 由 owner 人工审核。每一步必须 owner 点头才进入下一步。

这条分工是本设计的核心约束。一次性生成完整 UI 属于失败模式：走歪了要全部重来。

## 放在哪里

`duct_editor --editor-preview` —— editor-app 内的第二条渲染路线，在 bootstrap 分支进入独立
render path。app 本地代码，裸 ImGui draw list。

补充硬约束：该 HTML 不只是信息架构参考。其每个块的相对布局、块名称和用途均为本
preview 的权威输入；实现不得擅自合并、重命名、重排或改变用途。允许调整的是视觉语言、
精确尺寸、间距、颜色、字重和图标表现。特别是 HTML 中 Work Tray 横跨 Context Deck、
Viewport 与右侧信息栈的关系必须保留。

与 Project Manager preview 同构（`--pm-visual-preview` → `EditorBootstrap` → render path 分支）。

**不放 `labs/`**：`AGENTS.md:205` 规定 labs 只能向下依赖 `engine/`，不得 include `editor-app/`；
preview 需要 app 的 chrome、bootstrap、swapchain。PM 当年同样因此没用 lab。

**不上 DGUI**：收敛期冻结的是 widget 级 public API（`docs/engineering/project-coding-overrides.md:67`
OVR-004），canvas primitive 层（rect / line / text / icon / image / clip / hit-test / style scope）
明确未冻结。preview 直接用 draw list 绘制不违反任何现行规则。

## 实施节奏

### 第一步：九框骨架

只画区域边框 + 每框一行文字标名，验证比例和结构。

九个区域：菜单栏、主工具栏、上下文工具栏、左工具列、上下文面板、视口、右侧面板（树 + 属性）、
底部 tray、状态栏。

**不含**：图标、控件、内容、交互、hover 态。

Owner 审核点：区域比例对不对，视口够不够大，面板宽窄是否合适。

### 后续：一步一区

每次只做**一个区域**的内部细节，做完 owner 审核。不满意就在该区域内修改，不波及其他区域。

建议顺序由小到大，先看到效果：状态栏 → 左工具列 → 菜单栏 → 主工具栏 → 上下文工具栏 →
上下文面板 → 右侧面板 → 底部 tray → 视口内容。

每一区的顺序可在实施时按 owner 意愿调整。

## 工业标准起点值

第一步照此绘制。这些是审核的起点，不是终值；owner 审核时直接改数。

| 区域 | 尺寸 | 依据 |
| --- | --- | --- |
| 标题栏（含菜单） | 高 44 | 见下方「顶部结构」 |
| 主工具栏 | 高 34 | 20px 图标 + 上下留白 |
| 上下文工具栏 | 高 30 | 次级层级，低主栏一档 |
| 左工具列 | 宽 34 | 正方按钮，与主工具栏同高 |
| 上下文面板 | 宽 240 | 窄于 Unity Inspector（约 300） |
| 右侧面板 | 宽 320 | 树 + 属性两段共用 |
| 底部 tray | 高 30（收起） | 仅留标签条 |
| 状态栏 | 高 22 | VS Code 实际值 |

视口占据剩余全部空间。

### 顶部结构

标题栏与菜单栏**合为一行，高 44**：logo、File/Edit/View 菜单、项目名、窗口按钮同处一条。

- logo 可占 24–28px，有存在感而不挤压菜单文字。
- 44 高的窗口按钮接近 Windows 标准 caption 按钮高度（47）。
- HTML 概念稿的 26px 装不下 owner 期望的大 logo。

不采用 UE5 式双行（标题 + 独立菜单行，合计约 90）：多出的高度全部从视口扣除，垂直空间对编辑器代价过高。

注意：现有自绘 chrome 的绘制高度是 32（`engine/ui/editor_widgets/duct_window_chrome.h:13`、
`engine/ui/editor_framework/editor_chrome_controller.h:17`），preview 取 44 是在此基础上加高。
`WindowSizeConstraints::accessibleTitleBarHeight`（`engine/platform/window_chrome.h:29`，
editor-app 中设为 64）与此无关 —— 那是窗口被拖出屏幕时保证可抓回的可访问性下限，不是绘制高度。

## 第一期范围

Scene workspace 的静态外壳。

Materials / Animation / Profiler 在 HTML 概念稿中本就是占位符，preview 中同样只保留 workspace
标签位，不实现内部。

**推迟**：命令面板、toast、四视图分屏、object/geometry 编辑模式切换、tray 展开态内容、
所有交互行为。

## 资产依赖

### 图标

Owner 自行按其标准产出 SVG。HTML 概念稿内的 58 个 `<symbol>` **不采用**（不符合 owner 的图标标准）。

Preview 第一步不含图标；需要图标的区域先留空框。图标就绪后走现有管线接入：
`resources/source/design/icons/` → `editor_icons.manifest.json` →
`tools/ui_icon_atlas/build_editor_icon_atlas.py` → atlas + generated role headers → `UiIconRegistry`。

注意：若 owner 的图标是多色/带渐变的，`dgui::DrawIcon`（`engine/ui/dgui/dgui_draw.cpp:437`）
强制要求 tint role，会染成单色；preview 需走不染色的 `DguiCanvas::AddImage` 或等效 draw list 调用。

### 字体

当前主题最小字号为 `UiFontRole::Small` 14px、`Mono` 13px（`engine/ui/ui_theme/ui_theme.cpp:225-229`），
整套按 Project Manager 的宽松启动器尺度调校（`ControlHeight` 32、`RowHeight` 40）。

密集编辑器 chrome 需要 11–13px 正文。每个（字族，字重，字号）组合是一张独立烘焙的 atlas，
因此字号不能实时调整。

**第一步不需要处理字体** —— 骨架只有边框和标签。进入区域细节步骤后，按 PM2 先例**新增**
字号 role（而非修改现有 role，避免改变整个 Workbench 观感）。

下限：10px 是 1x DPI 下的实用下限，HTML 概念稿中的 8–9px 不采用。

## 从 Project Manager 迁移中吸取的约束

PM4 merge readiness review 在 80 个文件中查出 6 个 P1 阻塞项
（`docs/archive/plans/batch-pm4-project-manager-merge-readiness-remediation-spec.md`）。
以下四条直接适用：

1. **按区域分文件，每文件单一区域。** PM preview 是 2600 行单文件，后成为 SRP 高危修改热点（PM4-R13）。
2. **颜色与尺寸集中在单一 palette / metrics 结构体。** PM 当年散用 app 本地 `U8Color()` 字面量，
   两天后回填 theme token 时 churn 了 353 行。
3. **基线截图在 owner 确认效果之后才冻结。** PM4-R04：manifest 定义 68 个 case 而 git 中只有
   1 张文档自称过期的 PNG，对比器能运行但证明不了任何回归。
4. **DPI 偏移不得在物理坐标系中计算。** PM4-R05：逻辑偏移套用于物理 client 几何，150% DPI 下
   命中相邻控件，且被 Python 测试固化为脚本合同。

## 迁移路径（本期不执行）

效果确认后，按 PM 先例迁移：符号级台账 + 单一 owner 逐个抽取 + 最后独立的改名提交。
落点为 `engine/ui/editor_surfaces/`，widget 抽取推迟（PM3 同样推迟）。

本设计不涵盖迁移实施；迁移需独立的 spec 与计划。
