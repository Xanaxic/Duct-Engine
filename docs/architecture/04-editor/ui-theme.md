---
id: ui-theme
layer: 7
title: UI Theme
status: v1
path: engine/ui/ui_theme/
group: editor-ui
cmake_targets: [duct_ui_theme]
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: UI Theme

## 职责

`duct_ui_theme` 是唯一的 Editor 主题 token、字体语义和 icon-role 所有者。正式产品的
`EditorGraphite` source tokens 是唯一视觉数据源；Editor、Project Manager 和开发工具
都只能原样消费这份 source，不得再叠加 surface-private palette、局部主题覆盖或从历史截图反推颜色。
模块输出 Duct-owned source/runtime tokens；不负责创建 native context、不绘制控件、不上传纹理。

## 依赖与边界

- 只依赖 `duct_core` 和数学数据类型。
- public headers 不包含 Dear ImGui，不暴露 `ImFont*`、draw list 或 native texture id。
- `IUiFontResolver` 只解析 opaque `UiFontHandle`；真实 atlas 由 `duct_imgui_backend`
  持有，backend 通过 resolver 注入运行时。
- icon role 是语义角色，atlas texture/UV 由 `duct_ui_runtime` 的 generated manifest 提供。

## 当前合同

- `UiThemeId::EditorGraphite`、`UiColorRole`、`UiMetricRole`、`UiFontRole` 和
  `UiFontBinding` 是唯一公共主题 API。
- `ResolveThemeTokens()` 用 user scale 解析逻辑 metric/font size，并以该逻辑字号请求 backend atlas
  binding；framebuffer scale 由 backend font source 的 rasterizer density 独立携带，不得乘进逻辑字号，
  也不得在 DGUI draw 时请求第二个 bake size。字体、字号、role 越界和空
  resolver 均显式返回 `Result` 错误，不使用默认主题或静默 fallback。
- `MakeEditorGraphiteSource()` 是字体 family/style/size 的唯一 authoring owner；backend font atlas
  从同一 source 枚举并烘焙资产。Project Manager、Editor style sheet、pane 和 widget 只能引用
  `UiFontRole`，不得持有 resolver、创建私有 `UiFontSpec` 或覆写 binding size。
- `ResizePresentation` role 为 Product UI resize overlay 提供独立的 16px atlas binding，避免把
  `Heading` binding 重采样到平台约定的 resize label 尺寸。
- `UiThemeRuntimeStore` 只拥有当前运行时 token；`Reset()` 不触碰 backend/native style。
- `generated/editor_icon_roles.generated.h` 的 role namespace 是 `ui_theme`，生成来源和
  hash 由 `tools/ui_icon_atlas/build_editor_icon_atlas.py` 校验。
- source token 的颜色按 sRGB 8-bit 录入，runtime token 保持 linear float4；转换只发生在
  theme source factory。
- selection 语义固定：pane tab 和内容行选中使用中性石灰色 `SurfaceSelected`；pane 内局部视图切换
  使用更暗的 `SurfaceActive`；橙色 `Accent` 只用于操作、窄 rail、边框和 selection outline，不作为
  通用选中填充。Scene/Materials/Animation/Profiler 四个产品级 Workspace Tab 保留其专用橙色 active
  contract，不得被通用 dock-tab role 覆盖。
- scrollbar grab 使用中性灰；语义 Tag 只使用 `Tag*` roles，不得拿 Tag 色充当 pane/tab selected 色。

## 设计决策

主题是数据与解析层，不把 ImGui style 写入作为主题职责。DGUI 根据 runtime tokens 解析
自己的 `DguiStyle`，因此未来替换 native substrate 不会把产品 widget 或 theme contract
绑到第三方类型上。旧 preview-only theme id、preview theme override、旧 `imgui_theme` target、旧
`EditorTheme*` API 和旧 gallery 主题均已删除，不得重新引入兼容别名。历史 preview/Project Manager
PNG 不是产品视觉合同，也不得作为 code review 或实现输入；视觉修改以本文件的语义和
`MakeEditorGraphiteSource()` 的 token contract 为准，再通过正式产品路径人工验收。旧 Editor preview
运行入口与第二套 top-level surface 已删除；只允许正式 Editor product route 生成 Editor UI。
