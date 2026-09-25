# 04 — 布局语言

> 状态：Toolbox 部分 LOCKED（D41, D43–D45）。铁律 D40 与尺度参照 D42 仍为 PROPOSED。

## 铁律（D40，PROPOSED）

1. **屏幕上每块区域只回答一个问题。**
2. **一个信息只出现在一个地方。** 同一个参数不许既在 Toolbox 里又在 Inspector 里。
3. **区域的职责不随层级变化，只有内容变化。** Toolbox 永远是"能做什么"，
   Object 下显示造，Modeling 下显示改。

## 区域职责

对照现有 Duct 编辑器的区域：

| 区域 | 只回答 | 可以放 | 不许放 |
|---|---|---|---|
| 视口左侧竖条（已有，最左一列图标） | 怎么动它 | Select / Move / Rotate / Scale | 建模动词 |
| **Toolbox**（竖条右侧展开，约 200 px 宽，与视口等高） | 能对它做什么 + 刚才做的参数 | 当前层级的动词分组；底部 LAST OPERATION | 属性、实体 |
| 视口顶栏（已有） | 我在哪一层、怎么吸附、怎么看 | `OBJECT`/`MODELING`、点线面切换、World/Local、Pivot、网格尺寸、专注效果 Hide/Ghost、X-Ray、Mesh Health、Show Triangulation、尺度参照开关 | 动词按钮 |
| Inspector（右侧，已有） | 它是什么 | 变换、材质、组件 | 操作按钮 |
| 状态栏（底部，已有） | 现在按什么键有用 | 可用输入提示、操作中实时数值 | 其他 |

## Toolbox（D43–D45，LOCKED）

竖向分两段：**上部 = 动词分组，底部固定 = LAST OPERATION**。

```
 Object 层级                      Modeling 层级
┌──────────────────────┐        ┌──────────────────────┐
│ CREATE               │        │ SELECT               │
│ ▢ Block          B   │        │ Loop  Ring  Linked   │
│ ◯ Cylinder           │        │ Grow  Shrink         │
│ ◺ Wedge / Ramp       │        ├──────────────────────┤
│ ⌸ Stairs             │        │ EDIT                 │
│ ∩ Arch               │        │ Extrude      E       │
├──────────────────────┤        │ Inset        I       │
│ SHAPE                │        │ Bevel        Ctrl+B  │
│ ⧉ Hollow             │        │ Loop Cut     Ctrl+R  │
│ ✂ Clip               │        │ Spin                 │
│ ▯ Opening            │        │                      │
│                      │        ├──────────────────────┤
│                      │        │ CONNECT              │
│    （留白）           │        │ Bridge  Sew  Merge   │
│                      │        ├──────────────────────┤
│                      │        │ CLEANUP              │
│                      │        │ Delete  Dissolve     │
├──────────────────────┤        ├──────────────────────┤
│ LAST OPERATION       │        │ LAST OPERATION       │
│ Block                │        │ Bevel                │
│ Size  2.56 3.20 2.88 │        │ Width     0.08 m     │
│ Snap  16 cm          │        │ Segments  3          │
└──────────────────────┘        └──────────────────────┘
```

规则：
- Primitive 拆成 Cylinder / Wedge / Stairs / Arch 四个按钮，清单上仍算一个动词（D36）。
- 按钮显示图标 + 名字 + 快捷键（有则显示）。
- 当前选区不能用的动词**变灰但不隐藏**，悬停说明原因（如 `Bridge needs two edge loops`）。
  位置固定，用户形成肌肉记忆。
- SELECT 组是快捷键的可见入口（D44），不是新功能。
- 点线面切换**不在** Toolbox，在视口顶栏（D45）。灯光、出生点等实体也不在这里。
- Toolbox 展开 / 收起状态记住。所列快捷键为草案，冲突核对见 STATUS.md Q5。

## LAST OPERATION（即 02 所说的调整面板）

- 固定在 Toolbox 底部，不再浮动。Toolbox 收起时不显示。
- 只显示最近一次动词的参数；改值即时重算，整个操作仍只算一步 undo。
- 执行下一个操作后替换为新操作的参数；无可调参数时显示操作名 + `No parameters`。
- 空闲（尚未执行任何操作）时整段隐藏，把空间还给动词区。

## 视口顶栏（Modeling 下）

```
[OBJECT | MODELING]  [Vertex | Edge | Face]  World|Local  Pivot|Center  [# 16 cm]
[Focus: Hide|Ghost]  [X-Ray]  [Health]  [Tris]  [Scale ref]
```

## 待讨论

- 尺度参照（D42）的开关位置和样式。
- 顶栏控件变多后是否需要分组 / 折叠。
