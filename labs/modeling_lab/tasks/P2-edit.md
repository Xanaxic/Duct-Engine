# P2 任务：层级隔离 + 能改（Modeling 层级的点线面）

> 实现者先读：`../README.md` → `../DECISIONS.md`（重点 **D11、D12、D15、D24、D31、D55、D62、D64、D67、D83–D86**）→ `../02-modeling-language.md` → 本文件。
> 只改 `labs/modeling_lab/r3/` 和 `../STATUS.md`，不许 git commit。外观规则（`reference/`）继续有效。每一条按字面执行。
> **§1 是结构改造，必须先做完并让已有 7 条测试全部通过，再做 §2 以后。**

## 0. 为什么有 P2

用户发现 Object 下能点中面。根因：层级是一个全局变量，12 个文件各自判断 `app.level`；面选区放在场景数据里、跟着撤销走，
却不知道自己属于哪个层级。P2 要在 Modeling 里加点和边，不先改结构只会串得更多。

## 1. 结构改造（D83–D86）

### 1.1 输入路由（D83）

新文件 `src/input-router.js`，是视口和全局键盘事件的**唯一入口**。三个处理者，每个是一个模块：

| 处理者 | 文件 | 负责 |
|---|---|---|
| global | `src/handlers/global.js` | 右键飞行、中键绕转 / `Shift`+中键平移、滚轮推拉（D82）；`/` `F`；`Ctrl+Z` `Ctrl+Y` `Ctrl+Shift+Z`；`Tab`；材质拖放 |
| object | `src/handlers/object.js` | 物体拾取与选择、框选、变换手柄、`Q/W/E/R`、`Delete`/`X`、`Ctrl+D`、`Ctrl+A`、`B` `H` `O`、Hierarchy 点选 |
| modeling | `src/handlers/modeling.js` | §2–§5 的全部内容 |

- 每个处理者导出 `{ pointerDown, pointerMove, pointerUp, keyDown, hover, render }`，处理了返回 `true`，否则 `false`。
- 路由顺序：动词进行中 → 只给 `verb.js`（D62，沿用现状）；否则 → 先 global，global 返回 `false` 再给**当前层级**的处理者。
- **禁止**：除 `input-router.js` 外，任何文件出现 `app.level ===`、`app.level !==`、`level === 'object'` 这类判断。
  渲染需要知道层级时，由路由器把当前处理者的 `render(ctx)` 交给 `render.js`，`render.js` 自己不判断。
- 现有 `input.js`、`arrange-input.js`、`inspector-input.js` 里的逻辑按上表搬进三个处理者；搬完后这三个文件只保留路由器调用不到的部分（如 Inspector 字段拖动），不再监听视口。
- `tests/isolation.cjs` 第 1 条会 `grep` 源码检查"禁止"一条。

### 1.2 选区分开存（D84）

场景数据改为：

```js
scene = {
  objects: [...],
  objectSelection: { ids: [], primaryId: null },
  componentSelection: { mode: 'face', byObject: { [objectId]: { vertices: [], edges: [], faces: [] } }, activeObjectId: null },
  nextBlockId,
}
```

- 删除 `selectedObjectIds`、`primaryId`、`selectedFaces` 三个旧字段，所有使用处改到新字段（读状态接口 `__r3Read()` 同步改，旧名不再保留）。
- 边用 `"a:b"` 字符串表示，a < b，a、b 是该物体局部顶点下标。
- `Tab` 进 Modeling：参与编辑的物体 = 当前 `objectSelection.ids` 里的网格物体（D12）；`componentSelection` 里不属于这些物体的条目**保留但不显示**。
- `Tab` 回 Object：`componentSelection` **原样保留**，不清空。再 `Tab` 进来，选区还在。
- 物体被删除时，`componentSelection.byObject` 里对应条目一并删除。

### 1.3 撤销带层级（D85）

- `history.push(before, after, kind, name)` 增加 `level`（`'object'` / `'modeling'`）。**选择步和编辑步都要带。**
- 撤销 / 重做时，若该步的 `level` ≠ 当前层级，先切换层级再恢复场景；状态栏：`Undo: Extrude (Modeling)` / `Redo: Move (Object)`。同层级时不带括号。
- `Tab` 切换层级本身**不是**历史步。

### 1.4 只读当前层级（D86）

- Object 层级：视口只高亮物体（D17 的亮橙 / 暗橙描边）；Inspector 显示物体信息；材质拖放只贴悬停面。
- Modeling 层级：视口高亮当前模式的组件（§3）；Inspector 显示 `Selection: 3 faces · 2 meshes` 这类统计 + 选中面的材质；材质拖放按 D63。

## 2. 进出 Modeling

- `Tab`：Object → Modeling 要求 `objectSelection.ids` 里至少有一个网格物体，否则状态栏 `Modeling · select a mesh first`，不切换。
- 模式栏 `OBJECT | MODELING` 按钮与 `Tab` 等价（R2 已有按钮，启用）。
- Modeling 中，非参与物体：按 Ghost 规则画（不透明度 0.25、去饱和、不可拾取），**与 `/` 专注互相独立**（D15）：专注时非专注物体按专注效果处理，优先级高于这条。
- 状态栏空闲提示（Modeling）：`Modeling · 1 vertex · 2 edge · 3 face · Alt+click loop · L linked · G R S · Tab object`

## 3. 点线面选择（D31）

| 输入 | 行为 |
|---|---|
| `1` / `2` / `3` | 切到点 / 边 / 面模式；模式栏 Vertex / Edge / Face 按钮等价 |
| 悬停 | 预高亮鼠标下会被选中的那个组件：点 = 8 px 黄点，边 = 3 px 黄线，面 = 黄色 25% 填充 |
| 左键点 | 只选中它（跨物体也清空其他物体的选区） |
| `Shift` + 左键 | 切换它；它成为 `activeObjectId` 所在物体里的活动元素（D17） |
| 左键空白处拖 ≥ 4 px | 框选：点 = 投影在框内且**未被遮挡**的点；边 = 两端都满足；面 = 所有顶点都满足。`Shift` = 加入。遮挡判断：从相机到该点的射线先击中别的面则算被遮挡（误差 1e-4） |
| `Alt` + 左键（边 / 面模式） | 循环选：边 = 沿四边形网格对边方向延伸，直到遇到非四边形或边界或回到起点；面 = 沿点击边两侧方向延伸的面环 |
| `Ctrl` + `Alt` + 左键（边模式） | 环选：与点击边**平行**的一圈边（循环选的对偶） |
| `L` | 选中鼠标下组件所在的连通块；`Ctrl+L` 从当前选区扩展到连通块 |
| `Ctrl` + 小键盘 `+` / `-` | 扩大 / 缩小一圈 |
| `Ctrl+A` / `Ctrl+I` | 全选 / 反选（只在参与物体内） |

**拾取半径**：点 12 px，边 10 px（到屏幕线段距离）；两者都在半径内时取更近的。面 = 射线击中的面。
**模式切换时转换选区**（不清空）：面 → 边 = 面的所有边；面 → 点 = 面的所有点；边 → 点 = 端点；点 → 边 = 两端都选中的边；点 / 边 → 面 = 所有顶点都选中的面。
**选中的外观**：点 = 6 px 橙点，边 = 2 px 橙线，面 = 橙色 30% 填充 + 橙色边；活动元素用亮一级的 `#ffb060`。
一次选择改变 = 一个历史步 `Select`，`level: 'modeling'`；连续合并规则沿用 D64。

## 4. 组件变换（D67）

- **模态**：`G` / `R` / `S` 立即开始移动 / 旋转 / 缩放当前选区，跟随鼠标（屏幕位移换算：移动按选区中心处的屏幕平面；
  旋转按鼠标绕选区中心的屏幕角度；缩放按鼠标到中心距离与起始距离之比）。
  中途 `X` / `Y` / `Z` 锁世界轴，再按一次同键锁**主物体局部轴**，第三次解除；`Shift+X/Y/Z` 排除该轴。敲数字给精确值（`Backspace` 删除）。
  左键 / `Enter` 确认，`Esc` 取消，右键飞行不取消（D65）。吸附：移动按网格，旋转 15°，缩放 0.1，按住 `Ctrl` 反转吸附。
- **手柄**：`W` / `E` / `R` 在 Modeling 下显示同样的手柄（P1 的 `gizmo.js`），作用于组件选区，枢轴 = 选区中心。
- 多个物体的组件一起变换：在世界空间计算位移，再换算回各自局部坐标。
- 提交时执行 D55：合并距离 < 1e-5 的重合点、删除零面积面；然后 `validate.js`；校验不过则不提交，状态栏给原因，保持预览。
- 一次 = 一个历史步，名字 `Move` / `Rotate` / `Scale`，`level: 'modeling'`。

## 5. 删除与消融

- `X` / `Delete`：弹出 R2 样式的小菜单（`.popover`），选项随模式：点模式 `Vertices` `Dissolve Vertices`；边模式 `Edges` `Dissolve Edges`；面模式 `Faces` `Dissolve Faces`。
  菜单里按 `Esc` 或点外面 = 取消。
- 删除点 = 删除点及所有用到它的面；删除边 = 删除用到这条边的面；删除面 = 只删面。之后删除不再被任何面使用的点。
- 消融点 = 合并相邻面（点连接的面合成一个多边形，点被移除），只在该点被恰好 2 条边、或所有相邻面共面时允许，否则跳过该点并在状态栏计数 `2 vertices skipped`。
  消融边 = 合并边两侧的面（必须共面，否则跳过）；消融面 = 把选中的相连面合成一个面（必须共面）。
- 结果执行 D51 校验；网格变成**非封闭**是允许的（删面就是开口）。
- 一次 = 一个历史步 `Delete` / `Dissolve`，`level: 'modeling'`。

## 6. 测试

新增 `tests/isolation.cjs`（1920×1040，Block 2 × 2 × 2 起步）：
1. `grep` 源码：除 `src/input-router.js` 外没有 `app.level ===` / `app.level !==` / `level === 'object'` / `level === 'modeling'`。
2. Object 下点盒子的一个面 → `componentSelection` 不变；按 `1` / `2` / `3` → 模式不变、状态栏不提示切换。
3. `Tab` 进 Modeling，选 2 个面，`Tab` 回 Object → Object 视口没有面高亮（`overlay` / 读状态中无组件高亮项）；再 `Tab` 进 → 仍是这 2 个面。
4. Modeling 下点另一个物体所在位置 → `objectSelection` 不变。
5. Modeling 下 `G` 移动一个面并确认，`Tab` 回 Object，`Ctrl+Z` → 自动回到 Modeling，状态栏 `Undo: Move (Modeling)`。
6. Object 下从 Materials 拖 Concrete 到一个面 → 只有该面变色，即使 `componentSelection` 里存着别的面。

新增 `tests/components.cjs`（1920×1040，Block 4 × 4 × 4，`Tab`）：
1. `3` 点顶面 → 1 面；`Shift` 点侧面 → 2 面；`2` → 边选区 = 两个面的边的并集（7 条）；`1` → 点选区 6 个。
2. 边模式框选整个盒子（不开 X-Ray）→ 只选中朝向相机、未被遮挡的边（数量 = 按相机方向算出的可见边数，测试里用几何计算预期值）。
3. 在一个 3 次环切过的盒子上（测试里用 `geometry` 模块预先建好网格，经真实输入 `Tab` 进入）`Alt` 点一条侧边 → 选中一圈 4 条边；`Ctrl+Alt` 点同一条边 → 选中与它平行的一圈边。
4. `L` 在 Hollow 过的盒子外壳上 → 只选外壳 6 面，不含内壳。
5. 选顶面，`G` `Z` 敲 `0.32` `Enter` → 顶面 4 点 z 各 +0.32，历史 +1。
6. 选顶面的一条边，`G` 把它移到对边位置（敲数字）→ 提交后重合点被合并，面数减少，`validate` 通过。
7. 选顶面，`X` → 菜单 → `Faces` → 面数 5，网格非封闭，校验通过。`Ctrl+Z` → 6 面。
8. 选顶面一条边，`X` → `Dissolve Edges` → 边两侧面不共面 → 跳过，状态栏 `1 edges skipped`，历史不变。

原有 7 条测试继续通过；因字段改名或层级规则修改的旧断言，在 `r3/ISSUES.md` 逐条写明改了哪条、依据哪一节。

## 7. 交付

- 9 条测试通过，贴原始输出。
- `r3/README.md` 加「P2 人工检查清单」（≤ 10 步）。
- STATUS.md「交接记录」加一行 P2。
