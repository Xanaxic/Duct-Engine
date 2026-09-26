# R3 新手可用性报告

> 探查者视角：只依据截图、tooltip、状态栏、Toolbox 按钮；未读 `r3/src`、`r3/tests`，未用 `page.evaluate` / `__r3Read`。
> 视口 1920×1040。截图在同目录 `shots/`。tooltip 为 HTML `title`（悬停不渲染进截图，用 Playwright 读取属性得到）。

## 1. 五个目标逐步记录

| 步骤 | 我以为该怎么做（依据：看到了什么） | 实际做了什么 | 屏幕反馈（状态栏 / tooltip / 视口变化） | 成功？ | 卡住的原因 |
|---|---|---|---|---|---|
| 1a 建盒 | 底栏 `B Block`，工具箱有 Block（tooltip `Block`） | 点 Block / 按 `B` | Block 高亮；底栏 `Block · click and drag the base` | 激活 | 无 |
| 1b 拖底面 | 拖一个矩形即可 | 视口 (800,500)→(1000,600) 拖完松开 | 出现橙色底面，带尺寸标签；松开后底栏 `Block · height 0.00 m [LMB] confirm [Esc] cancel` | 半 | 底栏只说拖 base，实际拖完还停在 height 阶段；不动鼠标就松开 → `Height 0.00`、`Faces 1` 扁片且立刻 `Read only` |
| 1c 改尺寸（错） | 点 LAST OPERATION 的 Width/Depth/Height 输入 | 逐个三击字段→输入 | 只有 Width 生效一次；点 Depth 后标题变 `Block · Read only` | 否 | 鼠标点尺寸框会把操作**提交成只读**，没有提示要先 Enter |
| 1d 精确建盒 | 底栏 height 阶段提示 + 试出 Tab 顺序 | `B`→拖底面→松开→键入 `3.2` `Tab` `4` `Tab` `6.4` `Enter` | `4.00 × 6.40 × 3.20 m`，Faces 6、Triangles 12、Status Valid | 是 | 键序含义未标：第一个数是 Height，Tab 才到 Width、Depth；不试错猜不到 |
| 2 Hollow | 选中 Block_01 后点 SHAPE > Hollow | 点 Hollow → 出现虚线内壳预览 → `Enter` | 底栏 `Hollow · thickness 0.16 m [LMB] confirm`；完成后 Faces 12、Triangles 24、Valid | 是（需先选中） | 未选中时 Hollow 灰、tooltip 是 `Not in R3`；无任何"请先选择物体"提示，点击也无反应。见 `18b`, `19-hollow-preview`, `20-hollow-confirmed` |
| 3 Opening | 点 Opening，在一面墙上拖 | 点 Opening → 底栏 `Opening · drag on a vertical wall` | 鼠标移到右墙时墙面高亮 | 激活 | 不告诉你哪面墙可用、起点/终点在哪 |
| 3a 开洞（失败） | 从墙底边往上拖 | (1005,515) 按下 → 上拖 → 松开 | 底栏始终只有 `drag on a vertical wall`，Faces 仍 12 | 否 | 起点差几像素落在墙外就被**静默忽略**，无任何报错。见 `24-opening-done` |
| 3b 开洞（试错） | 把起点移到面内再拖 | (1000,505) 按下 → 上拖 | `Opening · door 0.32 × 2.72 m [LMB] confirm`，预览保留到确认 | 摸索成功 | 拖拽映射不直观：纯竖直→`0.32 × 2.72`，加横向→宽度暴涨、高度塌成 0。多次试才得 `1.44 × 2.08`。见 `43-*`, `45-*`, `46b` |
| 3c 确认门 | 松开后怎么算完成 | 松开后按 `Enter` | `Opening 1.44 × 2.08 / Sill 0.00 / Offset 1.92`，Faces 18、Triangles 48、Valid | 是 | 松开不提交，要再按 Enter/LMB；门 vs 窗只由 Sill 值区分，界面没有任何 "door/window" 标识 |
| 4 贴 Concrete | 材质块悬停提示 `Drag onto a face` | 从 (392,810) 拖 Concrete 到右墙 (960,470) 松开 | Inspector Surface 变 `Blockout Grey, Concrete`，该面出现斑点纹理 | 是 | 相对顺利；但没有拖拽落点高亮/吸附提示 |
| 5 撤销/重做 | `Ctrl+Z` 回起点、`Ctrl+Y` 回来 | `Ctrl+Z`×6 → 场景空 → `Ctrl+Y`×6 | 撤销后 `0 Objects Selected`、Hierarchy 只剩 Main.ductscene；重做后 `Block_01`+门+材质全部恢复，Faces 18 | 是 | **撤销粒度不可预测**：另一次单个 `Ctrl+Z` 把空心+开洞的整个盒子一次清空；撤销后 LAST OPERATION 仍显示只读历史（空场景下仍挂着 `Opening · Read only`），易误判当前状态；复跑核对为 4 次撤销清空、重做后完整恢复（`81-undo4`, `82-after-redo`），步数依历史而变 |

## 2. 卡死点（严重度排序）

1. **Hollow / Opening 未选中物体时显示 `Not in R3` 的 tooltip，且点击零反馈。** 新手会以为"R3 没有这两个功能"，根本不会去选物体再试。这是"做不出 Hollow 和开门"的首要原因。见 `54-hover-cylinder`, `58-hover-opening-empty`, `59-click-opening-empty`。
2. **Opening 不知道哪面墙可开、起点在哪。** 底栏只说 `drag on a vertical wall`；起点稍偏就被静默忽略，无报错、无预览、无状态变化。见 `24-opening-done`。
3. **门的拖拽映射反直觉且无实时解释。** 同样的屏幕拖动，竖直/水平结果差异巨大，`door W×H` 只在拖动中一闪而过；门与窗没有界面区分。复跑时同一面墙、同样拖法得到的是悬空的 `window 1.76 × 2.08`（Sill 1.44），必须事后在 LAST OPERATION 把 Sill 改成 0 才落地成门（`75-opening-drag`, `76-opening-confirmed`, `79-lastop`）。见 `43-*`, `45-*`。
4. **Block 尺寸输入完全隐藏，可编辑性不稳定。** LAST OPERATION 的尺寸框看着能点，点了却可能把操作提交成只读（`17b-lastop`）；复跑中同一面板点击字段 + `Ctrl+A` + 输入 + `Enter` 也曾成功（Opening 的 Sill 1.44→0，`79-lastop`/`79-sill-zero`）。更可靠的入口是"松开后直接键入 + Tab"，且 Tab 首字段是 Height。见 `03-dimensions-typed`, `04-dimensions-committed`。
5. **撤销粒度不可预测。** 一次 `Ctrl+Z` 可能只回退一步，也可能清空整个物体；撤销后残留只读 LAST OPERATION 让人无法判断当前处于什么状态。见 `81-undo4`（空场景仍挂 `Opening · Read only`）、`82-after-redo`。
6. **确认/取消没有持久提示。** 松开后停留在预览态，只有底栏瞬时文字提示 `[LMB] confirm [Esc] cancel`；鼠标一移开就不知道还在不在编辑态。见 `19-hollow-preview`, `73-hollow`, `75-opening-drag`。
7. **误触生成多余对象。** 工具激活时，一次多余的点击/拖动会生成 `Block_02`，对象数变化只体现在层级和状态栏。见 `38-hollow-rebuilt`。

## 3. 灰按钮 / 反馈缺失清单

- 所有禁用控件 tooltip 都是 `Not in R3` 且 `aria-disabled=true`：菜单 File…Help、Materials/Animation/Profiler、Cylinder/Wedge/Stairs/Arch、Clip、以及**未选中物体时的 Hollow、Opening**。
- 点击任何灰色按钮：状态栏、视口、弹层全部无变化，**没有任何反馈说明为什么不能点**（`54`–`59`）。
- Hollow 状态：未选中=灰，tooltip `Not in R3`；选中后可点（`18b`），但 tooltip 仍显示 `Not in R3`，未改为可用原因。
- 成功确认：Hollow 只在完成后于 Inspector 显示 `Faces 12`；没有 toast/日志告诉用户"Hollow 成功"。
- 素材 tooltip `Drag onto a face` 是唯一清楚的引导，但仍无落点高亮。
- 顶栏 Undo/Redo 图标 tooltip 正常（`Undo`/`Redo`），是少数非 "Not in R3" 的按钮。

## 4. 一句话结论

**不能。** 一个没看过代码的人很难独立完成故事 1：Hollow/Opening 在未选中物体时伪装成 `Not in R3` 且点击无反馈，Block 尺寸输入与开门拖拽都无可发现的引导，只有靠反复试错才能走通。
