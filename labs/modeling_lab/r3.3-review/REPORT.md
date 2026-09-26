# R3.3 复验报告

审阅者：opencode / deepseek。只写 `r3.3-review/`，未改 `r3/` 及仓库其他文件。Windows、Node v22.17.0、Playwright Chromium，1920×1040；截图存 `shots/`。

## 1. 测试输出（原样）
```
$ cd labs/modeling_lab/r3 && node tests/geometry.mjs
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
$ node tests/story1.cjs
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
$ node tests/shell-parity.cjs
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
statusbar | 0,1018,1920,22 | 0,1018,1920,22 | 0.0,0.0,0.0,0.0 | 1.72% | -none +none | PASS
Shell parity passed
$ node tests/viewport-look.cjs
PASS grid contrast 12.41%; scanlines 47, 44, 44, 42, 38
PASS face brightness top=134.13±3.18, front=72.55±2.07, side=95.89±2.45
PASS 32 cm dropdown changes Block snapping
PASS F frames the selected mesh, including after RMB and WASD
PASS RMB look, WASD translation, horizon red width 5 px
Viewport look passed
$ node tests/hollow-feel.cjs
PASS unavailable Toolbox reason, Not in R3 feedback, and three-second return
PASS F with empty selection leaves camera unchanged
PASS empty upper-third grid has no fine lines: 0, 1, 40
PASS button Hollow ignores pointer movement; same button confirms and restores idle state
PASS post-confirm viewport drag does not create another object or history step
PASS projected handle drag adjusts thickness without confirming, then viewport click confirms
PASS H inside viewport uses keydown position and Escape restores solid block
PASS H outside viewport falls back to button-style fixed thickness
PASS Ctrl handle drag temporarily disables snapping
PASS Hollow handle follows the camera during RMB flight
PASS handle press and release keeps preview until another viewport click
PASS clicking another verb cancels Hollow without starting Opening
PASS active LAST OPERATION input changes preview and Enter confirms
PASS undo and redo restore editable top operation or hide it in empty scene
Hollow feel passed
```

exit 0 ×5，五条全部通过。

## 2. 测试是否放水
**hollow-feel 覆盖 §4 的 15 步：全有，4 处偏弱。** 步 1（:147-162）部分：鼠标只到 `x+width-30`（距右缘 30 px，非最边缘），只在终点断言一次 0.16。步 2/3（:163-191）是：步 3 起点/终点由 `camera.view/projection` 投影（:22-34、:112-113），实际手柄中心与投影点 <2 px（:115-116），拖后仍预览、点空白确认 0.32。步 4（:188-191）是精确 `'0.64 m'`。4b/4c/5/6c/6d/6e/6f/7 见 :197-204/:232-239/:241-247/:72-81/:173-180/:249-262/:264-274/:84-89。步 6（:157-170）只查 `includes('Click/Enter confirm · Esc cancel')`，未核对 C6 全串。步 6b 部分：story1 只有 `b` 键路径（:60、:187），无 Block 按钮/拖高度。步 8（:91-108）弱：3 条扫描线、亮段 ≤60，实测 0/1/40；未测“间距 <1 m”；S2 的 3/6、25/40 m 数值无断言。

**ISSUES 改的旧断言仅 shell-parity 两处（ISSUES.md:26-27），均与 D75/C6/S3 真冲突，非借机放宽。** statusbar 整区 ≤3% → 左右两段各 ≤3% + 精确断言新提示全文（shell-parity.cjs:200-209）；中间 95–800 px 不再逐像素比较，但该带内容即强制更换的提示文字，其元素位置/高/颜色/字号仍逐项比（:84-95）。`#status-hints` 宽度 ≤2 px 豁免（:85）是 S3 加长文字的最小豁免；R3.3 工作区只改 shell-parity 一个旧测试。

**其他三条 vs R3.2**：geometry.mjs、story1.cjs 自上次提交未改动；viewport-look.cjs 阈值与 R3.2 报告全一致（≥3%、5 扫描线 ≥4、亮度 70–200、stddev ≤12、两两差 ≥20）且新增 F 定位与 RMB 飞行检查；opacity 白名单仍原 7 项。未发现放宽。

## 3. 新手亲手试（A–F，表格 + 截图文件名）
**A. README「Hollow 人工检查清单」**

| 步 | 做了什么 | 看到什么 | 判定 |
|---|---|---|---|
| 1 | 空选悬停/点击 Hollow | tooltip 与状态栏同为 `Hollow: select one or more boxes`（11/12-*.png） | 符合 |
| 2 | B 建 4×6.4×3.2 盒（13-*.png），点 Hollow，鼠标到中心再右缘（14/15-*.png） | 4.00×6.40×3.20；恒 0.16 m；外壳半透明+内壳白虚线 | 符合 |
| 3 | 拖橙点 0.16→0.32 松开（16/17-drag-mid/18-released.png），点空白（19-*.png） | 拖动改厚；松开仍预览；点空白才确认、手柄消失 | 符合 |
| 4 | 撤销 Hollow，视口内按 H 右移 100 px，Esc（20-h-key-064/21-after-escape.png） | 0.64 m；Esc 后实心 6 面 | 符合 |
| 5 | 再点 Hollow，Thickness 输 0.32，Enter（22-typed-032/23-confirmed-032.png） | 立即 0.32 m；Enter 才确认（12 面） | 符合 |
| 6 | 确认后空白拖动、撤销两次（24/25-undo-once/26-undo-twice.png） | 无新物体；只拖动时 1 次→可编辑 Block、2 次→隐藏；拖后又点空白则首次撤销先恢复选择 | 部分 |

**B. 不看清单盲做**（30-blind-open…36-blind-confirmed.png）：点 Block→拖底面→键入尺寸→点 Hollow→输 0.32→Enter 一次走通；犹豫点：高度怎么给（靠状态栏 `raise height or type`）、Tab 字段顺序（靠 LAST OPERATION 猜）。

**C. 刻意犯错**：空选点 Hollow/按 H → 原因（31/41/42-*.png）；空选按 F → `F · nothing selected` 且相机未动（33/74-*.png）；Hollow 中乱晃 → 0.16 不变（43-wiggle.png）；点 Opening → Hollow 取消、未启动（44/94-*.png）；点灰 Cylinder/Clip → Hollow 不变但状态栏无原因（80-grey-click-50ms、98-grey-during-hollow-full.png）；确认后多点/拖 → 无 Block_02（47/57-*.png）；撤销到空场景 → LAST OPERATION 隐藏（49-undo-to-empty.png）。

**D. 手柄**（51-handle-zone、99-handle-zoom.png）：在最近竖直面（前脸）顶边的内壳边上；橙点 12 px+深描边、右侧 8 px `0.16 m` 清晰；悬停像素 83→150（≈12→16 px，50-handle-hover.png）；拖动 class=`hollow-handle dragging`（99-dragging-class.png），CSS `cursor:grab/grabbing`（r3-additions.css:14,18）；RMB 转 150 px、W 500 ms 后手柄 872,384→1347,425→1472,429，始终贴盒顶边（96/97-*.png）。

**E. 反馈**：按下态 61-block-pressed.png（测试断言 `matrix(1,0,0,1,0,1)`、`rgb(31,32,33)`）；进行中高亮 62-hollow-active-toolbox.png（class=`tool active`），确认后移除 63-*.png；悬停 key-tag B/H/O（60-hover-block/hollow/opening.png），Clip 无（测试）；状态栏逐段文字见 §4 C6。

**F. 网格**（70-empty-default、72-upper-third、73-middle-third、99-far-grid.png）：空场景默认相机；上三分之一亮段 0/1/40，无细线/灰糊，仅地平线边缘主线收敛 → 符合 S2。

## 4. R3.3 逐条（做到 / 没做到 / 部分 + 证据）
- C1 做到：按钮触发后鼠标在视口移动不影响厚度（14-15）；只有手柄拖动改（截图 17；测试 1）。
- C2 做到：视口内按 H 右移 100 px = 0.64 m（20）；鼠标在 Toolbox 上按 H = 0.16 回落（实测）。
- C3 部分：视口左键（A3）、Enter（A5）、同按钮（实测）确认；Esc（A4）、另一动词按钮取消且不启动（实测，截图 94）均对；「点灰按钮显示原因」在动词进行中缺失（80-82、98）。
- C4 做到：`:active` 规则存在（r3-additions.css:11）；按下/进行中/结束截图 60-63；进行中 class=`tool active`（测试断言）。
- C5 做到：B/H/O key-tag 仅悬停显示（60-*）；可用 tooltip `Block (B)`/`Hollow (H)`/`Opening (O)`；Clip 无 tag（测试）。
- C6 做到：`Hollow · drag handle or type · Click/Enter confirm · Esc cancel`；空闲恢复 S3 文案。
- §1.5 基本做到：Block 两路径不受影响（盲测按钮触发 / story1 B 键）；C2 公式 ✓；手柄命中圆内按下不确认 ✓；灰按钮原因期间缺失（同 C3）；手柄位置/每帧投影/HTML 叠加（缩放不变形）/标签 ✓（51、96-97）。
- §2 做到：默认 0.16 即时；预览半透明+白虚线（14）；多框单手柄、厚度作用于全部（55-57，确认后 2×12 面）；直敲 0.48/0.32（实测）；确认后 Thickness 可编辑、手柄消失（19/23）；上限 1.59（geometry 测试）。
- S1 做到：空选 F 相机像素差 0 + `F · nothing selected`（33/74）。
- S2 做到（视觉）：上三分之一无次线（72）；scanlines 47/44/44/42/38（测试 8 阈值偏松，见 §2）。
- S3 做到：空闲文案全场景一致（全部日志）。
- U1 做到：不可用给具体原因，可用给 `名字 (键)`（实测）。
- U2 部分：空闲点灰按钮 → `Not in R3` 3 s 后恢复（实测）；动词进行中点灰按钮状态栏无原因（80-82、98）。
- U3 做到：确认后多点/拖不生成 Block_02（47/57）。
- U4 做到：进行中输 0.32 只改预览（仍 active），Enter 才确认（A5）。
- U5 做到：撤销 1 次→Block 可编辑、2 次→隐藏（实测；25-26 为点过后的序列）；空点产生的选择撤销会先被消费（24-25）。

## 5. 结论
**能。** 用户照 README 清单 6 步能顺利做完 Hollow；盲做也能完成，只是高度/Tab 顺序要试。最影响手感的 3 个问题：
1. 动词进行中点击灰色按钮状态栏没有任何原因反馈（§1.5/U2 未落地）。
2. 确认后在空白处点过（取消选择）再撤销，第一次 Ctrl+Z 只恢复选择、不动几何，容易被当成“撤销坏了”。
3. 已 Hollow 的盒子仍被选中时，Hollow 变灰并提示 `Hollow: select one or more boxes`（明明已选中），文案误导；要改厚度得走 LAST OPERATION。
