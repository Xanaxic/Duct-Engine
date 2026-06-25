---
id: editor-widgets
layer: 8
title: Editor Widgets
status: v0
path: engine/ui/editor_widgets/
group: editor-ui
cmake_targets: [duct_editor_widgets]
depends_on: [core, imgui-theme, ui-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L8: Editor Widgets

## 职责

无状态可复用 ImGui 控件助手：button primitive、gizmo adapter（ImGuizmo 封装）、
vec3 拖拽器、颜色色块、资产拾取拖放目标等。纯呈现层——无引擎 ECS/Scene 状态。

第三方 UI header 隔离边界：ImGuizmo 头文件（`extern/imguizmo/`）只作为 PRIVATE include
出现在本模块实现文件（`editor_gizmo.cpp`、`editor_view_gizmo.cpp`）中，对外接口不暴露
ImGuizmo 类型。这是 §19.4 compile-boundary 要求。

`ui-runtime` / `imgui-theme` 被 PUBLIC 链接，使 button / gizmo / view-gizmo widget 能读取
borrowed draw context 与 theme color role。

`duct_dgui` 是 planned 的下层视觉 facade。当前 `duct_editor_widgets` 还没有迁移到 DGUI because
`duct_dgui` target 尚不存在；后续 certified widgets 可以在保持 editor-specific public contract 的
前提下组合 DGUI primitives。文档或产品面不得把现有 button / toolbar / status primitives 描述为
已经由 DGUI 实现。

## 约束

- 禁止包含 `engine/application/` 头文件
- 禁止包含 `engine/ecs/`、`engine/scene/` 头文件
- 禁止包含 `engine/rendering/vulkan/` 头文件
- ImGuizmo 头文件只能在本模块实现文件中 include，不得泄露到公共头文件

## 当前 v0

- `DuctTextButton` / `DuctIconButton` / `DuctToolButton`：Button primitive API。调用方通过
  `DuctButtonDesc` 声明 primary / secondary / danger 变体、selected / disabled 状态以及
  icon role。颜色只读取 `UiDrawContext.theme` 中的 `EditorThemeRuntimeStore`；缺 theme、空
  store、非法 button variant、缺 icon registry、缺 raster atlas role、无 live ImGui context
  均返回 `Result Err`，不做文字、空白或字体 fallback。`DuctIconButton` / `DuctToolButton`
  使用 registry 返回的 packed texture id + UV rect 显式绘制 atlas image，并用 theme text
  color tint。按钮状态矩阵固定为：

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
- `DuctStatusPill`：status/chrome primitive API。只读取 `UiDrawContext.theme` 与 theme color/spacing
  roles；缺 theme、空 store、缺 label 或无 live ImGui context 均返回 `Result Err`。产品 shell 用它
  绘制状态栏，不在 `editor-app` 直接硬编码颜色或 placeholder 文本。
- DGUI migration contract（future）：当 `duct_dgui` target 存在并通过 UI Lab 认证后，button、
  toolbar、status、dense row、card 等 certified widgets 可以组合 DGUI style/layout/draw primitives；
  gizmo / viewport adapter 这类 editor-specific helper 仍由 `duct_editor_widgets` 拥有。迁移不得改变
  disabled item 不可激活、缺 raster icon 显式 Err、theme-only styling 等现有 public 行为，除非后续
  batch 明确更新合同和测试。
- `EditorGizmo`：ImGuizmo translate/rotate/scale adapter。公共接口接收 view/projection/object
  matrix 与 viewport rect，返回 changed object matrix；ImGuizmo API 仅在实现文件中调用。
- `EditorViewGizmo`：基于 ImGuizmo `ViewManipulate` 的方向 cube 控件。
- `EditorViewportRect`：viewport 区域尺寸/位置数据类型，供 gizmo 定位使用。
- `gizmo_matrix_adapter`：Duct `duct::math::float4x4` column-major storage 与 ImGuizmo flat
  matrix 的单一转换边界，避免 widget 各自维护转置逻辑。
- ImGuizmo 以真实上游源 vendored 到 `extern/imguizmo/`，pin commit:
  `be8aa4aeab86b402701c8c1df011bd8cd776760b`。
