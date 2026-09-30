# Scene 工具面板设计语言

> Status: 设计稿（2026-09-29），待原型确认后并入 [控件目录](control-catalog.md)。
> 交互原型：[scene-tool-panels.html](scene-tool-panels.html)（浏览器直接打开）。
> 视觉来源：Modeling Studio v3（`labs/modeling_lab/studio/style/*.css`、`src/icons-duct.js`），token、类与图标原样拷贝，不另起风格。
> 适用：Workspace 左侧工具条（ToolRail）+ 视口顶部上下文栏（context toolbar）+ 工具面板（SceneContextDeck）。

## 1. 三层分工

| 层 | 放什么 | 状态归属 |
|---|---|---|
| 工具条 | Q Select · W Move · E Rotate · R Scale · T Transform · Shift+C Create | 当前工具 |
| 上下文栏 | 模式 Object/Edit · 空间 World/Local · Pivot 中心/主选中/各自原点 · 吸附开关 · 移动步长 · 旋转步长 | **全局共享**，所有工具读同一份 |
| 工具面板 | 只属于当前工具的状态、数值、模式、带参动作 | 每个工具一份 |

上下文栏已有的东西，面板里不再出现。Pivot 工具（Insert）在轴心存储方式定下前不显示。

## 2. 准入规则

一项内容满足下面**至少一条**才能进面板：

1. **要看的状态**：不看就不知道，如选中数量、主选中对象、拖动中的增量。
2. **要输入的数值**：快捷键给不了具体数字。
3. **持续的模式**：切换后一直生效的行为。
4. **带参数的批量动作**：方向、轴或数值快捷键表达不出。

禁止进面板：

- 纯编辑通用命令（全选、删除、撤销）——它们在菜单和快捷键里。
- 上下文栏已有的设置。
- 没有后端的选项——不做就不显示。

与 v3 工具箱一致的两条：

- **命令网格**（v3 `.tools`，3 列、右上角快捷键徽标）承载“工具/动词”，与菜单、快捷键同源生成；这不算重复。
- **暂不可用**用 v3 `.tool.off`（38% 透明）并在 tooltip 给出原因（v3 `commandReason`）；无原因的灰显不允许。

## 3. 面板骨架

沿用 v3 工具箱结构：头部 → 分组体 → 底部上下文卡。分组为空时**整组不出现**。

| 部位 | 内容 | v3 类 |
|---|---|---|
| 头部 | 工具名（大写小字）+ 右侧等级 `Object`/`Edit`（橙色等宽） | `.tb-head` `.lvl` |
| 分组标题 | 大写 10px + 延伸细线；可带一句灰色说明 | `.group-label` |
| 模式 | 本工具的持续模式，2–3 段互斥；能用图标就用图标段，含义要靠词才清楚时用文字段 | `.seg` / `.seg.icons` |
| 数值 | 轴色条 + 等宽右对齐数字；多选值不一致显示 `—`，输入后统一写入；Enter 提交一步撤销，Esc 还原 | `.vec` `.num` |
| 动作 | 带参动作：可独立成词的用命令网格 `.tool`（图标 + 短词）；轴向动作用“轴选择段 X/Y/Z + 图标按钮”一行 | `.tools` / `.seg.axis` + `.act` |
| 上下文卡 | 选中对象名/数量、一行摘要、拖动读数、当前工具常用键 | `.tb-context` `.ctx-grid` |

**读数**放上下文卡，静止时显示灰色提示，拖动时变橙并填入增量；行高固定，面板不跳。

**空选区**：分组体只显示一行 `.empty` 提示（例：`Select an object to edit its position.`），不堆禁用控件。

**文案**：界面文字一律英文。优先图标；图标说不清时才用短词（`Absolute` / `Offset`、`To Floor`）。每个图标按钮必须有 v3 tooltip（标题 + 快捷键 + 一句说明）。

这套骨架直接覆盖建模 Edit 模式：挤出的距离/段数进数值区，沿法线/沿轴进模式区，拖动距离进读数区。

## 4. 各工具内容（Object 模式）

**Select（Q）**
- 上下文卡：`3 objects` · `primary Crate_01`
- `SELECTION`：选区列表，最多 8 行，超出折叠为 `+N`；主选中带橙色左边线，点一行设为主选中。
- `MARQUEE`：图标段 Touching / Enclosed；图标段 Visible only / Select through。
- `SELECT ALL OF TYPE`：命令网格 Mesh · Light · Camera · Empty。
- `SELECT RELATED`（有选中时）：命令网格 Mesh · Material · Children · Parent。

**Move（W）**
- `POSITION`：文字段 Absolute / Offset；数值行 Pos（或 Offset）X Y Z。
- `ALIGN`（选中 ≥ 2）：轴选择段 + 图标 Align min / center / max；选中 ≥ 3 追加 Distribute。
- `PLACE`：命令 To Floor（End）。
- 读数：`Δ x y z · distance m`。

**Rotate（E）**
- `ROTATION`：数值行 Euler X Y Z（°）。
- `TURN`：轴选择段 + `−90°` `+90°` `180°`（数值本身就是标签）。
- 读数：`Δ Y +30.0°`。

**Scale（R）**
- `SCALE`：数值行 Factor X Y Z，行尾锁图标切换 Uniform。
- `FLIP`：命令网格 Flip X / Y / Z。
- `FIT TO SIZE`：数值行 Size X Y Z（目标包围盒边长）。
- 读数：`× 1.25`。

**Transform（T）**
- `TRANSFORM`：Pos / Rot / Scale 三行。
- `RESET`：命令网格 Position（Alt+W）· Rotation（Alt+E）· Scale（Alt+R）；只在这里出现。

**Create（Shift+C）**
- `PRIMITIVE`：命令网格，当前只有 Box（B）；建模的新建入口以后也在这里。
- `PLACE AT`：图标段 Click point / View center / World origin。
- `SIZE`：数值行 Box X Y Z。

## 5. 视觉规则

- 全部取 v3 token（`base.css` 注释标明对应 `ui_theme.cpp` 角色）：面板 `#1c1c1c`，Accent `#f58020`，
  字体 Inter 12px / JetBrains Mono 数字，圆角 3–4px，1px 暗分隔 + 1px 亮内阴影。
- 轴色 `#e35b52 / #7cc244 / #4e8fe6`，与 gizmo 和 Inspector 一致。
- 大面积只用中性灰；橙色只用于当前工具、当前等级、主选中左边线和拖动读数。
- 上下文栏 World/Local、Pivot 三模式、Snap 都是图标段，步长用等宽数字。
- 新画的图标（pivot 三模式、marquee 两种、align、to floor、reset、place）沿用 v3 20px 线宽 1.5 语言，登记进 `resources/source/design/icons/20` 前需设计确认。

## 6. 需要新增的控件

目录里没有，需要按本稿原型登记：

- **分段按钮（SegmentedControl）**：v3 `.seg`，2–4 段互斥选择；文字段、图标段（`.seg.icons`）、轴段（`.seg.axis`，轴色字母）三种外观；不是 Select，不是 Toolbar。
- **数值行（NumericField 行）**：v3 `.vec`/`.num`，轴色条 + 标签 + 可拖动/可输入数字框；支持混合值 `—`；
  先核对 Inspector 属性行能否直接承载，能就复用，不另造。
- **图标动作按钮**：`.act`，24px 高、与轴段同行等分宽度；内容为图标或等宽数值标签。

## 7. 待定

- Pivot 轴心存储（新增持久偏移字段并升组件版本，或“移动物体、反向补偿子级”）。
- Transform（T）三合一 gizmo 是否由 ImGuizmo 直接支持。
