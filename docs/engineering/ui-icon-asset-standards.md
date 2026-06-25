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

## 颜色和 Alpha

- PNG 使用 **sRGB** 导出；Duct runtime 会在接入侧处理颜色空间。
- PNG 必须是 **straight alpha**，不要 premultiplied alpha。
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

| 用途 | 推荐导出 | 说明 |
|------|----------|------|
| Toolbar glyph | `32x32` 和 `64x64` PNG | 透明底；用于按钮和工具栏 |
| Asset Browser icon | `128x128` PNG | 透明底；可用于 atlas tile |
| Brand/app icon | `256x256` / `512x512` PNG | 可带圆角底座；用于应用图标和大 logo |
| Source asset | SVG / Figma / PSD | 优先保留矢量源文件，便于重导出 |

构图要求：

- icon 内容占画布约 `72%` 到 `82%`，四周留安全边距。
- 同一套图标保持一致的视觉重心、线宽、圆角、透视角度和光照方向。
- Toolbar glyph 应对齐像素网格；避免半像素线条造成模糊。
- 不要把低分辨率图放大成高分辨率交付物。

## 命名规则

使用 `<class>_<role>_<size>.png`：

```text
toolbar_select_64.png
toolbar_translate_64.png
toolbar_rotate_64.png
toolbar_scale_64.png

asset_folder_128.png
asset_file_128.png
asset_material_128.png

brand_duct_logo_256.png
```

同一 role 如果存在 source 文件，放在同名 stem 下：

```text
toolbar_select.svg
toolbar_select_32.png
toolbar_select_64.png
```

## 接入验收

图标进入 `resources/engine/ui/icons/duct_editor_icons.png` 或未来 atlas 前，至少检查：

- 对应类型是否正确：toolbar 不用 brand 底座图，brand 不强行当按钮 glyph。
- PNG 是否含 alpha channel；透明区域是否真透明。
- 非 brand 图标是否没有烘焙黑底、棋盘格或白底。
- 橙色采样是否接近 `#F58020`，没有被压成脏灰橙。
- 1x、0.5x、2x 缩放下是否仍清晰，边缘没有明显灰雾。
- 在黑底、深灰底、浅灰底和 checkerboard 背景下都能看清边界。
- 缺图、缺 role、atlas mapping 错误必须在 UI Lab / tests 中显式报错，不允许 silent fallback。

## 接入时同步项

更换或新增 editor runtime icon atlas 时，同步更新：

- 小 icon source PNG：按类型放入 source 目录，并在
  `resources/source/ui/icons/editor_icons.manifest.json` 中登记 `role`、`displayName`、`source`。
- 运行 `python tools/ui_icon_atlas/build_editor_icon_atlas.py` 生成：
  - `resources/engine/ui/icons/duct_editor_icons.png`
  - `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h`
  - `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
  - `resources/engine/ui/icons/duct_editor_icons.provenance.md`
- 运行 `python tools/ui_icon_atlas/build_editor_icon_atlas.py --check`，确保 atlas、generated headers、
  provenance 都与 manifest 同步。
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

当前 manifest 使用现有 `duct_editor_icons.png` 的 12 个 `sourceRect` 作为 bootstrap source，目的是
在真实小 icon 交付前让 generator 和 runtime contract 先闭合。正式替换时应把每个 entry 改为独立
小 icon source PNG，而不是继续手工维护整张 atlas。

若只是新增离线 source 图，不进入 runtime atlas，可以只更新资产目录和本文引用，不需要更新
vendor matrix。
