# Editor 正式 UI 迁移计划(Editor Product UI Migration Plan)

> Status: active macro plan;P0 未开工(2026-07-30 立项)
> 立项日期:2026-07-30
> 事实基线:`main@1d21c2cc` 对比 `codex/editor-ui-preview@3b27eb42`(2026-07-30 逐文件复核)
> Batch 前缀:`EUI`(Editor UI)
> 语言:中文(代码标识符英文)
> 关系:消费 `batch-ui0-editor-ui-foundation-reconstruction-spec.md` 建立的 DGUI 边界与 theme
> contract;**不**替代 UI0,不接管 Project Manager productionization

---

## 0. 一句话目标

把已获视觉批准的 `codex/editor-ui-preview` 视觉方向,落成正式 Editor 的产品 UI;
旧正式 Editor 视觉不承担任何兼容责任,直接删除。

**本计划解决的核心问题不是"preview 代码乱"**,而是:preview 与正式版使用**互不兼容的布局模型**
——preview 一次算出 13 个绝对 rect 并画进同一个 draw list;正式版把面板几何交给 ImGui dock 树。
这个模型冲突是"不知道怎么起手"的真实原因。本计划先消除它,再谈代码搬迁。

### 非目标(明确不在范围)

- **不做** multi-viewport 开关翻转 → 见 §7.1,独立批次
- **不做**可编辑 hierarchy / Delete → 触发 CV-6 激活门,见 §7.2
- **不做** Project Manager 产品迁移 → 归 UI0 §18 后继批次
- **不做** Materials / Animation / Profiler 三页的真实数据接入 → 见决策 3
- **不做** DGUI / imgui_backend 的替换或重构(沉没成本,遵循 CV-0 冻结策略)
- **不做** preview 分支合并进 `main` → 见决策 2

---

## 1. 四条锁定决策

以下四条已由用户在 2026-07-30 确认,是本计划的不可协商前提。执行者不得反向优化掉。

### 决策 1:布局模型 = 混合(chrome 带绝对 + 中间 dockspace)

```text
┌─ title chrome ────────────────────── 绝对,shell 直接画
├─ global toolbar ──────────────────── 绝对
├─ context toolbar ─────────────────── 绝对
├─┬──────────────────────────────┬───┐
│ │                              │   │
│r│      D O C K S P A C E       │   │  ← 真实 dock 树
│a│  viewport / scene / inspector │   │
│i│      / asset browser         │   │
│l│                              │   │
├─┴──────────────────────────────┴───┤ 绝对
└─ status bar ──────────────────────── 绝对
```

chrome 带(title chrome / global toolbar / context toolbar / tool rail / status bar)保持绝对布局。
preview 的 `BuildEditorUiPreviewLayout` rect 数学**只在 chrome 带存活**;中间工作区的 rect 计算
(含 `BuildEditorUiPreviewViewportCells` 的 quad-cell gap 重算)整块丢弃,几何交给 dock 树。

**理由**:dock 是明确保留需求;正式版已有 `EditorLayoutManager` + `DguiDockLayoutBlob` 持久化设施,
全绝对方案会让这套已建设施闲置,日后重新塞回代价更高。chrome 带两侧本来都是绝对的,天然对齐。

### 决策 2:preview 代码是视觉 oracle,不是迁移源

`codex/editor-ui-preview` **永不合并进 `main`**。它保持可运行(`--editor-preview`)作为像素参照物。
正式代码按新架构重写,视觉照 preview 抄。

**理由**:原地改造会把三笔债一次性焊进产品路径 ——
`editor_ui_preview_workspace.cpp` 单文件 5275 行、一个 `DrawContext` 串 83 个 `Draw*` helper;
`PreviewState` 约 60 个 fake 字段;68 处硬编码 `Srgb(...)`。
这也与仓库自己的 UI0 spec 一致(§6.3 把 fake preview 定为唯一视觉 oracle,§1.6 明确它不接产品 IO)。

**推论**:preview 分支的 checker 红状态被接受,因为它不合并。执行者**不得**为了让 preview 分支转绿
而扩 allowlist。

### 决策 3:v1 范围 = 仅 Scene 页

Materials / Animation / Profiler 保留 tab 但显示占位。Scene 页打通真实闭环:
document → viewport → hierarchy → inspector。

**理由**:范围可控,且最快验证整条产品路径通不通。四页全迁会在产品路径里留三页假数据,
容易被后续 agent 误当成已实现能力。

### 决策 4:不加 checker 例外

先补 DGUI 能力缺口,让产品代码天然不需要 `imgui.h`。**不得**把新文件加进
`tools/check_ui_architecture_boundaries.py` 的 `NATIVE_UI_ALLOWED_PATHS`。

**理由**:AGENTS.md 对临时例外明确不鼓励;例外一旦加上就长期留存。既然要迁移,补能力是必经之路。

---

## 2. 已验证的仓库事实

以下每条均在 2026-07-30 由源码直接复核。**执行者应先复验再依赖**(代码可能已变动),
但不得凭文档自述或记忆替代复验。

### 2.1 两侧现状

| 项 | preview(`codex/editor-ui-preview@3b27eb42`) | 正式版(`main@1d21c2cc`) |
|---|---|---|
| 入口 | `editor-app/main.cpp` `--editor-preview` → `RunEditorUiPreview` | `RunEditorBootstrap` |
| 规模 | `editor-app/app/preview/` 16 文件 / 7224 行 | `EditorShell` 288 行 + `editor_workbench.cpp` 1235 行 |
| 最大文件 | `editor_ui_preview_workspace.cpp` **5275 行** | `editor_render_path.cpp` 1423 行 |
| 布局 | `BuildEditorUiPreviewLayout` 一次算 13 个 rect | `DguiDockLayoutService::BeginDockspace` + dock 树 |
| 绘制 | `PreviewDrawList`(裹 raw `ImDrawList`)+ `DguiCanvas` 混用 | 纯 DGUI |
| 面板 | 无 panel 抽象,全在 workspace.cpp 里 | `EditorPanelRegistry` + 4 个 `IEditorPanel` |
| 状态 | `PreviewState` ~60 个 fake 字段 | 真实 document / command / tool |
| 视口 | `DrawViewportBackdrop` 画渐变 + 径向假网格 | `ViewportPanel` 接真实 `UiTextureHandle` |
| 测试 | 3 个小测试共 269 行,workspace.cpp 零覆盖 | `tests/unit/editor_app/` 6521 行 |

### 2.2 两侧已共用的地基(**不要重做**)

`EditorChromeController`(自绘标题栏 + hit-test region)、`ui_theme` token 系统、`DguiCanvas`、
`ui_icon_registry` / `imgui_icon_atlas`、`imgui_backend` 的 font/texture 管线。
preview 与正式版走的是同一套,迁移中原样复用。

### 2.3 checker 当前状态

```
python tools/check_ui_architecture_boundaries.py   →  exit=1, 239 处违规
```

分布:`editor_ui_preview_workspace.cpp` 213、`editor_ui_preview_typography.cpp` 11、
`editor_ui_preview_typography.h` 7、`editor_ui_preview_relief.h` 4、`editor_ui_preview_divider.h` 4。
`NATIVE_UI_ALLOWED_PATHS` 只放行了 `editor_ui_preview_surface.cpp`。
按决策 2 + 决策 4,这个红状态**保持不动**。

---

## 3. DGUI 能力缺口清单(P0 的全部依据)

preview 绕不开 `imgui.h` 的**全部**原因如下。这是 P0 的验收清单,逐项闭合。

### 3.1 canvas 图元

`DguiCanvas` 现有:`AddRectFilled` / `AddRect` / `AddLine` / `AddCircleFilled` / `AddText` /
`AddTextClipped` / `AddImage` / `AddImageQuad` / `BeginClipScope`。

preview 在 `PreviewDrawList`(`editor_ui_preview_workspace.cpp:258-384`)额外用到、DGUI **缺失**的:

| 缺失 API | preview 用途 |
|---|---|
| `AddRectFilledMultiColor` | viewport 背景渐变、relief |
| `AddEllipseFilled` | 图标/指示器 |
| `AddBezierCubic` | material node 连线 |
| `AddConvexPolyFilled` | 箭头 / 三角形指示器 |
| `AddCircle`(描边) | 现只有 `AddCircleFilled` |
| `AddRect` 的 corner / `ImDrawFlags` | 单边圆角 |
| 非 scope 式 `PushClipRect` / `PopClipRect` | 现只有 RAII `BeginClipScope`,嵌套裁剪写法受限 |

### 3.2 输入面

| 缺失 | 证据 |
|---|---|
| `DguiKey` 只有 `Escape` 一个枚举值 | `dgui_controls.h:92-94`;preview 有 10 处 `ImGui::IsKeyPressed` |
| 无 `SetMouseCursor` | preview 2 处(splitter / resize 光标) |
| 无任意 rect hover | preview 4 处 `ImGui::IsMouseHoveringRect` |
| 无鼠标滚轮 | preview 靠 `ImGui::GetIO()` 13 处读取 |

已有、**不算缺口**:`DguiInteractionResult`(`dgui_id.h:17-24`)已覆盖
pressed / doublePressed / hovered / active / focused / edited。

### 3.3 字体 role

`UiFontRole` 只有 5 个:Title / Heading / Ui / Small / Mono(`ui_theme_tokens.h:120-126`)。
preview 实际需要 10 / 11 / 12px Regular + SemiBold 12,靠 `EditorUiPreviewTypography` 直接持
`ImFont*` 按 logical size 取(`editor_ui_preview_typography.h`)。

**已完成的部分**:preview 分支已在 `imgui_font_assets.cpp` 加了对应 baked 条目(reserve 8→12)。
缺的是 role 枚举与 theme 侧的 role→size 映射。

**硬约束**:字号必须是 baked 的。renderer 故意不 advertise
`ImGuiBackendFlags_RendererHasTextures`(见 `imgui_font_atlas.cpp`),atlas 只在 init 上传一次,
未 baked 的字号会光栅化出永远到不了 GPU 的 glyph —— 表现为文字缺失或发虚。

### 3.4 坐标空间

preview 有 `EditorUiPreviewCoordinateSpace`(logical→output 缩放,`editor_ui_preview_layout.h`),
`DguiCanvas` 只有 `FramebufferScale()`,没有对等的变换类型。
`PreviewDrawList::AddText` 里还有按 framebuffer scale 做的整像素对齐(`std::round`),
这套文字对齐逻辑需要在 DGUI 侧有归属,否则迁移后文字会发虚。

### 3.5 dock node + tab bar 样式契约(混合布局的**关键阻塞项**)

| 缺失 | 证据 |
|---|---|
| `DguiDockspaceDesc` 零个 dock node flag | 只有 `stableId` / `size` / `deferSubmissionForLayout`(`dgui_dock_layout_service.h:14-20`) |
| dockspace 用默认 flags 提交 | `dgui_dock_layout_service.cpp:266` `ImGui::DockSpace(nativeId, ImVec2{...})` |
| theme 缺 tab 全状态 token | 只有 `TabInactive`、`DockTabPadding`;缺 active / hover / unfocused-active / tab bar 背景 |
| 无 separator 宽度控制 | preview `viewportCellGap = 2.0F`、`contextToolbarTopGap = 1.0F`,ImGui dock 默认分隔条远宽于此 |

**关键判断**:preview 手绘的局部 tab 条(`kWorkTrayTabs` = Asset Browser / Console / Output,
带图标 + 固定宽度,`editor_ui_preview_workspace.cpp:3594`;以及 Scene / Layers / Sets)
**语义上就是 dock tab bar** —— 它们的作用正是给同一位置的多个面板分组。

混合布局下必须让它们成为**真实 dock tab bar** 并样式化到与 preview 一致,**不得**继续手绘。
否则得到的是 dock 参与不进去的假 tab:拖一个面板进 tray 组,什么都不会发生。

这是 P0 三项里唯一有可行性风险的一项 —— 若证明 dock tab bar 无法样式化到 preview 的紧凑度,
混合布局边界需回退一格(tray 组改为非 dockable 的固定 tab 区)。**因此建议 P0-2 先行探路**。

### 3.6 不算缺口的项

91 处 `ImGui::PushID` / `PopID`:`DguiIdScope`(`dgui_id.h:26-45`)已存在,纯机械替换。

---

## 4. 主题债

theme 层已是 token 驱动,这部分很干净:`MakeEditorUiPreviewThemeSource()`
(`editor_ui_preview_theme.cpp`)覆盖 27 个 token,`workspace.cpp` 消费 29 个
`UiColorRole`。直接毕业成正式 theme source 即可。

**但** `editor_ui_preview_workspace.cpp` 里还有 **68 处 `Srgb(数字)` 硬编码**
(`surface.cpp` 另有 8 处)。原样迁移就是一批不可换肤的死值。分类处置:

- viewport 背景渐变、透视假网格线(`DrawViewportBackdrop`,`:1897-1921`):
  **直接删除,不转 token,也不保留为空场景 fallback**。详见 §4.1
- 其余全部收成 token,或收成有明确 owner 的 widget-local 常量

### 4.1 假 viewport 背景直接删除 —— 无能力缺口(2026-07-30 复验)

preview 的 `DrawViewportBackdrop` 画的是渐变地平线 + 径向假透视网格。产品里**不要假东西**,
viewport 接真实 scene。删除它不留任何缺口,因为真实设施已经在产品路径上跑:

| 能力 | 现状 |
|---|---|
| 解析网格 | `render_overlays::AnalyticGridOverlayPass`(`engine/rendering/overlays/analytic_grid_overlay.{h,cpp}`)已存在;`editor_render_path.cpp` ~:583 创建、~:602 注册为 overlay pass、~:745-751 每帧由 `EditorWorkbench::BuildAnalyticGridOverlayConfig()` 重配、~:1071 关闭 |
| viewport 清屏色 | `TraditionalGeometryBackend::SetClearColor`(`traditional_geometry_backend.cpp:2387`)可配;`editor_render_path.cpp:572` 已用 `EditorViewportController::BuildPreviewClearColor()` 消费 |
| 环境/IBL 注入 | `SetEnvironmentOverride` + `RenderRuntimeEnvironmentOverride`;`editor_render_path.cpp:578` 已用 `BuildPreviewEnvironmentOverride()` 消费 |
| overlay 注册接缝 | `ConfigureOverlayPasses(render::RenderOverlaySetDesc)`,不需要手工往 frame graph builder 上追加 pass |

**因此**:空场景在正式 Editor 里显示的是**真实解析网格 + 真实清屏色 + 真实环境**,
不是画出来的假透视。执行者**不得**因为"空场景看起来太空"而把假背景搬进产品,
也不得新造第二套假网格。

`docs/reference/editor-ui/editor-ui-preview-visual-handoff.md`(下称 handoff)§7 记录了 preview palette
基线表,是 token 毕业的输入。§3-§6 的表面层级 / divider / 选中态规则是视觉验收依据,
迁移中**不得**因为实现方便而偏离。

> **handoff 来源说明**:该文档原本只存在于 `codex/editor-ui-preview` 分支的
> `docs/archive/editor-ui-preview/` 下。因本计划把它当作活跃的视觉验收依据,
> 而 `docs/README.md` 规定活跃文档不得引用 `archive/`,已于 2026-07-30 按决策树
> 归入 `docs/reference/editor-ui/`(视觉基线参照表)。内容未改动。

---

## 5. 混合布局带来的两处行为重定义

preview 的这两个行为是绝对布局的产物,进 dockspace 后必须重新定义。在 P1 一次定掉。

### 5.1 work tray drawer 覆盖 viewport → 改为底部 dock node

preview 里 tray 是画在 viewport **上面**的浮层(`trayDrawerHeight = 300.0F`),
还专门截断了 viewport 的 hit rect(`occludedBottom`,`:2135-2137`)防止全 cell invisible button
吞掉 drawer 的点击。

**定为**:进 dockspace 后 tray 是底部 dock node,viewport 被挤上去而非被盖住。
`occludedBottom` 那套 hit rect 截断逻辑随之删除。

**理由**:dock node 是语义正确的形态;有真实 viewport 内容后,浮层 drawer 反而挡视野。

### 5.2 context deck 折叠回收 viewport 宽度 → 改为普通 dock resize

preview 里 deck 折叠后重算 quad cells(`BuildEditorUiPreviewViewportCells` 存在的理由,
见 `editor_ui_preview_layout.h` 注释)。

**定为**:dockspace 下这就是普通 dock 节点 resize,`BuildEditorUiPreviewViewportCells`
及其 gap 重算整块丢弃。viewport 四分屏若保留,由 viewport panel 内部实现,不参与 dock 树。

---

## 6. 批次分解

提交策略遵循 UI0 §12:按**完整范围**切分,禁止一个控件一次提交。

### EUI-P0-2 — dock node + tab bar 样式契约(**建议先行**)

**为什么先做这个**:P0 三项里唯一有可行性风险的一项。先探明它比先做两个稳的更有信息量;
若它证伪,决策 1 的边界要回退,而回退成本随 P1/P3 推进急剧上升。

范围:
- `DguiDockspaceDesc` 增加 dock node flag 面(至少覆盖 tab bar 抑制、central node passthru、
  separator 宽度),native flag 不跨 DGUI 边界
- theme 补 tab 全状态 token(active / hover / unfocused-active / tab bar 背景)+ separator 宽度 metric
- `dgui_dock_layout_service.cpp:266` 的 `ImGui::DockSpace` 调用消费新 flag

**验收(硬标准)**:
1. dock tab bar 能画成 preview `kWorkTrayTabs` 的样子:带图标、固定宽度、选中态用弱填充
   而非橙色上下轨(handoff §5:"Ordinary local tabs use a subtle selected fill without
   orange top/bottom rails")
2. 拖一个面板进该 tab 组,**真的**变成一个新 tab
3. 节点间距能压到 preview 的 1-2px 量级
4. checker 保持绿;native flag 未泄漏到 DGUI 之上

**若验收 1 或 3 失败**:停止,回报用户,不要自行改视觉去迁就实现。见 §9 停止条件。

### EUI-P0-1 — DGUI 能力闭合

范围:§3.1 canvas 图元、§3.2 输入面、§3.3 字体 role、§3.4 坐标空间。
纯加 API + 单测,**不碰任何产品视觉**。

**验收**:每项新 API 有单测;`tests/unit/dgui/` 覆盖;
反向证明 —— 用新 API 重写 preview 的一个代表性 helper(建议 `DrawInspectorField`),
证明它不再需要 `imgui.h`。该证明代码写在 `tests/` 下,不进产品树。

### EUI-P0-3 — theme 毕业

范围:27 个 preview token override 进正式 theme source;§4 的 68 + 8 处硬编码按分类处置。

**验收**:`workspace.cpp` 等价视觉可由 token 完全驱动(除明确豁免的 viewport-local 常量);
`test_editor_ui_preview_theme.cpp` 的等价断言迁到正式 theme 测试。

> P0 三项互相独立,可并行。但 P0-2 的结论决定 P1 是否成立,建议它先落地。

### EUI-P1 — shell 骨架(交付空壳)

范围:`EditorShell` 换成 preview 的 chrome 结构。五条 chrome 带绝对布局、视觉完成;
中间开 dockspace,里面是空 panel。同批删除旧 `DrawEditorCaption` / `DrawCertifiedShellBar`
/ `DuctShellBar` 那套旧 chrome 实现。

同批定掉 §5.1 / §5.2 两处行为重定义。

**验收**:
- 五条 chrome 带在 100% / 150% DPI 下与 preview 截图一致
- dockspace 可拖拽、layout 经 `EditorLayoutManager` 持久化并跨重启恢复
- 旧 chrome 代码路径已删除,不是留着不调用

**刻意不做**:panel 内容。这一批的产物是能跑起来的空壳,视觉对得上但里面是空的。

### EUI-P2 — widget 提取

范围:preview 的 83 个 `Draw*` helper 按"是否跨页复用"筛。

- 跨页复用的进 `engine/ui/editor_widgets/`,例:`DrawInspectorField`、`DrawSectionHeader`、
  `DrawTextButton`、`DrawSwitch`、`DrawPanelHeaderSurface`
- 页面专用的留 surface 层;Materials / Animation / Profiler 专用的
  (`DrawMaterialNode`、`DrawProfilerDeck` 等)**v1 直接不做**

同批清理 `editor_widgets` 里未被选中的旧 widget。

**验收**:新 widget 有单测(`tests/unit/editor_widgets/`);checker 绿;
新 widget 零 `imgui.h` 依赖。

### EUI-P3 — Scene 页落位

范围:viewport / hierarchy / inspector / asset browser 四个 `IEditorPanel` 实现,
注册进 `EditorPanelRegistry`,接真实 document。`PreviewState` 字段逐个换成真数据源。

**硬约束**:hierarchy **保持只读**。见 §7.2。

**验收**:
- 打开真实项目 → 场景加载 → hierarchy 显示真实实体树 → 选中 → inspector 显示真实反射属性
  → 改属性 → viewport 反映变化 → 保存 → 重开一致
- asset browser 接真实 VFS,不是 `kAssetCards` 假数据
- Materials / Animation / Profiler tab 存在但显示明确占位,**不得**伪装成已实现
- **viewport 显示真实 scene**:空项目下是真实解析网格(`AnalyticGridOverlayPass`)+
  真实清屏色,不是 preview 的假渐变背景。§4.1 的假背景已删除且未以任何形式回归

### EUI-P4 — 删旧

范围:旧 editor 视觉全部残留、P2 未选中的旧 widget、`--editor-preview` 入口、
`editor-app/app/preview/` 整个目录、`NATIVE_UI_ALLOWED_PATHS` 里的
`editor_ui_preview_surface.cpp` 例外、`ALLOWED_IMGUI_CMAKE_PATHS` 里的
`editor-app/app/CMakeLists.txt` 例外。

**前置**:用户确认 Scene 页视觉已达标。preview 作为 oracle 的价值在此之前不得移除。

---

## 7. 刻意排除的两个风险轴

这两项与本计划撞同一批设施,混进来会让回归定位困难。排在 P4 之后,各自独立立项。

### 7.1 multi-viewport 开关

现状:backend 侧已完成(`batch-m1-platform-multi-window-foundation-spec.md` 记录 M1-0~M1-E
工程实现与 Windows Vulkan/D3D12 自动认证已过),但正式 editor 是关的:

```
editor-app/app/render/editor_product_ui_backend.cpp:81
    desc.multiViewportPolicy = imgui_backend::MultiViewportPolicy::Disabled;
```

只有 `labs/multi_window_lab/multi_window_lab_render_path.cpp:347` 开 `Required`。

翻这个开关牵扯 DPI rebuild(UI0 §10.4 的五步序列)+ dock blob 恢复,与 P1/P3 是同一批设施。
**不要**在本计划内翻。

### 7.2 CV-6 激活门(可编辑 hierarchy / Delete)

按 `docs/plans/batch-cv-6-delete-subtree-snapshot-spec.md` 与
`convergence-remediation-plan.md`:新 UI 一旦带**可编辑 hierarchy 或 Delete**,
必须与 `DeleteEntityCommand` + ECS 通用组件快照 + Scene 事务恢复**同一 merge group** 交付。

`hierarchy_panel.h` 现在显式声明 "Read-only Scene Hierarchy panel"。
**P3 保持这个只读性质**,即可绕开该门。若产品需要可编辑 hierarchy,单独立项并激活 CV-6。

---

## 8. 验证门

### 8.1 每批必过

```powershell
# 构建(默认 MSVC + Ninja)
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

# UI 架构边界
python tools/check_ui_architecture_boundaries.py
python -m pytest tools/tests/test_check_ui_architecture_boundaries.py

# 相关单测
ctest --preset debug-msvc-vcpkg-ninja -R "dgui|editor|ui_theme|imgui_backend"
```

架构文档若改动 front-matter,按 AGENTS.md 走 archmap 四步。

### 8.2 视觉验收(P1 / P2 / P3)

按 handoff §8 的检查清单逐项对比 preview 截图,至少覆盖:
三条顶层带全宽表现;Scene 树与 Context Inspector 的分离;Asset Browser 的 tab 条 / 命令行 /
Sources splitter / grid-list 两模式 / 双向滚动;左 tool rail 短分隔;Inspector Section relief;
几何或线位置有变则 100% + 150% DPI 都看。

### 8.3 构建成本约束

handoff §8 记录:该开发机上生成的 build tree 曾超过 100 GB。
视觉迭代时只构建 `duct_editor` target,不做全 workspace 构建:

```powershell
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- `
  .\tools\with_msvc_env.ps1 cmake --build `
  --preset debug-msvc-vcpkg-ninja --target duct_editor
```

---

## 9. 停止条件

命中任一条即停止并回报用户,**不得**自行降级或绕过:

1. **P0-2 验收 1 或 3 失败** —— dock tab bar 无法样式化到 preview 的形态或紧凑度。
   决策 1 的边界需回退,这是用户决定,不是执行者决定。
2. **发现某个 preview 视觉效果无法在不加 checker 例外的前提下实现** —— 报缺口,
   不要加 allowlist(决策 4)。
3. **P3 发现某个 panel 需要可编辑 hierarchy 才能闭环** —— 触发 CV-6,见 §7.2。
4. **视觉细节的目标状态有歧义** —— handoff §9 明确要求:
   "ask for clarification before changing a visual detail whose requested target is ambiguous"。
5. **需要改动正式 Project Manager theme 或视觉来迁就 Editor** —— PM 不在本计划范围。

---

## 10. 完成定义

- 正式 Editor 的 Scene 页视觉与 preview 一致,并经用户确认
- 五条 chrome 带绝对布局 + 中间真实 dockspace,layout 跨重启恢复
- Scene 页四个 panel 接真实 document,hierarchy 只读
- Materials / Animation / Profiler 显示明确占位,未伪装成已实现
- 产品树内零假数据:假 viewport 背景、`PreviewState`、`kAssetCards` 等全部未随迁
- 旧 editor UI 视觉实现已删除,不是留着不调用
- `editor-app/app/preview/` 已删除,checker 的两处 preview 例外已移除,checker 绿
- multi-viewport 仍为 `Disabled`(本计划不翻)
- 本计划移入 `docs/archive/`

---

## 11. 执行者须知

1. **本计划的事实基线可能已过时**。§2 / §3 的每条 file:line 引用在依赖前先复验。
   代码与 git 是唯一事实来源,不采信本文档或任何文档的自述。
2. **四条锁定决策不得反向优化**。若认为某条有问题,回报用户,不要自行改。
3. **preview 分支只读**。不修它、不合它、不为它转绿 checker。它是参照物。
4. **本阶段不使用 skills / Superpowers workflow**(handoff §9 末尾的既有约束)。
5. **产品树内不留假东西**。这是本计划的一条通则,不只针对 §4.1 的假背景:
   宁可显示明确的"未实现"占位,也不要画一个看起来能用的假界面。
   假数据、假渲染、假交互一旦进产品路径,后续 agent 会把它当成已实现能力继续往上盖。
   占位与假实现的区别是:占位**明说**自己是占位。
6. 本计划是宏观计划。若某批次需要更细的可执行 spec,按 `docs/README.md` 命名为
   `batch-eui-<n>-<topic>-spec.md` 放在 `docs/plans/`。
