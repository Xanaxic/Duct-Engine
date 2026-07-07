# Duct Engine — UI Icon Asset Standards

> 性质：长期人读资产交付规范。用于 UI Lab、editor widgets、产品 editor
> 接收和验证图标资产时统一口径。
>
> 本文不登记第三方库 license；第三方 UI / atlas 解码依赖仍以
> [ui-vendor-matrix.md](ui-vendor-matrix.md) 为准。

## 目标

后续给 Duct Engine 制作或替换 icon 时，必须先明确 icon 类型，再按对应规格导出。
不要把 app/logo、Asset Browser 大图标和 toolbar glyph 混成一套资产。不同用途的
视觉规则不同，混用会导致灰、糊、黑底、橙色不准或选中态不可控。

## Icon 类型

| 类型 | 用途 | 背景规则 | 视觉规则 |
|------|------|----------|----------|
| `toolbar` | 工具栏、按钮、小尺寸操作 | 必须真透明 | 透明底 glyph；浅灰/白 + Duct orange；不带底座、阴影、厚高光 |
| `asset` | Asset Browser、文件夹、文件、材质、资源 tile | 外部必须真透明 | 可有轻微体积感和材质感；不要烘焙成整块黑底 |
| `brand` | DUCT logo、应用图标、启动图标 | 可带圆角黑底 | 可有底座、阴影、高光、品牌质感 |
| `status` | warning/error/success/info 状态提示 | 必须真透明 | 优先由 theme 着色；不要把 hover/disabled/selected 烘进图 |
| `illustration` | 空状态、宣传图、文档图 | 按场景决定 | 不进入 toolbar / runtime icon atlas |
| `project_manager` | Project Manager 入口、最近项目、项目操作 | 必须真透明 | 小尺寸产品语义图标；不使用 brand/logo 替代 |
| `editor` | 通用 editor chrome / command 图标 | 必须真透明 | 面向编辑器全局命令，不带业务 tile 底板 |
| `panels` | Hierarchy / Inspector / Viewport 等 panel 图标 | 必须真透明 | 与 panel/chrome 视觉一致，优先 theme tint |
| `filetypes` | 场景、材质、脚本等文件类型 tile | 外部必须真透明 | 128 图标，可有轻量材质感；不要烘焙整块背景 |

## Source 目录

Editor runtime icon source SVG 固定放在：

```text
resources/source/ui/icons/<class>/<role>_<size>.svg
```

当前允许的 `<class>` 为：

- `toolbar/`
- `status/`
- `asset/`
- `brand/`
- `illustration/`
- `project_manager/`
- `editor/`
- `panels/`
- `filetypes/`

`resources/engine/ui/icons/duct_editor_icons.png` 是生成结果，不是生产源文件。Product icon
manifest entry 不允许继续指向整张 runtime atlas 再用 `sourceRect` 切片。Generator 会拒绝
absolute path、通过 `..` 逃逸 class 目录的 source path，以及非 lower-snake 的 source 文件名。
SVG 不允许通过 `<image>` 嵌入 PNG 或其他 raster payload。

## 颜色和 Alpha

- SVG rasterization 输出按 **sRGB / straight alpha** 进入 atlas；Duct runtime 会在接入侧处理颜色空间。
- 透明背景必须是真 alpha；不要用棋盘格、黑底、白底假装透明。
- Toolbar/status icon 不允许烘焙背景块；背景、hover、pressed、selected、disabled
  都由 theme 和 widget 负责。
- Duct orange 源色固定为 `#F58020`。需要高亮/按下态时优先由 theme 派生，不在
  icon PNG 里单独做一套状态图。
- 中性色建议围绕当前 editor theme：
  - 主体亮色：`#DCE1DF`
  - 次级灰：`#A1AAA7`
  - 禁用态：由 theme 控制，不单独导出灰色 icon
- 小尺寸图标避免复杂渐变、噪声纹理和软阴影；缩小后这些细节会混成灰雾。

## 尺寸和构图

| Class | 允许 SVG nominal 尺寸 | 说明 |
|-------|---------------|------|
| `toolbar` | `32x32` / `64x64` | 透明底；用于按钮和工具栏 |
| `status` | `32x32` / `64x64` | 透明底；由 theme 控制状态色 |
| `asset` | `128x128` | 透明底；用于 asset/project/file tile |
| `brand` | `128x128` / `256x256` / `512x512` | 可带圆角底座；用于 logo / app icon |
| `illustration` | `256x256` / `512x512` | 不默认进入 runtime icon atlas |
| `project_manager` | `32x32` / `64x64` | 透明底；用于 Project Manager 小尺寸操作语义 |
| `editor` | `32x32` / `64x64` | 透明底；用于 editor chrome / command |
| `panels` | `32x32` / `64x64` | 透明底；用于 panel header / panel switcher |
| `filetypes` | `128x128` | 透明底；用于 file/project asset type tile |
| Source asset | SVG / Figma | 优先保留矢量源文件，便于重导出 |

构图要求：

- icon 内容占画布约 `72%` 到 `82%`，四周留安全边距。
- 同一套图标保持一致的视觉重心、线宽、圆角、透视角度和光照方向。
- Toolbar glyph 应对齐像素网格；避免半像素线条造成模糊。
- 不要把低分辨率图放大成高分辨率交付物。

## 命名规则

使用 `<role>_<size>.svg`，并放在对应 class 目录：

```text
resources/source/ui/icons/toolbar/select_64.svg
resources/source/ui/icons/toolbar/translate_64.svg
resources/source/ui/icons/toolbar/rotate_64.svg
resources/source/ui/icons/toolbar/scale_64.svg

resources/source/ui/icons/asset/folder_128.svg
resources/source/ui/icons/asset/file_128.svg
resources/source/ui/icons/asset/material_128.svg

resources/source/ui/icons/brand/duct_logo_256.svg

resources/source/ui/icons/project_manager/new_project_32.svg
resources/source/ui/icons/editor/save_32.svg
resources/source/ui/icons/panels/inspector_64.svg
resources/source/ui/icons/filetypes/material_128.svg
```

## 接入验收

图标进入 `resources/engine/ui/icons/duct_editor_icons.png` 或未来 atlas 前，至少检查：

- 对应类型是否正确：toolbar 不用 brand 底座图，brand 不强行当按钮 glyph。
- SVG rasterized output 是否含 alpha channel；透明区域是否真透明。
- 非 brand 图标是否没有烘焙黑底、棋盘格或白底。
- 橙色采样是否接近 `#F58020`，没有被压成脏灰橙。
- 1x、0.5x、2x 缩放下是否仍清晰，边缘没有明显灰雾。
- 在黑底、深灰底、浅灰底和 checkerboard 背景下都能看清边界。
- 缺图、缺 role、atlas mapping 错误必须在 UI Lab / tests 中显式报错，不允许 silent fallback。
- manifest 中 `class`、`source` 首级目录、文件名尺寸和 rasterized SVG 实际尺寸必须一致。
- `source` 必须留在对应 class 目录内，不能通过 `..` 指向其他目录；文件名必须是
  `<lower_snake_role>_<size>.svg`。
- Product role 不允许使用 `sourceRect` 从整张 runtime atlas 切片。
- SVG 不允许嵌入 raster payload；不要把 PNG base64 包进 `<image>`。

## 接入时同步项

更换或新增 editor runtime icon atlas 时，同步更新：

- 小 icon source SVG：按类型放入 source 目录，并在
  `resources/source/ui/icons/editor_icons.manifest.json` 中登记 `role`、`displayName`、`class`、`source`。
- 运行 `python tools/ui_icon_atlas/build_editor_icon_atlas.py` 生成：
  - `resources/engine/ui/icons/duct_editor_icons.png`
  - `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h`
  - `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
  - `resources/engine/ui/icons/duct_editor_icons.provenance.md`
- 运行 `python tools/ui_icon_atlas/build_editor_icon_atlas.py --check`，确保 atlas、generated headers、
  provenance 都与 manifest 同步。
- 可选 generator 单测：`pytest tools/tests/test_ui_icon_atlas.py`。
- `docs/engineering/ui-vendor-matrix.md` 中 Raster icon atlas 相关说明
- UI Lab 的 Icon Gallery 验收截图或手动记录
- 相关 unit / smoke test

### Runtime atlas pipeline contract

长期形态固定为：

```text
EditorIconRole
  -> generated icon role header
  -> generated icon manifest header
  -> UiIconRegistry::ApplyAtlas(textureId, manifest)
  -> Icon(role) returns textureId + UV
```

外部语义 API 只暴露 `EditorIconRole`，不暴露 atlas cell 顺序。`4x3`、`8x8`、紧凑 packing
或未来多 atlas 都属于内部资源布局变化；调用方仍写 `iconRegistry.Icon(EditorIconRole::Save)`。

当前 manifest 只登记已批准的 SVG source。后续生产 icon 必须直接提交独立 SVG，并通过
generator 更新 runtime atlas、generated headers 和 provenance。

若只是新增离线 source 图，不进入 runtime atlas，可以只更新资产目录和本文引用，不需要更新
vendor matrix。
