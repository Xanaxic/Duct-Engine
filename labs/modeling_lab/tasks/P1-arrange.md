# P1 任务：能摆（物体级基础操作）

> 实现者先读：`../README.md` → `../DECISIONS.md`（重点 D11、D13–D17、D23、D64–D67、D77–D81）→ `../STATUS.md` 第 15 条 → 本文件。
> 只改 `labs/modeling_lab/r3/` 和 `../STATUS.md`，不许 git commit。外观规则（`reference/`）继续有效。每一条按字面执行。

## 0. 目标

做完这一轮，用户能像在编辑器里一样**摆放物体**：选中（含多选、框选）、移动 / 旋转 / 缩放、删除、专注。
本轮只在 **Object 层级**。Modeling 层级（`Tab`、点线面）是 P2，本轮不做、不改。

## 1. 数据层：物体变换

现状：顶点直接存世界坐标，物体没有变换。本轮改成：

```js
object = { id, name, mesh /* 顶点为局部坐标 */, transform: { position:[x,y,z], rotation:[rx,ry,rz] /* 度，XYZ 顺序 */, scale:[sx,sy,sz] } }
```

- 新文件 `src/transform.js`：`matrixOf(transform)`（返回 4×4，列主序，与 three.js 一致）、`toWorld(object, p)`、`toLocal(object, p)`、`worldMesh(object)`。
- **规则**：几何动词（Block / Hollow / Opening）和 `validate.js` 一律在**局部坐标**里运算；渲染、拾取、吸附、叠加层一律用世界坐标（`worldMesh`）。
- **Block 创建**：`position` = 底面中心 (cx, cy, 0)，`rotation` = 0，`scale` = 1；`mesh` 顶点 = 世界顶点 − position。
- **Hollow 可用条件**：局部网格是 6 面轴对齐盒子即可（不看 rotation / scale）。结果仍按局部坐标算，墙厚按局部尺寸算。
- **Opening**：候选面和洞口都在局部坐标里算；拖拽时把世界射线转到局部再求交。
- 世界对齐 UV 按**世界坐标**计算（物体移动后纹理跟世界走，不跟物体走）。
- 已有测试里的世界坐标断言：把物体的 `worldMesh` 结果与原预期比较，预期数字不许改。

## 2. 选择

| 输入 | 行为 |
|---|---|
| 左键点物体 | 只选中它 |
| `Shift` + 左键点物体 | 已选中则移出，未选中则加入；**最后点的成为主对象**（D17） |
| 左键点空白 | 清空（选区本来就空时不产生历史，D81） |
| 左键在空白处按下拖动 ≥ 4 px | 框选：画 R2 样式的框（`#marquee`，R2 CSS 已有）；松开时选中**世界包围盒 8 个角投影后有任意一点在框内**的物体。`Shift` + 框选 = 加入 |
| `Ctrl+A` | 全选可见物体 |
| Hierarchy 点行 / `Shift` + 点行 | 与视口相同规则 |

- 主对象在视口中用亮橙 `#f58020` 描边，其他选中物体用暗橙 `#b8661f` 描边；Hierarchy 中主对象行加 class `primary`。
- 选择的一次改变 = 一个历史步 `Select`（连续选择合并规则沿用 D64）。

## 3. 变换工具（D66）

左侧竖条 Select / Move / Rotate / Scale 按钮和快捷键 `Q` / `W` / `E` / `R` 启用（去掉它们的 `Not in R3`）。当前工具按钮加 `.active`。

**手柄**：画在选区包围盒中心，三维物体，`depthTest false`，屏幕尺寸恒定（包围盒中心到相机距离 × 0.12）。
X 红 `#e0524c`、Y 绿 `#6cbf3c`、Z 蓝 `#4f8fe8`；悬停的轴变黄 `#f2c94c`。

| 工具 | 手柄 | 拖动 |
|---|---|---|
| Move | 三根轴箭头 + 三个平面小方块（XY、XZ、YZ，边长 = 箭头长的 0.25） | 箭头：沿该轴；方块：在该平面内 |
| Rotate | 三个圆环（绕 X / Y / Z） | 绕该轴，角度 = 鼠标绕手柄中心在屏幕上转过的角度 |
| Scale | 三根轴 + 方头，中心一个立方体 | 轴：单轴缩放；中心：等比缩放 |

- **吸附**：Move 按网格尺寸取整；Rotate 按 15° 取整；Scale 按 0.1 取整。按住 `Ctrl` 不吸附（D23）。
- **精细**：按住 `Shift` 灵敏度 × 0.1（D23）。
- **多物体**：以选区包围盒中心为枢轴，每个物体的位置和自身变换一起变。
- **World / Local**（模式栏已有按钮，启用）：Local 时手柄轴向 = **主对象**的旋转；多物体仍绕共同中心。
- **生命周期**：按下手柄开始，松开提交，**一次拖动 = 一个历史步**（名字 `Move` / `Rotate` / `Scale`）；拖动中按 `Esc` 恢复拖动前状态，不入历史。
  左键点手柄以外的地方照常做选择。右键飞行在拖动中照常可用（D65）。
- 状态栏在拖动中显示：`Move X 1.28 m` / `Rotate Z 45°` / `Scale 1.50`。

## 4. Inspector 变换可编辑

Inspector 的 Position / Rotation / Scale 字段启用（R2 的 `.axis-field` 结构）。

- 单个选中：显示该物体的值。多个选中：显示主对象的值，修改只改主对象。
- 输入合法数字时立即生效；`Enter` 或失焦 = 提交一个历史步（`Transform`）；`Esc` = 恢复进入字段前的值。
- 字段左侧的 X / Y / Z 字母按住左右拖动 = 连续调值（Position 0.01 m/px，Rotation 0.5°/px，Scale 0.01/px），松开提交一步。
- Scale 的任一分量不许 ≤ 0：输入 ≤ 0 时夹紧到 0.01。

## 5. 删除、复制、专注、对准

| 键 | 行为 |
|---|---|
| `Delete` / `X` | 删除选中物体，一个历史步 `Delete`；选区为空时不做事，状态栏 `Delete · nothing selected` |
| `Ctrl+D` | 复制选中物体，副本位置 +X 偏移一个网格尺寸，命名 `Block_02` 这样顺延；选区变为副本；一个历史步 `Duplicate` |
| `/` | 专注（D14、D16）：选区为空时不做事并提示 `Focus · nothing selected`；否则只保留选中物体，其余按顶栏 Focus 菜单的 Hide / Ghost 处理；再按一次退出。Ghost 物体：不透明度 0.25、去饱和、不可拾取、不参与吸附 |
| `F` | 对准选区（D77，已实现，保持） |

- 专注中：`Delete` 删除的物体从专注集合里移除；专注集合变空时自动退出专注。
- 专注不产生历史步。模式栏的 Focus 按钮与 `/` 等价，按下状态加 `.active`。

## 6. 快捷键总表（本轮全部接通）

`Q` `W` `E` `R`、`B` `H` `O`、`F` `/`、`Delete` `X`、`Ctrl+D`、`Ctrl+A`、`Ctrl+Z` `Ctrl+Y` `Ctrl+Shift+Z`、`Esc`。
- **动词进行中**（Block / Hollow / Opening 调整中）：以上全部无效，只有副词、`Enter`、`Esc`、右键飞行有效（D62）。
- **文本框聚焦时**：以上全部无效（Inspector 输入框、Hierarchy 过滤框）。
- 状态栏空闲提示改为：`Ready · Q select · W move · E rotate · R scale · B H O verbs · / focus · F frame`
- 每个按钮的 tooltip 写 `<名字> (<键>)`。R3 未实现的控件仍是 `Not in R3`。

## 7. 测试（只用真实鼠标键盘；`page.evaluate` 只读）

新增 `tests/arrange.cjs`（1920×1040）。先用 `B` 建两个盒子：A = 2 × 2 × 2 在 (0, 0)，B = 2 × 2 × 2 在 (4, 0)。
1. 点 A，`Shift` 点 B → 选区 [A, B]，主对象 B；再 `Shift` 点 A → 选区 [B]，主对象 B。
2. 空白处框住两个盒子 → 选区 [A, B]。点空白 → 选区空；再点空白 → 历史步数不变。
3. `W`，拖 Move 的 X 箭头，使包围盒中心的世界 X 增加 2.08 m 对应的屏幕距离（用相机矩阵投影计算）→ 两个物体 position.x 各 +2.08（吸附到 0.16 的整数倍）；历史 +1，名字 `Move`。
4. 拖动中按 `Esc` → 位置恢复，历史不变。
5. `E`，拖 Z 圆环转 50° → rotation.z = 45（15° 吸附）；按住 `Ctrl` 再拖一次 → 不是 15 的整数倍。
6. `R`，拖中心立方体 → 两个物体 scale 相等且 ≠ 1。
7. Inspector 把 Position X 改成 `3.2` 回车 → 主对象 position.x = 3.2，历史名字 `Transform`。
8. `Ctrl+D` → 物体数 +2，新名字顺延，选区是两个副本。`Delete` → 物体数恢复。
9. 选 A 按 `/` → 只有 A 可拾取（点 B 原位置选不中）；顶栏切 Ghost → B 仍可见但点不中；再按 `/` → 恢复。
10. 选区为空按 `/` → 相机、可见性都不变，状态栏包含 `nothing selected`。
11. 把 A 旋转 90° 后执行 Hollow → 成功，12 面；把 B 移动后执行 Opening → 洞口在 B 的墙上（洞口 4 角的世界坐标在该墙平面上，距离 < 1e-6）。
12. Hollow 调整中按 `W` → 工具不变、不移动任何东西（D62）。

原有测试继续通过；与本文件冲突而修改的旧断言，在 `r3/ISSUES.md` 逐条写明改了哪条、依据哪一节。

## 8. 交付

- 所有测试通过，贴原始输出。
- 在 `r3/README.md` 加「P1 人工检查清单」（≤ 10 步）。
- STATUS.md「交接记录」加一行 P1。
