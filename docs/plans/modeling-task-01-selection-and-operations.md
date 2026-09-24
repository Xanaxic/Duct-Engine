# 任务 01：选区归用户 + 操作不再是工具

执行者须知：
- 只改 `labs/modeling_workspace/` 下的文件。不改 PRD，不改其他目录，不提交 git。
- 本文每一条都是必须做的，没写的不要做。不要"顺便"改布局、样式、文案、几何算法。
- 行号会漂移，按函数名定位。每完成一节，按该节"自测"执行并记录结果。
- 遇到本文没覆盖、且你需要做选择的情况：停下，列出问题，不要自己决定。
- 产品背景见 `docs/plans/modeling-interaction-spec.md`（本任务对应其 §0 铁律 1/3/4、§3、§4）。

## 术语（本文中含义固定）

- **选区**：`model.state.components`（objectId → 索引数组）+ `model.state.domain`。
- **显式选择手势**：视口左键点击/Shift 点击/Ctrl 点击、框选、Alt 点击 Loop/Ring、A 全选、Alt+A 清空、
  反选、Grow/Shrink、1/2/3/4 切域、Hierarchy 行点击、Object↔Modeling 切换。
- **工具**：select / move / rotate / scale / create / extrude / bevel / loopCut。
- **操作**：bridge / fill / gridFill / merge / dissolve / sew（任何 `isMeshOperation(type)` 为 true 的类型）
  以及 delete / separate / flip / duplicate。

**规则 R1：除显式选择手势外，任何代码路径都不得修改 `components`、`componentOrder`、`domain`、`selection`。**

**R1 例外 E1（唯一例外，裁定于 2026-09-24）：操作提交时的选区重映射。**
操作改变拓扑或对象归属后，允许、且必须把选区映射到结果几何，目的只有"保持用户原来选的东西仍被选中"。规则：

1. **时机**：只在操作成功的同一事务内执行（预览重算与提交都用同一映射）。操作失败、取消：选区一字不改。
2. **不变项**：`domain` 永不改变。未参与操作的对象，其 `components` 不动。
3. **存活元素**：原选中且在结果中仍存在的元素（含被移动、缩小、改变邻接的元素），按操作给出的映射换成新索引，保持选中。
4. **消失元素**：已删除、被合并掉或无法映射的元素，从选区移除。**禁止按旧索引号猜测对应关系**；
   某个操作若给不出映射，就清空该对象的选区，并在交付说明里列为"缺映射的操作"。
5. **新增元素**：默认不加入选区。只有以下例外：
   - Loop Cut：选中全部新环边（PRD §3.6 已规定），此时域切为 Edge 是**唯一允许的域变化**。
   - Merge：选中合并后得到的点（Vertex 域）或存活的边/面。
   - Extrude：选中移出去的顶盖面（它们就是原来选中的面，按第 3 条映射，不是新增）。
6. **跨对象合并**（Bridge/Sew/Merge 连接两个对象）：结果对象为活动目标对象；来自被并入对象的选中元素映射进目标对象的
   `components`，被并入对象的键删除；`selection`/`active` 指向目标对象。
7. **顺序**：`componentOrder` 按同一映射更新，消失的条目删除；存活条目保持原相对顺序。
8. **历史**：撤销恢复操作前的完整选区（含被并入对象的选区）；重做恢复映射后的选区。
   Last operation 改参数时，从**操作前**选区重新映射，不在上一次映射结果上叠加。
9. **悬停/活动元素**：指向已消失元素的悬停与活动引用清空。
10. **Delete**：被删元素全部消失，按第 4 条结果为空选区，属于正常结果，不算缺映射。

E1 不授权任何其他改写：工具激活、切换对象、打开菜单、失败路径仍受 R1 约束。
自测 3(d) 的期望同步为：Ctrl+Z 后选区恢复为 b) 的 8 条边、分属两个对象；自测 3(c) 提交后选区为映射到合并对象上的那 8 条边
（桥接后它们成为内部边，仍然存在，所以仍选中）。

---

## 第 1 节：Modeling 下点击另一个对象不得清空选区

**现状根因**：`viewport.js` 的 `pick()` 末尾，在组件没命中时返回 `{ ...objectHit, activate: true }`；
pointerup 处理里 `hit?.domain` 为空、`hit?.id` 存在，于是调用 `this.document.selectObject(hit.id, down.shift)`，
而 `selectObject` 内部调用 `clearComponents()`，清空全部组件选区。

**改法**：
1. `viewport.js` pointerup 选择分支（包含 `else if (hit?.id) this.document.selectObject(hit.id, down.shift);` 的那段）：
   当 `state.mode === "modeling"` 时：
   - 命中组件（`hit.domain` 存在）：维持现状调用 `selectElement`，第二参数只用 `down.shift`
     （删除 `|| isMeshOperation(this.tool)`，见第 3 节）。
   - 只命中对象（`hit.id` 存在、`hit.domain` 不存在）：
     - 若 `down.shift` 或 `down.ctrl`：**什么都不做**（不改选区，不改 active）。
     - 否则：清空组件选区（`selectElement(null, false)`），并把 `state.active` 设为该对象 id，
       `state.selection` 设为 `[该对象 id]`。不得调用 `selectObject`。
   - 什么都没命中：`down.shift`/`down.ctrl` 时什么都不做；否则 `selectElement(null, false)`。
   Object 模式分支保持现状。
2. `document.js` 的 `selectElement(index, additive, objectId)`：新增 Ctrl 减选。签名改为
   `selectElement(index, mode, objectId)`，`mode` 取 `"replace" | "toggle" | "remove"`。
   - replace：清空后只选它。toggle：已选则移除，未选则加入。remove：已选则移除，未选不变。
   - 更新全部调用点：viewport pointerup（Shift→toggle，Ctrl→remove，否则 replace）、`app.js` 的
     `targetWeld`、`beginBevelFromSelection`、`openViewportMenu` 内调用。旧 `true/false` 分别映射到 toggle/replace。
3. `selectTopology`（Alt 点击 Loop/Ring）同样支持 Shift=追加、Ctrl=移除，跨对象不清空其他对象。

**自测 1**：场景用启动自带的 Loading platform 与 Step 01。Modeling、Edge 域。
a) 点击 Loading platform 一条边 → 状态栏 `1 edge selected`。
b) Shift 点击 Step 01 的**面中央（不是边）** → 仍是 `1 edge selected`，Loading platform 那条边仍高亮。
c) Shift 点击 Step 01 的一条边 → `2 edges selected`，两条都高亮。
d) Ctrl 点击 c) 那条边 → `1 edge selected`。
e) 点击空白（不按修饰键）→ `0 edges selected`。

## 第 2 节：工具不得改写选区或选择域

**现状**：`app.js` 的 `setTool(tool)` 中：
- `if (tool === "targetWeld") setDomain("vertex");`
- `if (tool === "extrude") { ...; setDomain("face"); }`
- `if (tool === "bevel") { if (domain !== "edge") setDomain("edge"); ... }`
`setDomain` 会调用 `convertSelection`，把面选区转成边，这是实测的"选顶面点 Bevel 变成 4 条边"。

**改法**：
1. 删除上述三处 `setDomain(...)` 调用。
2. `setDomain(domain)` 里的 `allowed` 表：切域时若当前工具不适用则切回 select——**保留**，这是正确的。
   但 `allowed` 改为：`extrude: ["face"]`、`bevel: ["edge", "face", "vertex"]`、`loopCut: ["vertex","edge","face"]`，
   删除 `targetWeld`、`fill`、`gridFill` 三项（它们在第 3 节变成操作，不再是持续工具）。
3. Bevel 的输入推导（在 `document.js` 的 `beginBevel` 或 `meshInputs("bevel")` 内部，**只读**选区）：
   - domain=edge：用所选边。
   - domain=face：用所选面集合的外边界边（`faceBoundary(object, selectedFaces)` 已存在）。
   - domain=vertex：用两端点都被选中的边。
   - 推导为空：`begin` 返回失败，工具进入等待态（第 5 节状态栏文字 `Select edges or faces to bevel`）。
   推导结果只作为操作输入，**不写回** `components`。操作提交后选区保持用户原来的面/点。
4. Extrude 在非 face 域：工具可以激活，但拖动无效，状态栏显示 `Switch to Face (3) to extrude`。不自动切域。
5. `beginBevelFromSelection(index)` 删除 `if (index !== null) model.selectElement(index, false);` 之外的任何选区改写；
   `bevelWholeMesh` 不改选区，whole=true 只作为参数。

**自测 2**：Loading platform，Face 域点击顶面 → 点左栏 Bevel → 模式栏域仍是 Face，状态栏 `1 face selected`；
在视口拖动 → 顶面四周倒角出现；松开 → 仍是 Face 域、选区仍是（新拓扑下的）顶面或保持用户所选，不是边。
Esc 或 Ctrl+Z 后顶面仍被选中、域仍 Face。

## 第 3 节：网格操作改为"执行一次"，不再是持续工具

**现状**：`setTool(tool)` 若 `isMeshOperation(tool)` 走 `startMeshOperation`，其中 `viewport.setTool(type)`
把操作设成当前工具；之后每次点击都 `selectElement(..., true)` 强制追加并 `callbacks.meshSelect()` 自动重跑预览，
下一次普通点击又被当成确认。这就是 Sew/Bridge 选第二个对象就乱的原因之一。

**改法**：
1. `startMeshOperation(type, settings)` 重写为"立即执行"：
   a) 读取当前选区（跨全部对象，`componentGroups(state)`）。
   b) 调用 `operations.begin(type)` + `operations.preview(parameters)`。
   c) 成功：立刻 commit（与 `viewport.finishOperation()` 相同的提交路径），产生 1 条历史，
      `operations.recent()` 指向它，Last operation 面板显示参数（第 4 节）。
   d) 失败：`operations.cancel()`，不改选区、不改工具，状态栏中间区显示失败原因（第 5 节），
      原因文字保留到下一次选区变化或下一次执行。不调用 `notify()`。
   e) **不调用 `viewport.setTool(type)`**。执行前后 `viewport.tool` 相同。
2. 删除 `callbacks.meshSelect` 及 viewport.js 中全部 `if (isMeshOperation(this.tool)) this.callbacks.meshSelect();`。
3. 删除 `setDomain` 中与操作工具相关的分支；`setMode` 中 `isMeshOperation(viewport.tool)` 判断随之可删。
4. `targetWeld`（拖点焊到目标点）保留为 Merge 的一种交互，但不再是持续工具：在 Vertex 域，
   用 Move 工具拖动一个已选点并在另一个点上松开、同时按住 Ctrl，执行 merge method="target"。
   若实现成本超出本节，**先删除 targetWeld 入口**并在交付说明中写明，不要做半成品。
5. Sew（seams 焊接）：作为 `merge` 的 method `"seams"` 或独立 `sew` 类型，走 1. 的立即执行路径，
   输入是跨对象的边选区。跨对象合并归属按 `modeling-workflow-repair-plan.md` §3.2 执行（归入活动对象）。
6. 左栏 Bridge/Fill/Grid fill/Merge/Dissolve 按钮点击 = 调用 `startMeshOperation`；它们**不得出现激活态**
   （删除它们的 `aria-pressed`/active class 切换）。右键菜单与快捷键调用同一个函数。

**自测 3**：
a) Loading platform 与 Step 01 各删一个相对的面（Face 域选面 → Del）。
b) Edge 域：Alt 点击 A 开口一条边（选边界环）→ Shift+Alt 点击 B 开口一条边 → 状态栏 `8 edges selected`（按实际环边数）。
c) 点左栏 Bridge → 立即出现桥接；左竖条激活工具仍是 Select；历史 +1；Last operation 显示 Bridge 参数。
d) Ctrl+Z 一次 → 回到两个独立对象、两个开口、选区为 b) 的 8 条边。
e) 同 b) 选好后按 M → Merge 菜单里选 Sew/Seams → 同样一次完成，Ctrl+Z 一次回退。
f) 只选一个环时点 Bridge → 几何不变、历史不变，状态栏中间显示 `Bridge needs 2 or more boundary loops`，
   选区不变；再 Shift 加选第二个环后点 Bridge → 成功。

## 第 4 节：删除 ✓/✕ 条与 Current operation；Last operation 为唯一参数入口

1. 删除视口底部浮动操作条（含 Extrude/Bevel/Fill 的数值框、✓、✕ 按钮）的 DOM、CSS 与 `OperationEditor` 中
   `overlay` 相关渲染。`OperationEditor` 只保留 dock（左栏）渲染。
2. 左栏 "CURRENT OPERATION" 段删除。"LAST OPERATION" 段是唯一参数面板：
   - 只在 `operations.recent()` 存在且其结果仍是历史栈顶时显示。
   - 修改字段 → 从操作前快照重算，替换同一条历史（现有 revise 路径），历史条数不变。
   - 发生任何显式选择手势、换工具、执行新操作、撤销/重做后：该段隐藏。
   - Bridge 的 `cuts === 0` 时不渲染 Smooth/Profile 字段（在 `operationFields` 里按条件过滤）。
3. Extrude/Bevel/Loop Cut 拖动手势：pointerup 即提交（现有 `finishOperation`/`finishTransform`），不等待 Enter/✓。
   拖动中 Esc/右键取消。Enter 仍可在模态（Shift+E、Ctrl+B）中确认。
4. 数值精确输入：手势提交后在 Last operation 里改。F9 聚焦其第一个输入框（现有逻辑保留）。

**自测 4**：Face 域选顶面 → Shift+E → 移动鼠标 → 左键 → 历史 +1，无任何底部条出现；左栏 Last operation 显示
Distance；改 Distance 为 1 回车 → 几何高度变化、历史条数不变；点击任意面 → Last operation 段消失。

## 第 5 节：状态栏中间的手势提示（唯一操作说明位置）

在状态栏左右之间新增一个文本区 `#status-hint`，12px、次要文字色、单行、超长省略。内容由一个函数
`hintText()` 根据状态返回，每次 `update()` 刷新。优先级从上到下，取第一个匹配：

| 状态 | 文字 |
|---|---|
| 最近一次操作失败原因存在 | 该原因（例 `Bridge needs 2 or more boundary loops`） |
| 模态手势中（G/Shift+E/Ctrl+B/Ctrl+R 或拖动中） | `LMB/Enter Confirm · RMB/Esc Cancel · X Y Z Constrain · Type a value` |
| 工具=extrude 且 domain≠face | `Switch to Face (3) to extrude` |
| 工具=extrude 且无选面 | `Click a face to select · Drag a selected face to extrude` |
| 工具=extrude | `Drag selected faces to extrude · Shift+Click to add` |
| 工具=bevel 且推导输入为空 | `Select edges or faces to bevel` |
| 工具=bevel | `Drag to set width · Wheel: segments` |
| 工具=loopCut | `Hover an edge to preview · Click to cut · Wheel: cuts` |
| 工具=move/rotate/scale | `Drag the gizmo · G free move · Shift+Click to add` |
| Modeling + select | `Click: select · Shift: add · Ctrl: remove · Alt: loop · Drag: box select` |
| Object + select | `Click: select · Shift: add · Tab: Modeling` |

删除状态栏右侧 `Ready` 与 `Preview · Enter to confirm · Esc to cancel` 文字（被本区域取代）。
状态栏左侧 `2 edits · Extrude faces` 本轮保留不动。

## 第 6 节：Extrude/Bevel 工具下直接拖动已选元素生效

现状：Extrude 工具只有抓住法线手柄小方块才能拖。改为：
- Extrude 工具、Face 域：在**已选中的面**上按下并拖动（移动 >3px）= 开始挤出手势，距离 = 鼠标沿面法线屏幕投影的位移
  （复用手柄拖动的计算）。在未选中的面上单击 = 按第 1 节规则选择；在未选中面上按下拖动 = 先 replace 选中该面再挤出。
- Bevel 工具：在视口任意位置按下拖动（选区非空）= 开始倒角宽度手势（复用 `startBevelModal`/`updateBevelModal`）；
  单击（位移 ≤3px）= 按第 1 节规则选择。滚轮在拖动前后都调段数（现有 `changeBevelSegments`）。
- 手柄仍绘制，拖手柄行为不变。

**自测 6**：Extrude 工具，点顶面选中，在顶面中央向上拖 50px → 挤出，松开历史 +1。点侧面 → 只切换选区不挤出。

---

## 交付要求

1. 新增 `labs/modeling_workspace/task01_acceptance.cjs`：用 Playwright **真实鼠标/键盘**依次执行自测 1、2、3(a–f)、4、6。
   点击坐标必须由 probe 读取目标元素的世界坐标并投影到屏幕得出，不许硬编码像素。每步记录状态栏左侧文字、
   `#status-hint` 文字、历史条数、`viewport.tool`、`state.domain`，并截图到 `output/task01/NN_name.png`。
2. 运行现有全部 `*_acceptance.cjs` 与 `*_checks.mjs`。因本任务行为变更而失败的用例：改为新行为并在交付说明逐条列出
   "用例名 / 旧断言 / 新断言 / 对应本文第几节"。与本任务无关的失败：不要改，原样报告。
3. 交付说明格式：每节一行 "完成 / 部分完成（缺什么）/ 未做（原因）"；列出所有改动的文件；列出你遇到但本文没规定、
   你停下没做的问题。
4. 不许为了让测试通过而添加提示卡、弹窗、`notify()` 调用，或在 probe 里直接写 state 伪造结果。
