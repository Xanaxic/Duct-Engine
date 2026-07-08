---
id: editor-widgets
layer: 8
title: Editor Widgets
status: v0
path: engine/ui/editor_widgets/
group: editor-ui
cmake_targets: [duct_editor_widgets]
depends_on: [core, imgui-theme, ui-runtime, dgui]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L8: Editor Widgets

## 职责

无状态可复用 ImGui 控件助手：button primitive、certified product widget composition、
gizmo adapter（ImGuizmo 封装）、vec3 拖拽器、颜色色块、资产拾取拖放目标等。
纯呈现层——无引擎 ECS/Scene 状态，不拥有产品 workflow、命令执行、project IO 或消息生命周期。

第三方 UI header 隔离边界：ImGuizmo 头文件（`extern/imguizmo/`）只作为 PRIVATE include
出现在本模块实现文件（`editor_gizmo.cpp`、`editor_view_gizmo.cpp`）中，对外接口不暴露
ImGuizmo 类型。这是 §19.4 compile-boundary 要求。

`ui-runtime` / `imgui-theme` 被 PUBLIC 链接，使 button / gizmo / view-gizmo widget 能读取
borrowed draw context 与 theme color role。`duct_dgui` 被 PRIVATE 链接，用于 button / status
兼容 API 的 Duct-owned visual composition；DGUI 类型不进入 `duct_editor_widgets` public headers。

## 约束

- 禁止包含 `engine/application/` 头文件
- 禁止包含 `engine/ecs/`、`engine/scene/` 头文件
- 禁止包含 `engine/rendering/vulkan/` 头文件
- ImGuizmo 头文件只能在本模块实现文件中 include，不得泄露到公共头文件

## 当前 v0

- `DuctTextButton` / `DuctIconButton` / `DuctToolButton`：Button primitive API。调用方通过
  `DuctButtonDesc` 声明 primary / secondary / danger 变体、selected / disabled 状态以及
  icon role。内部组合 DGUI `Button` / `IconButton`，并把现有 editor widget contract 显式映射到
  DGUI variant / selected / disabled / icon / size 字段。颜色只读取 `UiDrawContext.theme` 中的
  `EditorThemeRuntimeStore`；缺 theme、空
  store、非法 button variant、缺 icon registry、缺 raster atlas role、无 live ImGui context
  均返回 `Result Err`，不做文字、空白或字体 fallback。`DuctIconButton` / `DuctToolButton`
  经 DGUI icon draw path 使用 registry 返回的 packed texture id + UV rect 显式绘制 atlas image，
  并用 theme/DGUI text role tint。按钮状态矩阵固定为：

  | 状态 | 背景 | 边框 | 文字 / icon tint |
  |------|------|------|------------------|
  | normal | variant base | `Border` | `TextPrimary` |
  | hover | variant hovered | `Border` | `TextPrimary` |
  | pressed | variant active | `Border` | `TextPrimary` |
  | selected | `AccentActive` | `SelectionOutline` | `TextPrimary` |
  | disabled | `PanelBgAlt` | `Border` / `SelectionOutline` | `TextDisabled` |

  `Primary` 使用 `Accent` 状态族，`Secondary` 使用 `Header` 状态族，`Danger` 使用
  `Error` 状态族；widget 层不得写局部 RGB 常量。
- `DuctToolbarState` / `DuctToolbar` / `DuctToolbarItem`：generic selectable toolbar primitive
  API。widget 层只认识非零 `DuctToolbarItemId`，不定义 Select / Translate / Rotate / Scale 等
  产品工具枚举；产品工具列表由 editor framework/app 调用方转换成 item desc。selected 状态在
  ImGui 绘制路径中通过 theme token 绘制可见 stripe。`ActivateToolbarItem` 是纯状态 helper，
  disabled item 激活会返回 `Result Err` 且不改变 active item；缺 item id 或缺 label 均返回
  `Err`。`DuctToolbar` 统一绘制 item 序列和水平布局，toolbar 本身不依赖 Scene、ECS、
  editor-framework、editor-app、runtime-app 或 labs。如果调用方请求 icon / icon+text 视觉但
  raster atlas 未接线，错误由 button primitive 显式传播，不做 fake icon fallback。
- `DuctShellBar` / `DuctShellBarMetricsFor`：certified shell chrome container API，供
  `EditorShell` 绘制 caption/menu、toolbar、status bar 容器。widget 只绘制 DGUI surface 并返回
  caller-owned content rect / padding / height；不拥有菜单命令、工具状态、dock layout、project
  session 或 status 文案。缺 theme、空 theme store、非法 kind、无 live ImGui window、无效尺寸均返回
  `Err`；shell 可用 metrics query 预留 status bar 高度，避免 framework 复制 DGUI spacing 规则。
- `DuctStatusPill`：status/chrome primitive API。保留原有 `DuctStatusPillDesc` color-role public
  contract；内部解析 DGUI style 后把调用方传入的 fill/text/border theme roles 显式投影到 DGUI
  surface/text/stroke roles，再组合 DGUI draw primitives。缺 theme、空 store、缺 label 或无 live
  ImGui context 均返回 `Result Err`。产品 shell 用它绘制状态栏，不在 `editor-app` 直接硬编码颜色或
  placeholder 文本。
- Showcase widgets（Batch 4，Project Manager 视觉还原）：`DuctBadge`、`DuctTabBar`、
  `DuctProjectCard` 已毕业为 engine 侧 public API，公共 header 只消费 `ui_runtime::UiDrawContext`、
  theme/icon role 与 product-facing desc/result；不暴露 DGUI/ImGui 类型。`DuctBadge` 绘制胶囊
  (Inset surface + 居中文字)，`DuctBadgeKind` 的 Tech/Info 复用中性蓝 `Info` role，Warning/Error
  复用现有 role，Neutral fallback 到 Subtle/Secondary；颜色只从已解析的 DGUI role 取，不写局部
  RGB。`DuctTabBar` 是 generic selectable tab primitive，active item 底缘绘制 2px `Accent`
  下划线，`ActivateTabBarItem` 是纯状态 helper，disabled item 激活返回 `Err` 且不改 active id，
  缺 item id / label / 空 item span 均返回 `Err`；item 间只在内部调用 `SameLine()`，不泄漏 trailing
  same-line。`DuctProjectCard` 是高卡片行（缩略图占位 + 名称/路径/meta 双三行文字 + tag 组 +
  可选 status badge + favorite 标记），全行是单一 `InvisibleButton` 交互单元，其余为 pure
  drawlist（不使用 cursor-flow badge，避免与 `SetCursorScreenPos` 冲突触发 ImGui 边界断言）；
  selected 时绘制左缘 `Accent` 竖条，tag/status 用与 `DuctBadge` 同构的 role 映射直接画进 draw
  list；desc validation（缺 name/path stable label、非法 tag/status kind、缺 icon registry、
  非负几何）先于 runtime draw，disabled 卡片绘制但不报告 click，不泄漏 trailing same-line。
  `DuctProjectCardDesc::style` 是可选的 `const DuctProjectCardStyle*` 几何 override（缩略图占比、
  行间距比例、最小行高倍数、accent 竖条宽度、favorite 星形内径比），默认 `nullptr` 走内置常量，
  与旧行为像素一致；产品调用方保持不传，仅设计期工具（`labs/ui_lab` widget inspector）传入
  可变 style 以便免重编译实时调节。这三个 widget 只依赖
  theme/DGUI，不依赖 Scene、ECS、editor-framework、editor-app 或 labs；整页组装（tab 栏 + 工具行 +
  卡片列表 + 详情面板 + 状态栏）目前只存在于 `labs/ui_lab` 的 showcase surface，未回迁到正式
  `project_manager_surface.cpp`。
- DGUI migration contract（current）：button / status 已迁移到 DGUI composition，且保持 disabled
  item 不可激活、缺 raster icon 显式 Err、theme-only styling 等现有 public 行为。toolbar 继续通过
  existing button API 间接使用 DGUI；gizmo / viewport adapter 这类 editor-specific helper 仍由
  `duct_editor_widgets` 拥有。
- Certified product widgets（Batch 3）：`DuctPanelHeader`、`DuctEmptyState`、
  `DuctFeedbackBanner`、`DuctToastStack`、`DuctModalSurface`、`DuctProjectRow` 和
  `DuctViewportOverlay` 已毕业为 engine 侧 public API。公共 header 只消费
  `ui_runtime::UiDrawContext`、theme/icon role、以及 product-facing desc/result structs；DGUI 类型、
  ImGui draw-list 类型和 ImGui id 不进入 public contract。实现内部组合 DGUI `DenseRow` / `Card` /
  `StatusBadge`、现有 `DuctTextButton` / `DuctIconButton` / `DuctToolButton` 和 DGUI draw primitives。
  `DuctPanelHeader` 的 `width` 是整个 grouped header 的占用宽度，包含 leading icon、状态 badge 和
  action rail；实现会先预留右侧 rail，再绘制左侧 dense row，并且不向调用方泄漏 trailing `SameLine()`。
  `DuctFeedbackBanner` 的 `width` 是整个 grouped banner 的占用宽度，包含 severity badge 和 optional
  action rail；实现先预留右侧 rail 再绘制 message row，并且不向调用方泄漏 trailing `SameLine()`。
  severity badge label 与 message 分离；未提供自定义 severity label 时使用 Info/Warning/Error/Success
  默认文案，避免把长诊断重复画进 badge。`DuctModalSurface` 支持最多三个 caller-owned action
  slot，供 dirty decision 等产品 modal 表达 Save / Discard / Cancel 一类三分支决策；它会返回
  default-focus / confirm / cancel action id 映射，并拒绝没有明确产品策略的 modal stacking
  (`activeModalDepth != 1`)，但仍不拥有 workflow state 或命令执行。`DuctWindowChromeButtonStrip`
  返回 titlebar、button strip 和各 caption button 的
  本帧逻辑 rect，产品 chrome controller 用这些 rect 构造 OS hit-test provider，避免视觉 rect 与
  platform hit-test 漂移。`DuctViewportOverlay` 在内部 group 中绘制 badge/stat/action
  strip，只在同组 item 之间调用 `SameLine()`，不得把 trailing same-line 状态泄漏给调用方的下一个控件。
  caller 继续拥有 workflow state：toast 消息与生命周期、modal open/close 与 command execution、
  Project Manager 的 `ProjectId` / path validation / index IO、Shell active tool 与 panel ownership 均不在
  widget 层持久化。widget result 只返回本帧 click/hover/active 与 caller-provided non-zero
  `DuctWidgetActionId`；不保存 texture id、ImGui id、row index 或 path hash 作为身份。
- Certified product widget error contract：desc validation 先于 runtime draw；缺 theme、空 theme store、
  缺 icon registry、缺 raster icon role、非法状态枚举、缺 stable label、无 live ImGui context /
  active window 均返回 `Result Err`。disabled action 会绘制 disabled visual，但不会产生 clicked action。
  长 label/path/status 通过 certified row/card text clipping 处理，产品层不需要本地截断 hack。
- `EditorGizmo`：ImGuizmo translate/rotate/scale adapter。公共接口接收 view/projection/object
  matrix 与 viewport rect，返回 changed object matrix；ImGuizmo API 仅在实现文件中调用。
- `EditorViewGizmo`：基于 ImGuizmo `ViewManipulate` 的方向 cube 控件。
- `EditorViewportRect`：viewport 区域尺寸/位置数据类型，供 gizmo 定位使用。
- `gizmo_matrix_adapter`：Duct `duct::math::float4x4` column-major storage 与 ImGuizmo flat
  matrix 的单一转换边界，避免 widget 各自维护转置逻辑。
- ImGuizmo 以真实上游源 vendored 到 `extern/imguizmo/`，pin commit:
  `be8aa4aeab86b402701c8c1df011bd8cd776760b`。
