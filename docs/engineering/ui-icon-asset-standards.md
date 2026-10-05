# Duct Engine — UI Icon & Brand Asset Standards

> 性质：长期人读资产交付规范 + 接入管线契约。用于 UI Lab、editor widgets、产品 editor
> 接收和验证图标/品牌资产时统一口径。这是仓库里**唯一**一份 icon 标准文档；机制细节
> （目录、命名、generator）与 `resources/source/design/README.md` 保持一致，后者只是
> 该目录的机械说明，本文件是权威版本。
>
> 本文不登记第三方库 license；第三方 UI / atlas 解码依赖仍以
> [ui-vendor-matrix.md](ui-vendor-matrix.md) 为准。

## 0. 版本说明

v0.2 起，Duct 的 SVG 资产分成两套独立标准：**Brand Assets（品牌资产）** 和
**UI Icons（功能图标）**。旧版（v0.1）按消费场景分 9 个 class
（`toolbar/status/asset/illustration/project_manager/editor/panels/filetypes/brand`）
的方案已废弃并整体替换；不要再新建按消费场景命名的目录或 `<role>_<size>.svg` 命名的文件。

## 1. 两类资产

### A. Brand Assets 品牌资产

用于 Logo、DUCT wordmark、启动页、Project Manager 左上角品牌区、窗口图标。可以有自己的
比例、细节、hardcode 颜色。

命名：`brand-<name>-<size>.svg`，例如：

```text
brand-duct-mark-32.svg
brand-duct-mark-256.svg
brand-duct-wordmark-256.svg
```

目录：`resources/source/design/brand/`（扁平，不分子目录）。

### B. UI Icons 功能图标

用于按钮、菜单、项目列表、右侧 action panel、窗口控制、状态提示。必须严格统一尺寸、
线宽、圆角、留白、颜色继承。

命名：`icon-<name>-<size>-<style>.svg`，`<style>` 只能是 `regular` 或 `filled`，例如：

```text
icon-new-project-24-regular.svg
icon-star-20-regular.svg
icon-star-20-filled.svg
```

目录：`resources/source/design/icons/<size>/`，文件必须直接落在与文件名尺寸一致的
`<size>` 子目录下（例如 `icon-star-20-regular.svg` 必须放在 `icons/20/` 下）。

两类资产在 manifest 里对应且只对应两个 `class` 值：`brand`、`icon`。不再有按消费场景
区分的 class；"这个图标是给 toolbar 用还是给 panel 用" 由 `role`/`displayName` 表达，不
由目录表达。

## 2. 尺寸标准

| 类型 | 尺寸 | 用途 |
|------|------|------|
| `icon` | 16 | 小状态、inline text、表格里 |
| `icon` | 20 | 工具栏、小按钮、列表辅助图标 |
| `icon` | 24 | 默认按钮图标、主要操作图标（默认设计稿尺寸） |
| `icon` | 32 | 大按钮、空状态、小卡片视觉 |
| `icon` | 48 | 项目模板、空页面、大状态图 |
| `brand` | 24 / 32 / 48 | 左上角 Logo、窗口图标 |
| `brand` | 128 / 256 / 512 | 高分辨率 brand mark（app icon、启动页、既有历史尺寸） |

核心规则：**UI icon 默认用 24 设计稿，实际显示可压到 20；小图标单独画 20 版本；品牌
Logo 单独定标准。** Wordmark / lockup 属于非方形品牌资产，不进入本文档描述的方形
icon atlas 管线；作为独立纹理资源交付，不登记 `EditorIconRole`。

## 3. SVG 基础规范（人读设计约束，非 generator 强制）

所有 UI icon 建议遵循：

```xml
<svg
  width="24"
  height="24"
  viewBox="0 0 24 24"
  fill="none"
  xmlns="http://www.w3.org/2000/svg"
>
  <path
    d="..."
    stroke="#FFFFFF"
    stroke-width="1.75"
    stroke-linecap="round"
    stroke-linejoin="round"
  />
</svg>
```

| 属性 | 标准 |
|------|------|
| `viewBox` | `0 0 <size> <size>` |
| `width`/`height` | 与文件名尺寸一致 |
| 描边/填充颜色 | 见下方"颜色规则" |
| 线宽 | `1.75`（24 基准；其他尺寸按比例缩放） |
| 端点 | `round` |
| 转角 | `round` |
| 背景 | 透明 |

这一节是**人读设计规范**，由 review 把关；generator 不解析 stroke-width/viewBox 的具体
数值（generator 强制的是 §9 里列出的机器规则）。

## 4. 颜色规则 —— 为什么不是字面 `currentColor`

Duct 的 icon 最终是**光栅 atlas**（PNG，见 §11 管线），不是运行时内联 SVG，所以浏览器/Qt
里 `stroke="currentColor"` 那种"CSS 直接控色"语义在这里不成立 —— resvg 光栅化时必须给
一个具体颜色。Duct 用**运行时 tint 代替 currentColor**：

- `icon` 源文件的 stroke/fill 用中性白 `#FFFFFF`。源文件 alpha 只表达字形相对透明底的
  轮廓；明暗、灰、橙、红由绘制时的 theme tint 决定。
- 光栅化产物进入 atlas 后，绘制时按 `engine/ui/dgui/dgui_draw.cpp` 的 `DrawIcon()` /
  `TextColor(style, tint)` 对纹理做 per-draw tint 乘色 —— 这就是光栅管线下
  `currentColor` 的等价物：源文件保持中性白，theme 在绘制时决定实际颜色
  （灰、hover 橙、危险红等）。
- 工作区身份插画可以保留作者色：`Scene`、`Materials`、`Animation`、`Profiler`。它们按
  插画交付，不走功能图标的中性白。
- Debug session 的 Run 标使用信号色 `#57D879`。绘制时用白 tint 让源色原样出来；session
  进行中换 Stop，由 theme error tint 上色。
- `brand` 资产允许 hardcode 真实品牌色（例如 Duct 橙 `#DD5E21`、深色底 `#050505`），因为
  brand 不参与 theme tint。

编辑器图标的已批准类型色与双色细节见
[控件目录：编辑器图标](../reference/editor-ui/control-catalog.md#编辑器图标)。类型色只用于数据
身份，不能按 role 全局改色。双色图标将主体与细节分别登记为中性白 SVG 蒙版；现有
`ToolbarItemDesc::iconDetail` 仅用于 Context toggle，共用主图标的几何与禁用态 alpha，
仍经 `Canvas::AddIcon` 绘制，不新增 runtime SVG 或独立纹理加载路径。

Theme 颜色变量参考（由 `imgui_theme` 负责，不在 SVG 里硬编码）：

```text
--duct-icon-primary:   #e8e8e8
--duct-icon-secondary: #a7a7a7
--duct-icon-muted:     #747474
--duct-icon-accent:    #ff8a1c
--duct-icon-danger:    #ff5b52
--duct-icon-warning:   #f7a531
--duct-icon-info:      #6db7ff
```

## 5. Regular / Filled

`icon` 只允许两种风格后缀：`regular`（默认线框）、`filled`（选中/激活/强调）。

| 状态 | 图标 |
|------|------|
| 默认按钮 | `regular` |
| hover | `regular` + tint 橙 |
| active / selected | `filled` |
| destructive | `regular` + tint 红 |
| primary action | `filled` 或 `regular` + tint 橙 |

同一个语义概念如果同时有 regular/filled 两版，各自登记一个独立 `role`（例如
`StarOutline` / `StarFilled`），manifest 不做 role 复用；`style` 只体现在文件名里，
不是单独的 manifest 字段。

## 6. 视觉网格标准（人读，非 generator 强制）

24px 图标网格：

```text
Canvas: 24×24
Safe area: 2px
Drawable area: 20×20
Main stroke width: 1.75px
Minimum gap: 2px
Corner radius feeling: 2px / 3px
```

图标主体尽量落在 `x: 3–21`，`y: 3–21`；特殊图标可轻微突破（`star: 2.5–21.5`，
`folder: 3–21`，`trash: 5–19`，`play: 7–18`，`gear: 3–21`，`search: 4–20`）。

## 7. 命名规范

```text
brand-<name>-<size>.svg
icon-<name>-<size>-<regular|filled>.svg
```

窗口控制 / 全屏控制作为普通 `icon` role 登记，语义放在 `<name>` 里，不单独开新格式：

```text
icon-window-minimize-20-regular.svg
icon-window-maximize-20-regular.svg
icon-window-restore-20-regular.svg
icon-window-close-20-regular.svg
icon-fullscreen-enter-24-regular.svg
icon-fullscreen-exit-24-regular.svg
```

## 8. 文件结构

```text
resources/source/design/
  editor_icons.manifest.json
  README.md
  brand/
    brand-duct-mark-256.svg
  icons/
    16/
    20/
    24/
    32/
    48/
```

`resources/engine/ui/icons/duct_editor_icons.png` 及其它 `generated/*.generated.h` 是生成
结果，不是生产源文件，不得手写。

## 9. 机器强制规则（generator 校验）

以下由 `tools/ui_icon_atlas/build_editor_icon_atlas.py` 在 load/pack 阶段强制校验，不是
建议：

- `class` 只能是 `brand` 或 `icon`。
- `brand` 源路径必须是 `brand/brand-<name>-<size>.svg`；`icon` 源路径必须是
  `icons/<size>/icon-<name>-<size>-<regular|filled>.svg`，且路径里的 `<size>` 目录名
  必须与文件名里的尺寸一致。
- 允许尺寸：`icon` ∈ {16, 20, 24, 32, 48}；`brand` ∈ {24, 32, 48, 128, 256, 512}。
- 光栅化后的实际像素尺寸必须等于文件名声明的尺寸（正方形）。
- `icon` 必须含 alpha 且必须有透明像素；`brand` 不强制。
- source path 不能通过 `..` 逃逸 class 目录；不能是 absolute path；文件名必须匹配上面
  的 kebab-case 正则，否则拒绝。
- SVG 不允许包含 `<script>`；不允许非本地/非 fragment 的 `href`（禁止外链、本地文件路径、
  `data:` 内嵌图片）。
- manifest 不支持 `sourceRect` / `bootstrapSourceRect`（SVG 管线下无意义）。
- `role` 必须是稳定 PascalCase（如 `OpenProject`、`DuctLogo`），不得含 atlas 坐标、颜色
  或临时 UI 位置信息，且全局唯一。

Generator **不**校验 §3/§6 的具体 stroke-width/viewBox/网格数值 —— 那部分靠 review 把关，
与本仓库对其它视觉细节的一贯做法一致。

## 10. 接入验收

图标进入 `resources/engine/ui/icons/duct_editor_icons.png` 前，至少检查：

- `class` 是否正确：brand 不强行当按钮 glyph，icon 不使用品牌硬编码色。
- `icon` 源文件是否用中性色（白）而不是烘焙了某个具体 theme 颜色。
- SVG rasterized output 是否含 alpha channel（`icon`）；透明区域是否真透明。
- 1x、0.5x、2x 缩放下是否仍清晰，边缘没有明显灰雾。
- 在黑底、深灰底、浅灰底背景下都能看清边界。
- 缺图、缺 role、atlas mapping 错误必须在 UI Lab / tests 中显式报错，不允许 silent
  fallback。
- manifest 中 `class`、`source` 路径、文件名尺寸和 rasterized SVG 实际尺寸必须一致。

## 11. 接入时同步项

更换或新增 editor runtime icon atlas 时，同步更新：

- 小 icon source SVG：按 §7 命名放入 `resources/source/design/{brand,icons/<size>}/`，
  并在 `resources/source/design/editor_icons.manifest.json` 中登记 `role`、
  `displayName`、`class`、`source`。
- 运行 `python tools/ui_icon_atlas/build_editor_icon_atlas.py` 生成：
  - `resources/engine/ui/icons/duct_editor_icons.png`
  - `engine/ui/ui_theme/generated/editor_icon_roles.generated.h`
  - `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
  - `resources/engine/ui/icons/duct_editor_icons.provenance.md`
- 运行 `python tools/ui_icon_atlas/build_editor_icon_atlas.py --check`，确保 atlas、
  generated headers、provenance 都与 manifest 同步。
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
