# R3 任务：只做故事 1（带门洞的房间），但每一步都真能用

> 交给任何实现者（GPT / Claude / 其他）。**先读** `../README.md` → `../DECISIONS.md` → `../02-modeling-language.md`
> → `../05-user-stories.md` 故事 1，再读本文件。
> 本文件没写到的行为：**不许自己发明**。数字预期（面数、坐标）已人工推算，若实现结果不同，先怀疑实现；
> 确认是本文件算错，写进 STATUS 再改测试。
>把问题写进 `../STATUS.md`「未决问题」，跳过那一处，继续做别的。

## 0. 为什么有 R3

R2（`../prototype/duct_modeling_r2.html`）外观可以参考，但三个用户故事一个都走不通，
代码是 185 KB 的压缩单文件，别的模型接不了手。R3 的目标**不是更多功能**，而是：
**故事 1 从头到尾能用真键盘鼠标走完，结果网格合法，代码任何模型都能读懂和修改。**

## 1. 范围

**要做（只有这些）**

| 能力 | 依据 |
|---|---|
| Block（含高度 0 → 单个平面） | 03 #1, D39 |
| Hollow（仅 Object 层级，仅盒体） | 03 #3 |
| Opening（门 / 窗） | 03 #13, D37 |
| 拖材质到面，世界对齐 UV | 03 材质, D63 |
| Object / Modeling 切换（`Tab`），Modeling 下只有 Face 选择（`3`） | D10, D12 |
| 选择：点选、`Shift+点击` 加减、点空白清空、`Ctrl+A`；选择进 undo 且连续合并 | D24, D64, D70 |
| 撤销 / 重做：`Ctrl+Z`，`Ctrl+Y` / `Ctrl+Shift+Z` | D22, D69 |
| LAST OPERATION 参数区（Toolbox 底部固定） | D43 |
| 相机：右键按住飞行（WASD / QE / Shift 加速 / 右键中滚轮调速）；中键拖平移；滚轮推拉；`F` 对准选区 | D13, D65 |
| 网格吸附 16 cm，按住 `Ctrl` 临时反转 | D23 |
| 顶栏 `Tris` 开关（显示三角化）；Inspector 显示面数 / 三角数 / 网格状态 | D53 |

**不做**：其余 10 个动词、Primitive、Vertex/Edge 选择、`G/R/S`、`Q/W/E/R` 变换工具、`/` 专注、X-Ray、
尺度参照、菜单、快照导入导出、资源浏览器的文件夹与搜索、灯光。
这些在界面上**保留位置、变灰**，悬停提示固定为 `Not in R3`（D41 的"变灰不隐藏"）。

## 2. 技术约束

- 目录：`labs/modeling_lab/r3/`。R2 保持原样不动。
- 纯浏览器 ES modules，**不打包、不压缩**，不许用 CDN。
- `r3/package.json` 只有两个依赖：`three`（固定一个具体版本号）和 `playwright`（devDependency）。
- `r3/serve.cjs`：零依赖 Node 静态服务器，`node serve.cjs` → `http://localhost:4390`；
  把 URL `/vendor/three.module.js` 映射到 `node_modules/three/build/three.module.js`。源码里一律 `import ... from '/vendor/three.module.js'`。
- `r3/.gitignore` 忽略 `node_modules/` 和 `test-output/`。
- 代码卫生：每个源文件 ≤ 400 行，每行 ≤ 140 字符，函数名能看出用途。模块建议：

| 文件 | 职责 |
|---|---|
| `src/mesh.js` | 多边形网格：`vertices: [x,y,z][]`，`faces: {verts:number[], material:string}[]`；坐标为世界坐标（R3 没有物体变换） |
| `src/validate.js` | D51 检查 + 本任务的额外检查（见 §6） |
| `src/triangulate.js` | 耳切法，确定性，跳过零面积耳（支持共线点） |
| `src/verb.js` | 动词生命周期（§3），所有动词**必须**走这里 |
| `src/verbs/block.js` `hollow.js` `opening.js` | 三个动词，只写几何和参数，不碰输入 / UI |
| `src/history.js` | undo / redo，选择合并规则 |
| `src/input.js` | 唯一的键盘 / 鼠标分发点 |
| `src/render.js` `src/pick.js` | Three.js 渲染；拾取返回 `{objectId, faceIndex, point}` |
| `src/ui/*.js` | toolbox、last-operation、topbar、statusbar、hierarchy、inspector、materials |

- 界面文字**全部英文**（包括提示和 toast）。视觉沿用 R2 的颜色、字号和图标风格，Toolbox 可以用 R2 那种图标网格。

## 3. 动词生命周期（`verb.js` 的契约）

每个动词导出同一个形状：

```js
export default {
  id: 'block', name: 'Block', level: 'object',
  params: [{ key: 'width', label: 'Width', unit: 'm', min: 0.16, step: 0.16 }, ...],
  unavailable(ctx) { return '' /* or an English reason */ },
  begin(ctx) {},            // 进入交互阶段
  pointer(ctx, ev) {},      // 鼠标移动 / 按下 / 松开 → 更新 params
  build(ctx, params) {},    // 纯函数：由 before 快照 + params 算出新网格；预览与提交都用它
};
```

`verb.js` 统一负责（动词文件里**不许**重复实现）：
- 触发时保存 before 快照；每次参数变化调用 `build` 重算预览。
- 数值输入：直接敲 `0-9 . -`，`Backspace` 删除，`Tab` 切到下一个参数（D62）。
- 提交：左键或 `Enter` → `validate`（§6）通过才入历史，**一次提交 = 一步 undo**；参数未改变几何则不入历史。
  校验失败 → 不提交，状态栏显示原因，保持预览，让用户继续调整。
- 取消：`Esc` → 恢复 before 快照。右键**不取消**，照常飞行（D65）。
- 动词进行中：除副词、右键飞行外，所有快捷键失效（D62）。
- 提交后 LAST OPERATION 显示参数；在那里改值 = 用同一个 before 重跑 `build`，**替换**同一步历史。
  执行任何其他操作（包括选择）后，LAST OPERATION 固定为只读，直到下一次提交。

## 4. 三个动词的精确规格

以下都以 World 坐标、Z 向上、地面 z = 0 为准。

### 4.1 Block（`B` 或 Toolbox）

1. 光标在地面 z = 0 上的吸附点显示十字。状态栏：`Block · click and drag the base`
2. 左键按下拖动 → 底面矩形实时预览，边上标注尺寸。状态栏：`Block · 4.00 × 6.40 m  [Tab] next field  [type] value`
3. 松开 → 进入高度阶段，鼠标上下移动调高度（按吸附取整）。状态栏：`Block · height 3.20 m  [LMB] confirm  [Esc] cancel`
4. 左键 / `Enter` 提交。参数：Width（X）、Depth（Y）、Height（Z）。
- 数值输入写入**当前字段**：底面阶段当前字段是 Width，高度阶段是 Height；`Tab` 按 Width → Depth → Height → Width 循环。
  切到一个字段后的第一个按键替换原值。**敲过数字的字段不再跟随鼠标**（R2 的 bug）。
- 底面起点是按下左键时的吸附点，Width / Depth 从起点朝鼠标方向延伸。
- 高度 0 → 生成单个朝上的面（D39）；否则生成 6 个四边形，法线朝外。
- 最小宽 / 深：吸附开时 0.16，关时 0.01。新物体自动成为唯一选中项。
- 物体命名 `Block_01`、`Block_02` …，显示在 Hierarchy。

### 4.2 Hollow（Toolbox，Object 层级）

- 可用条件：选中至少一个物体，且每个物体都是 6 个面的轴对齐盒子。否则灰掉，原因：`Hollow: select one or more boxes`
- 触发即预览，默认 Thickness 0.16。鼠标横向移动调厚度，也可敲数字。
- 结果：保留外表面 6 面；新增内表面 6 面（各轴向内缩 Thickness，**法线朝内**）。共 12 面，两个互不相连的封闭壳。
- 厚度上限：`min(宽, 深, 高) / 2 - 0.01`，超出时夹紧，状态栏提示 `clamped`。
- 外观从外面看不出变化，所以**预览和 LAST OPERATION 期间**，用半透明虚线画出内表面边线。
  状态栏：`Hollow · thickness 0.16 m  [LMB] confirm  [Esc] cancel`
- 多个盒子一起选 → 每个各自掏空，作为一次提交（D11）。

### 4.3 Opening（Toolbox，Object 层级）

**合格墙面**：面 F 竖直（法线 |z| < 1e-4）；同一物体里存在面 G，法线与 F 相反，二者平行，
G 在 F 背后的距离 d > 0，且两者沿法线方向的投影有重叠区域 R（R 就是墙能开洞的范围）。

1. 悬停：合格面高亮；不合格面显示红色轮廓，状态栏给原因：`Opening: needs a vertical wall with a back face`
2. 在 F 上左键拖矩形，吸附到 F 平面内的网格。坐标：u 轴 = world Z × F 法线（从墙外看是向右），v = world Z。
   矩形夹紧在 R 内，所以从地面附近开始拖，底边会落在 R 的底边上（Sill = 0）。
3. 松开 → 预览洞口。参数：Width、Height、Sill、Offset（Sill 从 R 的 v 最小端量起，Offset 从 R 的 u 最小端量起）。
   Sill = 0 就是**门**，状态栏显示 `Opening · door 1.12 × 2.24 m`；否则显示 `window`。
4. 左键 / `Enter` 提交。宽或高小于 0.16 时拒绝提交：`Opening: minimum 0.16 m`

**拓扑规则（必须严格按此执行，便于测试）**
- F 和 G 各自按洞口边界切成 3 × 3 网格，去掉中间格；**高或宽为 0 的行 / 列直接跳过**（不产生零面积面）。
- 洞口四周生成贯穿墙厚的隧道面（上、下、左、右），跳过零面积的那一面；法线朝向洞口内部。
- 提交前做一次 **T 接缝消除**：任何顶点严格落在同一物体某条边的内部（不是端点），就把它插入与该边相邻的所有面。
  两个方向都要处理：新顶点落在旧边上（如屋顶、侧墙、室内地面）；旧顶点落在新边上（如第二个洞开在已被插过点的墙上）。
  所以 F / G 可能不是 4 个顶点的矩形，而是带共线点的多边形；3 × 3 切分必须保留这些点。
- 洞口只切这一个物体，不穿透其他物体。

## 5. 材质（D63）

- 底部 Asset Browser 区域只放一个 `Materials` 分组，4 个色块可拖动：
  `Blockout Grey`、`Concrete`、`Floor Tile`、`Trim Orange`。每个都是程序生成的 1 m 棋盘格 + 底色。
- 拖到视口上时，悬停面高亮；松开：悬停面属于当前选区 → 贴整个选区；否则只贴悬停面。一次拖放 = 一步 undo。
- 世界对齐 UV：按面法线最大分量选投影平面（XY / XZ / YZ），UV = 世界坐标 / 1 m。面移动后纹理不拉伸。
- 新建物体默认 `Blockout Grey`。Inspector 显示当前选中面（或物体）的材质名。

## 6. 校验（`validate.js`）

每次提交前对受影响的物体运行，失败则不提交：
1. D51：无零长边、无零面积面（面积 < 1e-8）、无重复顶点（距离 < 1e-5）、无被 3 个以上面共用的边。
2. 每个面是平面（各点到平面距离 < 1e-5）。
3. 无 T 型接缝：没有顶点严格落在同一物体某条边的内部。
4. Hollow / Opening 的结果必须**封闭**：每条边正好被 2 个面共用。
5. 三角化结果的三角形面积之和等于多边形面积（误差 < 1e-6）。

Inspector 的 `Mesh` 区显示：`Faces`、`Triangles`、`Status: Valid / Invalid (reason)`。

## 7. 验收

**7.1 几何单元检查**（`node tests/geometry.mjs`，不需要浏览器）

| 检查 | 预期 |
|---|---|
| Block 4.00 × 6.40 × 3.20，底面起点 (0, 0, 0) | 6 面，封闭，校验通过（以下各项都基于这个盒子） |
| Block 高度 0 | 1 面 |
| Hollow 厚 0.16 | 12 面，封闭；内壳 x∈[0.16, 3.84]，y∈[0.16, 6.24]，z∈[0.16, 3.04] |
| Hollow 厚 5 | 夹紧到 1.59 |
| 门：Hollow 0.16 后，开在外墙 y = 0（法线 −Y），Width 1.12、Height 2.24、Sill 0、Offset 1.28 | **27 面**，封闭，校验通过，无 T 型接缝；洞口 x∈[1.44, 2.56]，z∈[0.16, 2.40] |
| 窗：同一面墙，Width 1.12、Height 1.12、Sill 0.96、Offset 1.28 | **30 面**，封闭，校验通过 |
| 门（同上）+ 窗开在外墙 x = 4（法线 +X） | 封闭，校验通过，无 T 型接缝 |
| 三角化相同输入跑两次 | 结果逐字节相同 |

**7.2 故事 1 端到端**（`node tests/story1.cjs`，Playwright，**只用真实鼠标和键盘事件**，不许直接调用内部函数改状态）

0. 默认相机从 −Y、+X 一侧斜上方看向 (2, 3.2, 1.2)，保证 y = 0 那面墙朝向相机。
1. 按 `B`，在视口中按下左键拖出底面并松开，敲 `3.2` `Tab` `4` `Tab` `6.4` `Enter` → Hierarchy 出现 `Block_01`，尺寸 4.00 × 6.40 × 3.20
   （松开后处于高度阶段，当前字段是 Height：`3.2` → Height，`Tab` → Width `4`，`Tab` → Depth `6.4`）
2. 点 Toolbox 的 `Hollow`，按 `Enter` → Inspector 显示 `Faces 12`
3. 点 `Opening`，在朝向相机的墙上贴地拖一个矩形，在 LAST OPERATION 把 Width 改成 1.12、Height 改成 2.24
   → 状态栏曾显示 `door`，Inspector 显示 `Status: Valid`
4. 从 Materials 拖 `Concrete` 到这面外墙 → 只有那个面变色
5. `Ctrl+Z` 三次 → 只剩实心盒 Block_01（Faces 6）；再一次 → 场景为空；`Ctrl+Y` 四次 → 回到带门、带材质的状态
   （共 4 步历史：Block、Hollow、Opening（LAST OPERATION 的修改替换同一步）、材质。Block 自动选中不单独成步）
6. 全程页面未捕获异常 = 0，网络请求只有 localhost

每一步截图存到 `test-output/`（该目录不入库）。

**7.3 人工检查清单**：写进 `r3/README.md`，由用户亲手走一遍故事 1。实现者**不许**把自动测试通过写成"用户验收通过"。

## 8. 交付

- `r3/` 全部源码、`README.md`（怎么运行、怎么测试、已知限制）。
- 更新 `../STATUS.md`：「已完成」加一条，「交接记录」加一行，遇到的未决问题写进「未决问题」。
- **不许**修改 `../DECISIONS.md` 和 01–05；**不许**碰 `labs/modeling_lab/` 以外的任何文件。
