---
id: imgui-theme
layer: 7
title: ImGui Theme
status: v0
path: engine/ui/imgui_theme/
group: editor-ui
cmake_targets: [duct_imgui_theme]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: ImGui Theme

## 职责

Editor 视觉系统的 data-driven design token 模块。将 Editor 主题正式模块化为可序列化的源
token 表 + 含 `ImFont*` 绑定的运行时 token 表两层分离结构。提供三段式 theme API：
取源 token → 解析运行时 token（绑定字体）→ 写 `ImGuiStyle`。

本模块是纯数据 + token 映射层，不依赖 `duct_imgui_backend`（RHI / font atlas 实现），
不依赖任何 editor framework / panels / documents。font atlas owner 通过实现
`IEditorFontResolver` 接口在边界注入字体解析能力。

## 依赖

- `duct_core`：`Result`、`ErrorCode`、`math::float4`。
- `imgui`（第三方库，PRIVATE）：仅在 `imgui_theme.cpp` 内写 `ImGuiStyle`，公共头文件不暴露
  ImGui 类型（`ImFont*` 在 `imgui_theme.h` 中仅前向声明）。

不依赖 `duct_imgui_backend`、`duct_editor_framework`、`duct_editor_panels`、`duct_application`。

## 当前 v0

- `EditorThemeSourceTokens` / `EditorThemeRuntimeTokens` 两层数据模型：源 token 可序列化
  （纯数据，无 `ImFont*`），运行时 token 含 `ImFont*` 绑定 ImGui context 生命周期。
- `EditorColorRole` / `EditorSpacingRole` / `EditorFontRole` / `EditorIconRole` 枚举 +
  对应 `kEditor<Role>Count` 哨兵，保证 `std::array` 表长与枚举同步。
- `MakeThemeSource(EditorThemeId)` / `MakeDuctIndustrialGraphiteSource()`：内置主题源 token
  工厂，纯数据填表（非 hardcode switch）。
- `IEditorFontResolver` 接口：由 font atlas owner 实现，`ResolveFont` 失败返回 `Err`。
- `ResolveThemeTokens(src, fonts, dpiScale)`：解析运行时 token，dpi 缩放 spacing/font，
  font 解析失败传播 `Err`（不静默 fallback）。当前非 icon 文本角色全部使用显式
  `ImGuiDefault/Regular/13px` 源 spec；只有真实字体资产接入 atlas 后才能声明 Inter/Mono 等
  family。`EditorFontRole::Icon` 在 icon font 未集成时允许 nullptr 绑定。
- `ApplyThemeToImGuiStyle(tokens)`：写当前线程 `ImGuiStyle` colors/spacing/rounding，
  无 live context 返回 `Err`。只写 `ImGuiStyle`，不碰 store。
- `EditorThemeRuntimeStore`：运行时 token 的 owner store，`Apply` / `Current` 显式管理。
  E7 起由 `duct_ui_runtime` 的 `EditorUiRuntime` 持有；grid / gizmo / lab 通过 borrowed
  指针读取。
- `Color` / `Spacing` pure 访问器直接读取 runtime tokens；`TryColor` / `TrySpacing` 读取 runtime
  store，空 store 返回 `Err`，调用方不得静默 fallback。

## 设计决策

- **三段式 API，不提供单参便捷函数**：`src + dpiScale` 单独造不出 `ImFont*`，单参 API 会
  逼出隐藏全局 font resolver 或静默 fallback（违反 no-silent-fallback）。三段式每段职责单一、
  可独立测试。
- **源 token 与运行时 token 两层分离**：源 token 是纯数据（可序列化、未来支持用户主题
  反序列化），运行时 token 含 `ImFont*`（绑定 context 生命周期，不可持久化）。混并后声称
  "POD 可序列化"会自相矛盾。
- **data-driven token 表，非 hardcode switch**：主题是一张填好的 token 表（`std::array`），
  工厂函数只填表，不是散落的 `case Role: return color`。grid/gizmo/panel 统一走查表访问器，
  禁止自己写颜色常量。
- **icon font seam**：`EditorIconRole` 枚举 + 源 token 码点表已经定义，但当前不集成 icon font
  runtime（不加载 atlas）。`EditorFontRole::Icon` 绑定可为 nullptr，`ApplyThemeToImGuiStyle`
  不因此失败。后续集成 icon font 时由 `IEditorFontResolver` 实现填充。
- **store 与 ImGuiStyle 写入分离**：`ApplyThemeToImGuiStyle` 只写 `ImGuiStyle`，
  `store.Apply` 只写 store。两步分离让 `duct_ui_runtime` 控制顺序（必须先 build font atlas
  使 resolver 可用，再 resolve，再 apply style + store）。
