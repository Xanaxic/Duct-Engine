# 建模原型交互规范（产品侧唯一依据）

范围：`labs/modeling_workspace`。本文由产品侧给出，实现者按此执行；与
`modeling-workflow-repair-plan.md` 冲突时以本文为准，与 `geometry-modeling-prd.md` 冲突时停下报告。
UI 文案全英文。本文不规定代码结构，只规定用户看到什么、按什么、得到什么。

## 0. 五条铁律（任何改动都不得违反）

1. **选区归用户。** 只有显式选择手势（点击、框选、Loop/Ring、全选、反选、域切换）能改变选区。
   工具、操作、切换活动对象、打开菜单、提交/取消，一律不得替换、转换或清空选区。
2. **位置不随状态变化，只有可用性变化。** 按钮、菜单项、面板段落的顺序与位置固定；
   当前不适用时置灰并在 tooltip 说明原因，不隐藏、不重排。
3. **工具 ≠ 操作。** 工具是持续态，改变鼠标点击/拖动的含义；操作是对当前选区执行一次即结束。
4. **一次手势 = 一次提交 = 一条历史。** 不需要额外 ✓ 确认；参数事后在 Last Operation 里改。
5. **同一信息只出现一处。** 见 §2 各区域的唯一职责。

## 1. 工具与操作的清单

**工具（Tool，出现在左竖条，保持激活直到换工具）**

| 组 | 工具 | 键 | 模式 |
|---|---|---|---|
| 变换 | Select / Move / Rotate / Scale | Q / W / E / R | 两种模式 |
| 创建 | Block（在地面或面上拖出盒体，Hammer 2 Block tool） | Shift+A | 两种模式 |
| 建模 | Extrude / Bevel / Loop Cut | 竖条点击；模态版见 §4 | 仅 Modeling |
| 贴图 | Surface（面投影 UV，后续 Hotspot） | T | 仅 Modeling，本轮可先占位置灰 |

**操作（Operation，不进竖条，执行一次即结束，结束后工具保持原样）**

| 组 | 操作 | 适用域 | 键 |
|---|---|---|---|
| Connect | Bridge、Fill、Grid Fill、Sew | 边 | Alt+J 打开 Connect 菜单 |
| Merge | Merge at Center / at Last / by Distance | 点、边、面 | M 菜单 |
| Remove | Delete、Dissolve | 全部 | Del / X 菜单；Ctrl+X |
| Topology | Separate、Flip Normals、Duplicate | 面（Duplicate 全部） | P / – / Shift+D |

要点：Sew 是操作，不是工具；它读取当前选区（可跨对象），不要求先激活任何工具。

## 2. 布局与区域唯一职责

```
┌ Title bar 32px ─ Logo · Save Undo Redo · ─── Workshop ● ─── · ? ┐
├ Mode bar 36px ─ [Object|Modeling] [Vertex 1|Edge 2|Face 3|Mesh 4] Pivot▾ Orient▾ Snap 0.25m ─── Focus  X-Ray  Frame ┤
│Rail│ Tool panel 240px  │  Viewport                              │ Hierarchy  │
│40px│ ─ Tool settings   │  (top-left: Select▾ Mesh▾ │ view toggles)│ Inspector  │
│    │ ─ Operations list │                                        │            │
│    │ ─ Last operation  │                                        │            │
├ Status bar 24px ─ 6 faces · Loading platform │ LMB Select · Shift+LMB Add … │ Snap · Meters ┤
```

| 区域 | 唯一职责 | 删除 |
|---|---|---|
| Title bar | 文件名+未保存点（全界面唯一）、保存/撤销/重做、帮助 | "Scene workspace"、"INTERACTION STUDY"、键盘图标、Scene 标签行、面包屑、History 按钮 |
| Mode bar | 模式、选择域（图标+文字，永远 4 个）、枢轴、坐标系、吸附、Focus/X-Ray/Frame | 旧的 3 个无文字域图标 |
| Rail | 只放 §1 的工具，按组分隔，激活态唯一 | 与 Toolbox 重复的建模图标 |
| Tool panel | 自上而下：活动工具设置（无设置则不显示此段）→ Operations 列表 → Last operation | Create/Edit/Surface 标签、64px 方块网格、Current operation 段 |
| Viewport header | `Select▾`（全部选择命令）、`Mesh▾`（全部操作）、投影/着色/线框开关 | 视口左上角对象名标签 |
| Inspector | 对象属性；Modeling 下加 Selection 段：计数单行 `16 v · 28 e · 14 f`、所选面材质 | Mesh 大统计卡片 |
| Status bar | 左：选区内容；中：当前手势按键提示；右：吸附、单位 | "No edits yet"/"2 edits" 之类的历史播报、"Ready" |

**Operations 列表**：28px 行，左名称右快捷键，按 §1 组分节，所有操作常驻、顺序固定。
不适用时置灰，tooltip 给原因（例："Needs 2 or more boundary edge loops"）。点击 = 执行一次。

**材质**：删除 Surface 标签。材质只在 Inspector 的 Selection/Material 段改；
"Display material" 视口色与对象材质合并为同一个材质列表，不保留两套概念。

**Create**：删除 Object 与 Modeling 两处 Create 标签。创建走 Block 工具（拖出尺寸，面板里可改
类型 Box/Plane/Cylinder 与数值）以及标题栏 Create 菜单。

## 3. 选择规则

- LMB 点击：替换选区。Shift+LMB：切换加/减。Ctrl+LMB：减。**以上跨对象一致**：
  Modeling 下点另一可见对象的组件直接命中，不需要先在 Hierarchy 激活；活动对象跟随最近一次点击。
- 点击空白：清空。拖动导航（右键/中键/Alt）后松开：不改变选区。
- 悬停高亮 = 单击结果。框选按当前域选，X-Ray 关闭时不穿透。
- 域切换 1/2/3/4 按 repair-plan §3.1 映射，这是唯一允许“转换”选区的时机。
- 工具/操作需要的元素与当前域不同时，**内部推导，不改写选区**：
  面域用 Bevel = 倒这些面的外边界边，选区仍是这些面；点域用 Bridge = 取完整选中的边界。
  推导不出来 → 该工具进入等待态，状态栏中间显示 "Select edges to bevel"，不弹消息。

## 4. 手势与提交

**工具的直接操作**（不再要求抓小手柄；手柄保留但只是可视化）：

| 工具 | 在已选元素上拖动 | 在未选元素上点击 | 滚轮（拖动前悬停时） |
|---|---|---|---|
| Extrude | 沿法线挤出 | 选中它（等同 Select） | — |
| Bevel | 拖出宽度 | 选中它 | 段数 ±1 |
| Loop Cut | 悬停预览环，按下拖动滑移 | — | 圈数 ±1 |
| Move/Rotate/Scale | 手柄或自由拖动 | 选中它 | — |

松开 = 提交一次。拖动中 Esc/右键 = 取消并完整还原。**删除底部 ✓/✕ 条。**

**模态快捷操作**（Shift+E 挤出、G 移动、Ctrl+B 倒角、Ctrl+R 环切）：按下即进入，鼠标移动调值，
可直接键入数字，X/Y/Z 约束；LMB/Enter 提交，RMB/Esc 取消。模态结束后回到原工具。

**需要多目标的操作**（Bridge/Sew 追加环）：先选好再执行是主路径。
执行后结果出现在 Last operation；需要换配对就改 Last operation 里的 Pairing/Reverse/Twist，
不在视口里维持“预览中再点击”的半确认态。

**Last operation**（Tool panel 底部，F9 聚焦）：显示最近一次操作/手势的参数；改值从操作前输入重算并替换
同一条历史；做任何新的选择、工具或操作后变为只读摘要并折叠。参数有依赖时不显示无效项
（Bridge Cuts=0 隐藏 Smooth/Profile）。

**状态栏中间提示**（唯一的操作说明位置，随状态变化，不弹出）：
- 空闲：当前工具的基本手势，如 `Drag selected face: Extrude · Click: Select · Wheel: –`
- 手势中：`LMB/Enter Confirm · RMB/Esc Cancel · X Y Z Constrain · Type value`
- 等待态：缺什么，如 `Select edges to bevel`

## 5. 右键菜单

当前域适用的操作（与 Operations 列表同顺序，不适用置灰）→ 分隔线 → Select Loop / Ring / Boundary。
不放 Frame、Select All、Clear 等视图/全局命令。打开时不预高亮任何项。

## 6. 键位总表

| 键 | 功能 | 键 | 功能 |
|---|---|---|---|
| Tab | Object ↔ Modeling | 1 2 3 4 | Vertex Edge Face Mesh |
| Q W E R | Select Move Rotate Scale | G | 模态移动 |
| Shift+A | Block 工具 | T | Surface 工具 |
| Shift+E / Ctrl+B / Ctrl+R | 模态 Extrude / Bevel / Loop Cut | Alt+J | Connect 菜单 |
| M | Merge 菜单 | Del / X | Delete 菜单 |
| Ctrl+X | Dissolve | P | Separate |
| Shift+D | Duplicate | Ctrl+J | Join（Object） |
| A / Alt+A | 全选 / 清空 | Alt+LMB | 选 Loop |
| F | Frame selection | / | Focus |
| Alt+Z | X-Ray | F9 | Last operation |
| Ctrl+Z / Ctrl+Shift+Z | 撤销/重做（手势中=取消） | ? | 快捷键表 |

输入框、菜单、对话框获得焦点时不触发以上任何键。tooltip 统一格式：`Bevel  Ctrl+B`。

## 7. 视觉规则

- 主色橙只用于：激活工具、激活模式/域、视口选区高亮、真正的提交按钮。hover 只提亮底色。
  "Apply offset" 这类次要动作用普通按钮。
- 尺寸：列表行 28px，按钮 28–32px，图标 16px，正文 12px，段标题 11px 大写字距一种样式。禁用 64px 方块。
- 一种边框色、一种面板底色、一种输入框样式；不新增第二套按钮。
- 标签 "TOOLBOX"、"Scene geometry" 一类描述性小字删除。

## 8. 验收方式

每阶段交付：1920×1080 与 1280×720 截图各一张 + 下列脚本化真实鼠标流程结果。

1. 两个 Box：边域点 A 的边 → Shift 点 B 的边 → 状态栏 `2 edges · 2 objects`；执行 Sew/Bridge 一次成功；Ctrl+Z 一步恢复两个独立对象。
2. 面域选顶面 → 点 Bevel 工具 → 状态栏仍是 `1 face`、域仍是 Face；拖动得到面外边界倒角。
3. 在 Vertex/Edge/Face 间切换，Operations 列表项数与顺序不变，仅置灰变化。
4. Extrude 工具下直接拖已选面产生挤出，松开即 1 条历史，无 ✓/✕ 条。
5. Merge 执行后：竖条激活工具不变，Last operation 出现，改参数历史条数不变。
6. 在 Inspector 输入框里按 W/Del/1 不触发建模命令。
7. 页面中文件名文本只出现 1 次；当前工具只在竖条激活态体现。
