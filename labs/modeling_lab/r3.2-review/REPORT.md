# R3.2 复验报告

审阅者：opencode / deepseek-v4.1-flash。只写 `r3.2-review/`，未改 `r3/` 或仓库其他文件。环境：Windows，Node v22.17.0，Playwright 1.55.1。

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
exit 0。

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
exit 0。

### `node tests/shell-parity.cjs`

```
Selected right styles passed
Region | R2 rect | R3 rect | Delta | Pixel diff | Icon delta | Result
titlebar | 0,0,1920,44 | 0,0,1920,44 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
projectbar | 0,44,1920,34 | 0,44,1920,34 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
modebar | 0,78,1920,34 | 0,78,1920,34 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
rail | 0,112,38,573 | 0,112,38,573 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
toolbox | 38,112,280,573 | 38,112,280,573 | 0.0,0.0,0.0,0.0 | 0.65% | -none +none | PASS
viewport | 318,112,1258,573 | 318,112,1258,573 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
right | 1576,112,344,906 | 1576,112,344,906 | 0.0,0.0,0.0,0.0 | 0.00% | -none +none | PASS
dock | 0,685,1576,333 | 0,685,1576,333 | 0.0,0.0,0.0,0.0 | 1.76% | -#i-delete +none | PASS
statusbar | 0,1018,1920,22 | 0,1018,1920,22 | 0.0,0.0,0.0,0.0 | 1.76% | -none +none | PASS
Shell parity passed
```
exit 0。

### `node tests/viewport-look.cjs`

```
PASS grid contrast 34.50%; scanlines 47, 42, 44, 78, 89
PASS face brightness top=134.13±3.18, front=72.55±2.07, side=95.89±2.45
PASS 32 cm dropdown changes Block snapping
Viewport look passed
```
exit 0。

## 2. 测试是否放水

**shell-parity — 已不放水。** 图标不再按可见性过滤（`tests/shell-parity.cjs:39-40` 直接 `querySelectorAll('svg.icon use')`，`visible` 只留给 `:35` 首文字）；白名单只剩 `:188` `dock → ['#i-delete']`，`#i-bevel` 已删；内部对照覆盖 §2 全部选择器（`:51-52` `.tool/.context-btn/.menu-button/.workspace-tab/.rail-btn/.hierarchy-row/.section-title/.axis-field` + `[id]`），矩形 ≤2 px（`:84-87`）、`color/background/fontSize/opacity` 完全相等（`:88-93`），差异逐条 DIFF，本轮 0 条；含选中态对照（`:209-253`，R2 选 `Wall_Module_A`、R3 选 `Block_01`，只比 `right` 计算样式）。

**opacity 白名单** 7 项（`:73-76`）：`cylinder/wedge/stairs/arch`、`#asset-add/#asset-import/#asset-filter`。`audit-opacity.cjs` 实测 R3 这 7 项皆 `disabled opacity=0.42`（R2 可用），确为 R3 范围外；`#snap-size` 不在白名单且 `opacity=1`。无真实可用元素被豁免。

**viewport-look — 阈值与 §1.5 全一致。** `:97-98` `>10` 且 `≥3%`；`:100-111` 5 条扫描线 0.47–0.59 各 ≥4 次起伏；`:154` 均值 70–200、`:161` 两两差 ≥20、`:156` 面内 stddev ≤12；采样点由 `__r3Read().camera` 的 view/projection 投影（`:36-49`），非写死坐标。

**对比上轮**：未发现改预期值或放宽阈值；shell-parity 反而收紧（新增内部/选中对照、去掉可见性过滤），viewport-look 为新文件。

## 3. 上轮问题逐项（已修 / 未修 + 证据）

| # | 状态 | 证据 |
|---|---|---|
| P1 | 已修 | `index.html:13` 最后加载 `style/r2-late.css`（= R2 371-510）；`audit-css-order.cjs` R2/R3 各 493 条规则**顺序完全一致**；`audit-cascade3.cjs` 16 选择器 R2==R3（上轮 12 个不同，含 `.section-title`→#bdc3c6、`.properties-pane` min-height 150px）。 |
| P2 | 已修 | `icon-view.js:12-14` 保留占位 class + `data-size`；`audit-offsets.cjs` `#space-btn` 宽 52.6=R2、chevron class=`icon chevron`；`audit-modebar-state.cjs` 在 R2 清空态下 `#space-btn/#pivot-btn/.snap-control` x、宽逐项相等。 |
| P3 | 已修 | `index.html:226-239` 恢复隐藏 `#operation`（bevel:228、check:238）；`audit-icons.cjs` toolbox 全 DOM 12/12、集合相等。 |
| P4 | 已修 | `index.html:388` `⠿`、`:355`/`:379` `···`；`audit-offsets.cjs` `.dock-grip` x=4.0 w=17.3=R2、`.tray-tab.selected` x=24.3（11 px 左移消失）。 |
| P5 | 已修 | `materials.js:10-11` 恢复 `#asset-add`/`#asset-import`；两按钮矩形与 R2 逐值相同。 |
| P6 | 已修 | `app.js:83-84` 按 `savedObjects` 切换；`audit-offsets.cjs` 空场景 hidden、建 Block 后 `display:block`。 |
| P7 | 已修 | `statusbar.js:4-8` 只列 Tab/F/B/Shift/RMB，无 `/ focus`（R2 prototype:417 有）。 |
| P8 | 已修 | `index.html:161-167` 选项同 R2、无 `disabled`；`audit-offsets.cjs snapDisabled=false`；`viewport-look.cjs:133-137,168-181` 实测 16→8→16→32 cm 并改变吸附。 |

P1–P8 **全部已修**；上轮 bevel/check 缺失、12 选择器级联差异、modebar 7 px、dock 抓手 11 px 均已消失，`#dirty-dot`/`···`/两 id 恢复。

## 4. 视觉（视口 + 外壳）

**视口产物**（`r3/test-output/viewport/`）：`empty.png`、`scene.png` 网格清晰铺到地平线并随距离淡出，X 轴红、Y 轴蓝，背景深灰 `#3a3d40`；`samples.png` 三采样框落在顶/前/侧面，均值 134.13/72.55/95.89、两两差 61.6/38.2/23.3（≥20）、面内 stddev ≤3.18（≤12）；仅地平线附近有轻微摩尔纹（掠射角走样）。

**前后变化**（`r3.2-review/r3-after-story.png` vs `r3.1-review/r3-after-story.png`）：上轮视口近黑无网格、提示含 `/ focus`、标题栏无未保存点；本轮网格 + 红蓝轴线铺满视口、提亮盒面、提示改为 `B Block`、标题栏出现灰点、dock `⠿`/`···` 归位。

**与 `prototype/duct_modeling_r2_preview.png` 对比外壳**，仍存差异（均已归类，R3 为 Object + 故事 1，R2 为 Modeling + 整套模型）：

| # | 差异 | 归类 |
|---|---|---|
| 1 | 层级与 Toolbox 组（Object CREATE/SHAPE vs Modeling SELECT/EDIT/…） | 范围 |
| 2 | LAST OPERATION：Opening·Read only vs Bevel·Adjust | 范围 |
| 3 | 视口内容：单空心盒+门 vs 整套 duct | 内容 |
| 4 | 选中描边：仅可见边 vs 含被遮挡边（X-Ray） | R3.1 §2 明定 |
| 5 | Asset Browser：Content/Materials vs Scenes/Materials+Trash | ISSUES 明定 |
| 6 | 状态栏 `R3 prototype` vs `HTML prototype · R2`、提示无 `/ focus` | 范围 |
| 7 | 视口右上朝向 gizmo：R2 有，R3 `#axis-widget` 未绘制 | Not in R3 |
| 8 | 视口左上 `116 edges · 1 mesh`：R2 Modeling 信息 | 范围 |
| 9 | Toolbox 禁用按钮更暗（`button:disabled{opacity:.42}`） | 范围 |
| 10 | Hierarchy：Block_01 vs 6 对象 | 内容 |

逐区像素差：titlebar/projectbar/modebar/rail/right 0.00%，toolbox 0.65%、dock 1.76%、statusbar 1.76%，后三者均为上表范围/内容项。**未见范围外外壳差异。**

## 5. 结论

**外壳能否算“照搬 R2”：是。** （1）`icons.js` 与 R2 字节相同，全 DOM 图标集合逐区相等（仅 dock 缺 `delete`，为唯一允许项）；（2）R2 派生 CSS 493/493 按加载序一致、16 选择器计算值全等、内部元素 ≤2 px 且四样式相等（选中态亦过）；（3）P1–P8 全修，残留像素差均属范围/内容，且测试已去放水，非靠放宽阈值通过。

**视口观感是否达标：是。** （1）网格对比 34.50%（≥3%），5 条扫描线 47/42/44/78/89（≥4），红/蓝轴线 + 深灰背景；（2）三面 134.13/95.89/72.55 ∈ 70–200，两两差 ≥23.3、stddev ≤3.18；（3）截图确认网格被几何体正确遮挡并随距离淡出、三面明暗清晰分离。
