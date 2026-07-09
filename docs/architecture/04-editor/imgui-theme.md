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
token 表 + 含 `ImFont*` 绑定和缩放后字号的运行时 token 表两层分离结构。提供三段式 theme API：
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
  （纯数据，无 `ImFont*`），运行时 token 含 `ImFont*` 与缩放后的 `sizePx`，绑定 ImGui
  context / font atlas 生命周期。
- `EditorColorRole` / `EditorSpacingRole` / `EditorFontRole` / `EditorIconRole` 枚举 +
  对应 `kEditor<Role>Count` 哨兵，保证 `std::array` 表长与枚举同步。
- `EditorFontRole` 按语义顺序定义五个文本角色：`Title`、`Heading`、`Ui`、`Small`、
  `Mono`。Duct Industrial Graphite 在源 token 中使用 asset-backed 字体：
  `Title=Inter/SemiBold/18px`、`Heading=Inter/Medium/15px`、`Ui=Inter/Regular/14px`、
  `Small=Inter/Regular/12px`、`Mono=JetBrains Mono/Regular/13px`。
- 语义状态色提供 normal / hovered / active token 族：`Warning`、`Error`、`Success`
  各自拥有独立的 `Hovered` / `Active` role，button / status / console 等控件不得把
  hover / pressed 状态静默折叠到 normal 色。
- `MakeThemeSource(EditorThemeId)` / `MakeDuctIndustrialGraphiteSource()`：内置主题源 token
  工厂，纯数据填表（非 hardcode switch）。
- `IEditorFontResolver` 接口：由 font atlas owner 实现，`ResolveFont` 失败返回 `Err`。
- `ResolveThemeTokens(src, fonts, dpiScale)`：解析运行时 token，dpi 缩放 spacing/font，
  将每个 font binding 的 `sizePx` 写为缩放后的请求字号；font 解析失败传播 `Err`（不静默
  fallback）。Graphite 的 Inter / JetBrains Mono 请求必须由 font atlas owner 的真实
  asset-backed resolver 满足；`imgui-theme` 本身不加载字体、不依赖 `duct_imgui_backend`。
- `ApplyThemeToImGuiStyle(tokens)`：写当前线程 `ImGuiStyle` colors/spacing/rounding，
  无 live context 返回 `Err`。只写 `ImGuiStyle`，不碰 store。
- `EditorThemeRuntimeStore`：运行时 token 的 owner store，`Apply` / `Current` 显式管理。
  E7 起由 `duct_ui_runtime` 的 `EditorUiRuntime` 持有；grid / gizmo / lab 通过 borrowed
  指针读取。`Reset` 清空 store，让拥有者在 backend/context teardown 后重新初始化 runtime tokens。
- Public runtime 访问只暴露 `TryColor` / `TrySpacing` store accessor；空 store 或越界 role 返回
  `Err`，调用方不得静默 fallback。内部样式应用路径只在已验证的 role 上读取 token 表，不向
  public API 暴露会返回零值的 fallback accessor。
- 色彩空间合同：
  - **作者面**：Figma / 截图 / 设计 token 一律按 **sRGB 8-bit / hex** 采色与填写。
  - **运行时面**：`EditorThemeSourceTokens` / `EditorThemeRuntimeTokens` / `TryColor` 返回的
    `float4` RGB 通道是 **linear [0,1]**；alpha 保持线性不透明度。
  - `MakeDuctIndustrialGraphiteSource()` 在源表构造时通过 `MakeLinearColorFromSrgb8()` 只转换一次。
  - DGUI / editor widgets **不得**再次 sRGB→linear 或做“提亮补偿”。
  - 调试/回采时用 `LinearColorToSrgb8()` / `LinearChannelToSrgb8()` 把 runtime linear 转回 sRGB8
    再和 hex 对比；不要直接拿 debugger 里的 linear float 当 sRGB 看。

## 设计决策

- **三段式 API，不提供单参便捷函数**：`src + dpiScale` 单独造不出 `ImFont*`，单参 API 会
  逼出隐藏全局 font resolver 或静默 fallback（违反 no-silent-fallback）。三段式每段职责单一、
  可独立测试。
- **源 token 与运行时 token 两层分离**：源 token 是纯数据（可序列化、未来支持用户主题
  反序列化），运行时 token 含 `ImFont*` / `sizePx`（绑定 context 生命周期，不可持久化）。混并后声称
  "POD 可序列化"会自相矛盾。
- **data-driven token 表，非 hardcode switch**：主题是一张填好的 token 表（`std::array`），
  工厂函数只填表，不是散落的 `case Role: return color`。grid/gizmo/panel 统一走查表访问器，
  禁止自己写颜色常量。
- **作者 sRGB / 运行时 linear，只转一次**：editor UI 需要和渲染侧 linear 混合习惯对齐，但作者
  采色永远是 sRGB。转换边界固定在 theme source factory；`dgui_style` 只做 role 映射，不改亮度。
- **raster icon role seam**：`EditorIconRole` 只定义产品语义角色（DuctLogo/NewFile/OpenFolder
  等），只保存语义角色，不保存字形编号，也不要求字体图标资产。实际 texture id / UV 由 `duct_ui_runtime`
  根据 backend 提供的 raster atlas descriptor 生成。
- **store 与 ImGuiStyle 写入分离**：`ApplyThemeToImGuiStyle` 只写 `ImGuiStyle`，
  `store.Apply` 只写 store。两步分离让 `duct_ui_runtime` 控制顺序（必须先 build font atlas
  使 resolver 可用，再 resolve，再 apply style + store）。
- **store reset 不触碰 ImGuiStyle**：`EditorThemeRuntimeStore::Reset` 只清 owned runtime tokens；
  ImGui context/style 生命周期仍归调用方/backend owner。
