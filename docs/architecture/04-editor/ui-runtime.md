---
id: ui-runtime
layer: 7
title: UI Runtime
status: v0
path: engine/ui/ui_runtime/
group: editor-ui
cmake_targets: [duct_ui_runtime]
depends_on: [core, imgui-theme]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: UI Runtime

## 职责

`duct_ui_runtime` 是 editor/lab 共用的 UI runtime owner。它把 `imgui-theme`
的三段式 token API 收口成一个显式初始化边界：

1. 通过调用方注入的 `IEditorFontResolver` 解析字体。
2. 将主题写入当前 ImGui context 的 `ImGuiStyle`。
3. 持有 `EditorThemeRuntimeStore` 和 `UiIconRegistry`。
4. 为 UI 绘制代码提供只含 borrowed runtime service 的 `UiDrawContext`。

本模块不拥有 ImGui context、RHI device、window 或 frame loop；这些仍由
`duct_imgui_backend` 和 app/lab render path 拥有。

## 依赖

- `duct_core`：`Result` / `ErrorCode`。
- `duct_imgui_theme`：theme token、font resolver、runtime store。
- `imgui`（PRIVATE）：`BuiltInImGuiFontResolver` 读取当前 ImGui context 中的内置字体。

不依赖 `duct_imgui_backend`、`duct_editor_framework`、`duct_editor_panels`、`duct_application`。

## 当前 v0

- `EditorUiRuntime::Initialize(desc)` 校验 font resolver、dpi，解析并应用
  `DuctIndustrialGraphite` 主题，初始化 theme store 和 icon registry。
- `BuiltInImGuiFontResolver` 从 editor-app 迁入 engine UI runtime，仍只接受
  `ImGuiDefault/Regular`，缺当前 context 或空 font atlas 时返回 `Err`。
- `UiIconRegistry::Codepoint(EditorIconRole)` 对 `static_cast<char32_t>(-1)` sentinel
  返回 `Err`，避免 icon font 未接线时伪装为有效图标。
- `CreateDrawContext()` 返回 frame 可借用的 theme/icon service 指针。

## 设计决策

- **runtime 只接管 owner，不接管 backend**：ImGui context 和 GPU 渲染生命周期仍属于
  `duct_imgui_backend`。runtime 在 context 已创建、font atlas 可解析后初始化。
- **不提供 icon fallback**：E6/E7 当前还没有真实 icon font 资产；查询 sentinel 必须显式失败，
  lab 可以展示诊断，产品面不能假装有图标。
- **draw context 是 borrowed view**：它不延长 runtime 生命周期，不缓存 app/engine services，
  只把主题和 icon registry 暴露给 gallery/widget 绘制。
