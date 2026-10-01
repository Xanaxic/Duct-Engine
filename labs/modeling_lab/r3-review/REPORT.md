# R3 复验报告

> 2026-10-02 仓库清理：本目录的截图、审阅脚本和运行日志按 lab 的 `.gitignore` 停止跟踪，仍保留在当前本地目录。下文中的文件名是原审阅证据记录；新 checkout 不包含这些 scratch，只保留 BRIEF 和 REPORT。

审阅者：opencode（deepseek）。未修改 `r3/` 任何文件；仅写 `r3-review/`。walkthrough 脚本：`walkthrough.cjs`，截图：`shots/`。

## 1. 测试输出（原样）

`node tests/geometry.mjs`：
```
PASS Block is six closed faces
PASS Zero-height Block is one face
PASS Hollow is twelve closed faces
PASS Hollow inner bounds
PASS Hollow thickness clamps to 1.59
PASS Door has 27 closed valid faces
PASS Window has 30 closed valid faces
PASS Door and adjacent window remain closed without T-junctions
PASS Triangulation is deterministic
9 geometry checks passed
```

`node tests/story1.cjs`：
```
PASS Block via drag and numeric fields
PASS Hollow via Toolbox and Enter
PASS Opening via wall drag and editable Last Operation
PASS Concrete drag applies to one face
PASS Four undo and redo steps restore the scene
PASS Face selection, Shift toggle, Select All, and merged selection undo
PASS Tab stays modal, right mouse flight preserves verb, Escape cancels
PASS Zero page errors and localhost-only requests
Story 1 passed
```

## 2. 测试是否作弊

`story1.cjs` 里 `page.evaluate` 只有一处，是只读状态快照：
- `tests/story1.cjs:27` `page.evaluate(() => window.__r3Read())`（由 `snapshot()` 在 :52,62,76,88,102,109,113,117,130,134,137,145,154,156 调用）。
- `window.__r3Read` 在 `src/app.js:32-36` 返回 `clone({...})`，不写入、不触发操作。其余交互全部是真实 `page.mouse.*` / `page.keyboard.*`；DOM 读取（:41,44,74,92）也仅用于断言。结论：**不构成作弊**；唯一依赖是应用公开了测试读口。
- 但测试坐标是相对视口 bbox 的比例，且固定 1600×1000（`tests/story1.cjs:23,39,70,97`），随画布宽高比改变会落到不同世界点（见第 6 节）。

`geometry.mjs` 直接 import 内部模块做单元测试（§7.1 允许）。预期数字与 §7.1 逐条一致：6/1/12 面、内壳 `[[0.16,3.84],[0.16,6.24],[0.16,3.04]]`（:17）、夹紧 1.59（:19）、门 27 面且洞口 x[1.44,2.56] z[0.16,2.40]（:23-27）、窗 30 面（:31）、门+邻窗无 T 接缝（:37）、三角化确定性（:39）。

## 3. 视觉对照（1920×1040，看 `shots/`）

| 区域 | R2 | R3 | 结论 | 截图 |
|---|---|---|---|---|
| 标题栏/菜单 | 品牌 + File…Help + 居中场景名 + 右侧下拉/窗口按钮 | 品牌 + File/Edit/Create/Scene/Build/Tools（全灰）+ "Modeling Lab" | 有，简化：无 Debug/Window/Help、无右侧控件 | 00 |
| 工作区标签 | Scene/Materials/Animation/Profiler/Debug + 齿轮 | Scene(选中)/Materials/Animation（灰） | 有，简化：无 Profiler/Debug/齿轮 | 00 |
| 模式栏 | OBJECT/MODELING、Vertex/Edge/Face、World/Pivot/Snap/Tris/X-Ray，右 "Geometry workspace" | 同左，右显示 "OBJECT" | 有，对齐良好 | 00,13 |
| 左侧竖条 | 约 5 个工具图标 | 4 个（↖ ✥ ↻ ◇） | 有，少一个 | 00 |
| Toolbox | 约 280px 图标网格，分组随层级，底部固定 LAST OPERATION | 280px 图标网格；Object=SHAPE/MODIFY，Modeling=SELECT/EDIT/CONNECT；底部固定 LAST OPERATION | 有，尺寸合 200–280；Modeling 缺 CLEANUP，CONNECT 按钮被裁 | 10,11 |
| 视口 | 顶部 Perspective/Lit/Show/Camera、Focus/Player/Single | Perspective/Lit/Show、Focus/Player，无 Camera/Single | 有，简化 | 00,03 |
| 右侧 Hierarchy+Inspector | Hierarchy 带过滤框+多对象树；Inspector 有 Transform(Position/Rotation/Scale)/Surface/Mesh source | Hierarchy 有 Scene/Layers/Sets 但无过滤框；Inspector 只有 Dimensions/Surface/Mesh(Faces/Triangles/Status)，无 Transform | 有，简化：缺 Transform、缺过滤 | 00 |
| 底部 Asset Browser | 工具条(Add/Import)+SOURCES 目录树+Content 文件夹+搜索/排序 | 标签页 + "Materials 4 assets" + 4 色块 | 有，简化（§1 明确不做文件夹与搜索） | 00 |
| 状态栏 | 左：选择/快捷键提示；右：HTML prototype:R2/Editor Ready/… | 左：当前动作提示；右："0 objects · 16 cm snap" | 有，对齐良好 | 00,03,13 |

逐项回答：
1. 布局整体对得上，缺的都是 §1 明说不做的；相对 R2 最明显的走样是 Inspector 缺 Transform 区。
2. LAST OPERATION 固定底部（`index.html:37`、`style.css:150-153`）；**空闲时不隐藏**，显示 "No operation yet"（`last-operation.js:4`，见 00）；只读时仍占位显示参数（10/11）。
3. 灰按钮 `title="Not in R3"`（`toolbox.js:19`；walkthrough 断言 `disabledTooltip="Not in R3"`）。原生 tooltip 不进入页面截图，视觉**未验证**。注意：已实现但当前不可用的动词显示具体原因（如无选择时 `Opening: select a box`），不是 "Not in R3"。
4. 无中文字符：DOM 文本 + title/placeholder/alt 扫描 `cjk=[]`。PASS。
5. 几何可读：门洞可见（13 中前墙矩形洞与隧道，可透见 Concrete 面）；材质只贴一面（Inspector "Blockout Grey, Concrete"，状态 concreteFaces=1）；Hollow 内壳虚线在 02/02a 存在，但默认缩放下与橙色背面边线混杂，虚线节奏不可辨。

## 4. 代码规格对照（file:line）

| 检查 | 结论 | 证据 |
|---|---|---|
| 文件 ≤400 行、行 ≤140、无压缩/base64 | PASS | 最大 `src/verbs/opening.js` 203 行；最长行 `src/ui/statusbar.js:3` 136 字符；`rg base64\|eval` 无命中 |
| 所有动词经 `verb.js`；verbs/*.js 无 addEventListener/键盘 | PASS | `src/verb.js:7,52-165`；`rg addEventListener src/verbs` 无 |
| 提交走 validate，失败/无变化不入历史 | PASS | `src/verb.js:100-105`；`src/history.js:7` |
| Esc 取消；右键不取消而是飞行（D65） | PASS | `src/verb.js:129`；`src/input.js:55,146` |
| 敲过数字的字段不再跟随鼠标 | PASS | `src/verbs/block.js:30,36`；`hollow.js:45`；`opening.js:191` |
| LAST OPERATION 修改替换同一步历史 | PASS | `src/verb.js:148-164`（`replaceLast` :161）；`src/history.js:18` |
| Opening 做 T 接缝消除（两方向） | PASS | `src/verbs/opening.js:104-128`，调用 :159 |
| 拖材质遵守 D63 | PASS | `src/app.js:149-158`（悬停面在选区→贴整选区） |
| 世界对齐 UV 投影 | PASS | `src/render.js:32-38` |
| 选择进 undo 且连续合并（D64） | PASS | `src/app.js:102-109`；`src/history.js:9-10` |
| §1"不做"清单未偷做（范围膨胀） | PASS | `src/input.js:147-156` 仅 undo/redo/全选/Tab/B/F/3；`src/ui/toolbox.js` 只有 3 个动词有 id；无 G/R/S、Q/W/E/R 变换、`/`、X-Ray、菜单、快照、目录/搜索、灯光 |
| 额外：Block 负向拖拽法线朝向（§4.1 法线朝外） | FAIL | `block.js:29-31` 把可能为负的 width/depth 直接交给 `blockMesh`；`mesh.js:29-34` 生成朝内法线，`validate.js` 不检查法线故静默通过 |
| 额外：LAST OPERATION 空闲隐藏 | FAIL | `index.html:37` 常驻；`last-operation.js:4` 显示 "No operation yet" 而非隐藏 |

## 5. ISSUES 评估

- LAST OPERATION 只读时机：**合理**（相机不冻结；选择/模式/Snap/Tris/新动词/材质/撤销都冻结，见 `app.js:49-51,105,163,173,182,189`）。撤销后保留只读参数可查看，但参数已不代表当前场景，易误读。
- Hollow 新内表面用默认 Blockout Grey：**合理**（本故事先 Hollow 后贴材质）。
- 多盒子 Hollow 统一夹紧到最小上限：**合理**（`hollow.js:21-24`）。
- Opening 反向面配对取最近且投影重叠、不跨物体：**合理**（`opening.js:20-38`）。
- 隧道面沿用 F 材质：**合理**（`opening.js:154`）。
- R 取两面投影交叠矩形：**部分合理**；矩形墙成立，非矩形墙会失真，属已声明限制。

## 6. 最严重的 5 个问题

1. **Block 负向拖拽生成朝内法线**：`block.js:30` 不取绝对值，`block.js:41` 只按 `Math.abs` 判最小尺寸；`mesh.js:29-34` 对负宽/深翻转面朝向，`validate.js` 不校验法线，静默通过（node 实测宽 -4 时底面法线 +Z、顶面 -Z，与 §4.1「法线朝外」矛盾）。
2. **门/窗判定脆弱且测试不可迁移**：`opening.js:181-192` 只按起点高度决定 door/window；实测起点 z=0.16→door、z=0.4→window，无贴地吸附。且 `story1.cjs` 用固定 1600×1000 的比例坐标，画布宽高比一变就落错位置，1920×1040 下需重算（`story1.cjs:70`）。
3. **LAST OPERATION 空闲不隐藏、只读仍占位**：`last-operation.js:4` 显示 "No operation yet"，`index.html:37` 常驻 155px；BRIEF C.2 期望空闲隐藏。输入用 `change` 事件（`input.js:171`），必须失焦才生效。
4. **Modeling Toolbox 在 1920×1040 被裁**：`.tool-scroll` 高度不足，CONNECT 的 Bridge/Sew/Merge 落到滚动区下方不可见（`toolbox.js:10`，`11-modeling-toolbox.png`）。
5. **选中物体的全部面（含背面）都以 `depthTest:false` 画橙边**：`render.js:47-56,128-130` 让隐藏边压在正面上，网格呈杂乱 X 形，Hollow 内壳虚线被淹没（`02-hollow`/`02a-hollow-preview`）。

摩擦/缺口：BRIEF 要求 1920×1040 的真实鼠标走查，而 `story1.cjs` 的坐标硬绑定 1600×1000；复验时改用 three.js 按相机投影重算坐标，仍受 `window.__r3Read` 只读钩子便利。Opening 拖拽起点须落到距地一个吸附单位内才出 door，这本身就是可用性缺口。
