# R3.1 复验报告

> 2026-10-02 仓库清理：本目录的截图、审阅脚本和运行日志按 lab 的 `.gitignore` 停止跟踪，仍保留在当前本地目录。下文中的文件名是原审阅证据记录；新 checkout 不包含这些 scratch，只保留 BRIEF 和 REPORT。

审阅者：opencode / deepseek-v4.1-flash。只写本目录，未改 `r3/` 或仓库其他文件。环境：Windows，Node v22.17.0，Playwright 1.55.1。三条测试均 exit 0。

## 1. 测试输出（原样）

### `cd labs/modeling_lab/r3 && node tests/geometry.mjs`

```
PASS Block is six closed faces
PASS Zero-height Block is one face
PASS Negative Block drag normalizes corners and normals point outward
PASS Hollow is twelve closed faces
PASS Hollow inner bounds
PASS Hollow thickness clamps to 1.59
PASS Opening bottom snaps to door sill unless Ctrl is held
PASS Door has 27 closed valid faces
PASS Window has 30 closed valid faces
PASS Door and adjacent window remain closed without T-junctions
PASS Triangulation is deterministic
11 geometry checks passed
```

### `node tests/story1.cjs`

```
PASS 1920x1040 Block via world-projected drag and numeric fields
PASS 1920x1040 Hollow via Toolbox and Enter
PASS 1920x1040 Opening door snap and immediate Last Operation edit
PASS 1920x1040 Concrete drag applies to one face
PASS 1920x1040 Four undo and redo steps restore the scene
PASS 1920x1040 Face selection, Shift toggle, Select All, selection undo
PASS 1920x1040 Modal Tab, right mouse flight, Escape cancel
PASS 1920x1040 Zero page errors and localhost-only requests
PASS 1366x768 Block via world-projected drag and numeric fields
PASS 1366x768 Hollow via Toolbox and Enter
PASS 1366x768 Opening door snap and immediate Last Operation edit
PASS 1366x768 Concrete drag applies to one face
PASS 1366x768 Four undo and redo steps restore the scene
PASS 1366x768 Face selection, Shift toggle, Select All, selection undo
PASS 1366x768 Modal Tab, right mouse flight, Escape cancel
PASS 1366x768 Zero page errors and localhost-only requests
Story 1 passed at both resolutions
```

### `node tests/shell-parity.cjs`

```
Region | R2 rect | R3 rect | Delta | Pixel diff | Icon delta | Result
titlebar | 0,0,1920,44 | 0,0,1920,44 | 0.0,0.0,0.0,0.0 | 0.55% | -none +none | PASS
projectbar | 0,44,1920,34 | 0,44,1920,34 | 0.0,0.0,0.0,0.0 | 0.05% | -none +none | PASS
modebar | 0,78,1920,34 | 0,78,1920,34 | 0.0,0.0,0.0,0.0 | 1.34% | -none +none | PASS
rail | 0,112,38,573 | 0,112,38,573 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
toolbox | 38,112,280,573 | 38,112,280,573 | 0.0,0.0,0.0,0.0 | 1.12% | -none +none | PASS
viewport | 318,112,1258,573 | 318,112,1258,573 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
right | 1576,112,344,906 | 1576,112,344,906 | 0.0,0.0,0.0,0.0 | 0.01% | -none +none | PASS
dock | 0,685,1576,333 | 0,685,1576,333 | 0.0,0.0,0.0,0.0 | 2.09% | -#i-delete +none | PASS
statusbar | 0,1018,1920,22 | 0,1018,1920,22 | 0.0,0.0,0.0,0.0 | 1.00% | -none +none | PASS
Shell parity passed
```

## 2. shell-parity 是否放水

**是，放水。** 测试通过不能证明图标已照搬。
- 图标比较只比“可见”图标：`tests/shell-parity.cjs:40-42` 先 `.filter(use => visible(use.closest('svg.icon')))`，`visible` 在 `:31-34` 按宽/高 0 判隐藏。这正是修订 R2 禁止的通用放宽。
- 我的全 DOM（含隐藏）对照（`audit-icons.cjs`）：R2 有、R3 无的完整清单 = `toolbox`：`bevel`、`check`（R2 隐藏的 `#operation` LAST OPERATION 残留，位于 `section#operation.hidden`，仍在 `#toolbox` 内）；`dock`：`delete`（Trash，修订唯一允许）。其余 7 区集合相等、无多余。
- 按修订 R2「只允许缺 delete」：`bevel`、`check` 属违规缺失，被可见性过滤藏掉。`:113` 的白名单还多放了 `#i-bevel`（超出修订允许）；但它不是关键——`check` 不在白名单，真正让测试通过的是可见性过滤。
- 像素/矩形未放水：`:68` 每通道 `>16`、`:123` `ratio<=0.03`，与 §4.2 一致；`:116` 只跳过 viewport（§4.2 允许），其余 8 区实测。`:105` 矩形 `<=4px`，9 区 delta 全 0。盲区是只比区域根矩形、不比内部元素（modebar 内部 7px 偏移因此漏过，见 §4）。
- 逐区（原样）：titlebar 0/0.55% ｜ projectbar 0/0.05% ｜ modebar 0/1.34% ｜ rail 0/0.00% ｜ toolbox 0/1.12% ｜ viewport 0/未测 ｜ right 0/0.01% ｜ dock 0/2.09% ｜ statusbar 0/1.00%（delta 均为 `0.0,0.0,0.0,0.0`）。
- 另注：首文字样式比较在 `:36` 跳过 `.dock-grip`；背景只比 `background-color`。

## 3. 视觉对照

逐区看 `r3/test-output/parity/*-{r2,r3,diff}.png`（差异处 4x 放大存本目录 `zoom/`）：

| 区域 | 像/不像 | 说明 |
|---|---|---|
| titlebar | 像（差 1 状态点） | 菜单/logo/窗口按钮一致；R2 的 `•` 未保存点可见，R3 `#dirty-dot` 永远 hidden（src 中无任何切换逻辑）。 |
| projectbar | 像 | 唯一差异是 Undo/Redo 的 disabled 状态（R2 点过 New scene 有历史，R3 新开页无），图标/字号/间距一致。 |
| modebar | 不像 | `#space-btn` 的 chevron 丢失 `.chevron` class：R2 9px vs R3 16px → 按钮 53→60px，pivot/snap 整体右移 7px；`#snap-size` 在 R3 disabled（computed opacity 0.7 vs 1）。像素 1.34%。 |
| rail | 像 | 0 差异像素。 |
| toolbox | 像（状态差） | 图标形状/粗细/大小、按钮/字体尺寸逐项相同（22x22、stroke 1.05、label 10px）。R3 给不可用项加原生 `disabled`，`button:disabled{opacity:.42}` 叠在 R2 `aria-disabled` 配色上更暗；且 R3 按 §1 置灰 Cylinder 等（R2 可用）。 |
| viewport | —（不比像素） | 默认相机下门洞可见（`r3-after-story.png` 正面墙上的矩形洞）。 |
| right | 像（空场景） | 空场景 0.01%；但选中对象后多处计算值与 R2 不同（§4 CSS 级联），测试的像素对照恰好没覆盖这些元素。 |
| dock | 不像（含允许项） | R2 Scenes/Trash+3 材质 vs R3 仅 Materials+4 材质（修订允许）；另有小偏差：R3 去掉 ⠿ 抓手使 tab 左移 11px；`.asset-action` disabled 变暗（§1 要求）。像素 2.09%。 |
| statusbar | 像 | 仅 `HTML prototype · R2` → `R3 prototype`（§1 明定）。像素 1.00%。 |

整屏 `r3-after-story.png` vs `prototype/duct_modeling_r2_preview.png` 最明显差异（≤10）：
1. 层级不同：R3 为 Object（CREATE/SHAPE）；R2 预览在 Modeling（SELECT/EDIT/CONNECT/CLEANUP，Bevel 激活）。
2. LAST OPERATION：R3 只读 Opening（4 参禁用）；R2 可编辑 Bevel（3 参 + clamp overlap）。
3. 视口内容：R3 单个空心盒+门洞+一块 Concrete+棋盘格；R2 整套 duct 模型、灰面。
4. 选中描边：R3 只画可见边；R2 含被遮挡边（R3.1 §2 要改掉的 X-Ray）。
5. Hierarchy：R3 仅 Block_01；R2 6 个对象。
6. Inspector：R3 Transform 只读、Mesh 显示 Faces/Triangles/Status；R2 有可编辑 Transform 与 Mesh source/Asset state。
7. Asset Browser：R3 仅 Content>Materials+4 材质；R2 文件夹视图（Scenes/Materials）+Trash。
8. 状态栏右端：R3 `R3 prototype` vs R2 `HTML prototype - R2`。
9. Toolbox 禁用按钮 R3 更暗；R2 中 Cylinder 等可用。
10. 标题栏 R3 无未保存圆点；R2 有（新场景后）。

## 4. 代码抽查

- **自绘 SVG / Unicode**：`rg "<path|<circle|↖|✥|↻|◇|⬡|✂|▢|◯" r3/src r3/index.html`（排除 icons.js）0 命中。icons.js 外唯一 SVG 标记是 app.js:118-120 的 Opening 拖动矩形 `<polygon>`（§2 要求）。`·`/`…`/`...` 是文字标点（但 R2 的 `···` 在 R3 是 `...`）。
- **icons.js**：与 `reference/r2-icons.js` **字节完全相同**（11190 B），ICONS 对象逐字相同、键集合相等（`compare-icons.cjs`）。
- **CSS 拆分：规则多重集 493/493 完全一致**（0 缺失、0 改值、0 新增；`audit-css3.cjs`），`r3-additions.css` 7 条不覆盖 R2 选择器。**但拆分破坏了级联顺序**：R2 末尾的“中性灰补丁”块（`r2-style.css:371-392`）被放进 `shell.css:187-201`（最先加载），而基线规则在 `panels.css:20-57`（后加载），于是基线反超。`audit-cascade3.cjs` 实测 12 个选择器的计算值与 R2 不同：`.section-title`（#b5c1ca vs R2 #bdc3c6）、`.axis-field`/`.axis-field input`、`.material-card`、`.mat-name`、`.mat-sub`、`.hierarchy-row(.selected)`、`.ins-section`（顶边 #323a40 vs #343739）、`.properties-pane`（min-height 0 vs 150px）、`.ins-field-label`、`.unit-label`、`.object-meta`。空场景截图看不到这些元素，所以 shell-parity 的像素检查漏过。
- **B1**：`verbs/block.js:46-48` 先 min/max + `Math.abs` 规范化；`validate.js:7-17` 校验法线背离盒心；`verb.js:20-23` 接入；geometry 测试对应项 PASS。
- **B2**：`verbs/opening.js:190` `!ev.ctrl && v0 - vMin <= 0.32` 吸附到 Sill 0（Ctrl 由 input.js:25-26 传入）；`verb.js:51` 状态给 door/window；story1 断言含 `door` PASS。
- **B3**：`ui/last-operation.js:6` 无操作整段 hidden；`:10` 只读加 `· Read only`；整屏图可见 `Opening · Read only`。
- **B4**：`input.js:195-206` `input` 事件合法数字立即 `editLast`；`:147-156` Enter→refresh+canvas.focus；`:147-151` Esc 恢复 `dataset.original`（focusin 记录 `:190-194`）。story1 相关断言全 PASS。
- **B5**：`ui/toolbox.js:3-14` 分组按 04 LOCKED，Hollow 只在 Object SHAPE（`:6`）；story1 断言 1920 两层级 `#palette` 不滚动 PASS。
- **视口 §2**：`render.js:63` 选中边 `depthTest:true`（只画可见边）；`:50-51` 仅 Hollow 内壳虚线 `depthTest:false`；门洞在默认相机可见（截图确认）。
- **其他偏差**：`installIcons`（`src/icon-view.js:12-13`）不像 R2 `hydrate`（prototype:192）那样保留占位元素 class → `#space-btn` 的 `.chevron` 失效（modebar 7px 偏移根因）；R2 的 `#asset-add`/`#asset-import` id 在 R3 丢失（materials.js 无 id）；`#dirty-dot` 无切换逻辑；dock 抓手 ⠿ 改用空 span。

## 5. 结论

**否（不能算“照搬 R2”）。**（1）icons.js 字节相同、CSS 规则多重集 493/493 相同、区域矩形/背景/首文字样式逐项对齐，外壳大方向已接近；
（2）但实现层面有真实偏差：`icon-view.js:12-13` 丢占位 class 使 modebar World 按钮宽 60 vs 53px、后方控件右移 7px；CSS 拆分把 R2 的末尾覆盖块放错加载顺序，12 个选择器计算值与 R2 不同（Inspector/Hierarchy 选中态可见）；dock 抓手缺失使 tab 左移 11px，`···`→`...`，`#dirty-dot` 从不显示；
（3）shell-parity 用“只比可见图标”的通用放宽掩盖了 toolbox 缺失 `bevel`/`check`（全 DOM 比较才会发现），且只比区域根矩形，因此“测试通过”既不能证明图标照搬、也不能证明内部布局与 R2 一致。
