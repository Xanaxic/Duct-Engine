# Editor Workspace 产品逻辑合同

> **已归档（2026-08-31）**：本文件记录已完成的 Workspace Dock v0 产品逻辑批次，不再是活跃
> 实施入口。当前运行时合同以
> [`editor-workspace-runtime.md`](../../architecture/04-editor/editor-workspace-runtime.md) 与
> [`editor-window-hosts.md`](../../architecture/04-editor/editor-window-hosts.md) 为准。

## 1. 用户心智只有两层

Editor Workspace 只允许用户理解两种 Dock 结果：

1. **Local**：Pane 进入字面 Viewport 所属的 Main Work Area，成为 Viewport 内部布局的一部分；
2. **Outer**：Pane 进入独立的 Left Side、Right Side 或 Bottom Strip 产品容器。

两者由用户命中的明确 Target 决定。系统不得根据窗口宽度、Bottom Strip 是否存在、当前 Pane 的屏幕
位置、拖动方向或最近一次候选猜测用户意图。

主窗口横向拓扑永久固定：

```text
Tool Station | Outer Left Side? | Main Work Area | Outer Right Side?
```

- Tool Station 永远是最左侧产品单元；
- 任何 Pane、Side 或 Bottom Strip 都不得出现在 Tool Station 左边；
- Tool Station 不可换边；展开或折叠只从 Main Work Area 取得或归还宽度；
- Main Work Area 包含字面 Viewport 和全部 Local Pane；
- Side 与 Bottom Strip 是 Main Work Area 之外的独立容器。

## 2. Viewport 内六个固定 Target

拖动单个 Pane Tab 或整个 Pane Group 到字面 Viewport 时，只在 Viewport 内显示一组六个 Target：

```text
       Outer Left    Local Left    Local Right    Outer Right

                         Local Bottom

                         Outer Bottom
```

“Outer”描述松手后的容器范围，不表示 Target 要画在 Viewport 外。Workspace 外沿、Tool Station 外侧、
Bottom Strip、状态栏和普通空白区域都不再发布第二套 Outer Target。

### 2.1 Local Target

- Local Left：在 Viewport 左侧切分 `viewportLeaf`；
- Local Right：在 Viewport 右侧切分 `viewportLeaf`；
- Local Bottom：在 Viewport 下方切分 `viewportLeaf`；
- 结果始终属于 `mainWorkAreaRoot`；
- Main Work Area 整体位于 Bottom Strip 上方，因此 Local Pane 不会越过或穿入 Bottom Strip；
- Local Bottom 只允许一条直接下方分支，已经存在时该 Target disabled，不叠第二层、第三层；
- Local Pane 内的 Split、Merge、Tab、Resize 继续属于 Main，不得升级为 Side；
- Local Left 与 Outer Left 共享 `leftSideRememberedWidth`，Local Right 与 Outer Right 共享
  `rightSideRememberedWidth`；两种 scope 的 Side Column 宽度必须一致，区别只在纵向范围；
- remembered width 是 Side Column 的首选宽度，不是当前 Geometry 的硬门槛；整组或单 Pane 使
  Candidate Column 的 usable minimum 变大时，同一 Candidate 提升对应 remembered width；临时空间
  收紧只改变本次实际宽度，不把 remembered width 写小；直接 Group Dock 与逐个 Dock 后合并结果一致；
- 左右 Side 先建立完整 Candidate，再由同一个方向无关的容量求解器把现有 Side 和 Main 内相邻分支压到
  当前 size tier minimum；Tool Station 固定，Bottom Strip 不参与横向借空间；
- Local Bottom 保留既有 minimum-aware 50/50 intent；Pane 内方向 Split 仍按 Pane Target 的等分合同执行；
- Side 不设脱离完整 Workspace 的固定硬上限；当前可拖动上限由 Geometry 在扣除 splitter、固定 Tool
  Station、Main 与另一侧活动 minimum 后动态给出。Candidate Column minimum 可以扩大 Side；只有完整
  Workspace 的活动 minimum 仍然放不下时 Target disabled；不得因为当前 ratio 或 remembered width
  暂时放不下就提前禁用，也不得退回 50/50 或换成 Outer。

### 2.2 Outer Target

- Outer Left：创建或使用 Tool Station 右侧、Main 左侧的独立 Left Side；
- Outer Right：创建或使用 Main 右侧的独立 Right Side；
- Outer Bottom：创建或使用真正的 Bottom Strip；
- Outer Left / Right 接收具备对应能力的 Panel 或 Utility；
- Outer Bottom 只接收 Utility；
- Side 或 Bottom Strip root 不存在时，移动内容直接成为该 root；
- root 已存在时，移动内容与该容器现有 tree Split；
- Side 内 Split、Merge、Tab、Resize 始终保留 Side 身份，不得缩回 Local；
- 源 Pane 已属于目标 Outer 容器时，相同 Outer Target disabled；容器内部排布必须命中 Pane Target。

Outer Left / Right 的直接操作还有一个可见承诺：新 Side 在松手后必须延伸到 Workspace 底部。若当前
Bottom Strip 覆盖该侧，提交同一个 Candidate 时必须同时调整 Bottom Strip coverage，详见第 9 节。
Outer Side Column 与同方向 Local Side Column 使用同一个 remembered width 求解；root 已存在时内部 Pane
Split 只划分 Side Column 内部空间，不建立第二份 Side 宽度合同。

### 2.3 Local 与 Outer 不会隐式互换

- Side 缺席、Bottom Strip 缺席、窗口较窄，都不会把 Local 变成 Outer；
- Side 内只有一个 Pane、发生 Normalize 或合并，都不会把 Outer 变成 Local；
- 只有用户明确命中另一种 Target，或明确命中另一个容器内的 Pane Target，容器身份才改变；
- 单 Pane Drag 与 Group Drag 使用完全相同的容器规则，Group Drag 不获得额外特权。

## 3. Pane 内部 Dock

命中同类别 Pane leaf 时显示固定十字 Target：

```text
        Top
Left  Center  Right
       Bottom
```

- Center：合并成 Tab 或按 Tab 条插槽精确插入；
- L/R/T/B：在目标 Pane leaf 内 Split；
- 结果继承目标 Pane 当前所属容器；
- Center 必须先构造并求解完整 Candidate；单 Tab、Group 以及两个拖动方向都使用同一流程，只有该
  Prepared Candidate 成功时才显示高亮，Release 直接提交它；
- Panel 与 Utility 不允许合并进同一个 Pane Group；
- capability、类别、minimum 或完整 Candidate 非法时，对应 Target disabled；
- Pane Target 不改变 Bottom Strip coverage。

## 4. Floating Tool Window

Floating Tool Window 不是第三种 Dock scope。它只是从同一 Workspace topology 抽出的一棵 Pane tree，
由原生辅助窗口呈现：

- Pane Tab 或 Pane Group 拖出全部已知宿主并放手，创建一个浮窗；
- 浮窗可以包含单 Group 或递归 Split，但不能包含 Viewport、Tool Station 或 Bottom Strip 容器状态；
- Pane Tab / Group Grip 可从浮窗 redock 到 Primary，也可进入另一个浮窗的 Pane Target；
- 从浮窗抽走部分 tree 时，剩余 tree 保持原宿主；Normalize 后为空才关闭源浮窗；
- 原生 caption 只移动整个 OS 窗口；它不搬 Pane、不发布 Dock Target；
- 浮窗 X 只隐藏完整 hosted tree，不改变 Bottom Strip coverage；
- redock 到 Primary 后的 Local/Outer/Pane 身份只由本次明确 Target 决定，不从浮窗位置推断；
- 单 Pane 与 Group 使用相同 detach/redock 规则，不允许逐个拖动能做到而 Group 直接拖动做不到。

每个浮窗只有一条紧凑 Chrome：标题、Maximize/Restore、Close。浮窗必须保持 Primary native owner
关系，不出现在任务栏、不是
topmost，并在过小 resize 或移到 work area 边缘时保留可取回的 caption。

## 5. 直接宿主与命中规则

每一帧只允许一个直接宿主：

1. 指针位于字面 Viewport leaf：发布 Viewport 六 Target；
2. 指针位于同类别 Pane leaf：发布该 Pane 的十字 Target；
3. 其他位置：不发布普通 Dock Target。

以下区域都是不透明实体，不得穿透到 Viewport：Local Pane、Side Pane、Bottom Strip、Tool Station、
Viewport 状态栏、跨类别 Pane、Workspace 普通空白和窗口边缘。

指针离开直接宿主时，旧 Target、highlight 和 Preview 当帧清除。Release 时没有高亮 Target 就取消；
不得按最近位置、拖动方向或历史候选补投。

## 6. Target 尺寸与排列

所有尺寸均为 logical px，再统一应用 Editor UI Scale。

| Target 家族 | 可见尺寸 | 命中尺寸 | 说明 |
|-------------|----------|----------|------|
| Pane Target | `24 x 24` | 同中心 `40 x 40` | Pane 内部合并与 Split |
| Viewport Local L/R/B | `24 x 24` | 同中心 `40 x 40` | 轻量、靠近中心 |
| Viewport Outer L/R/B | `32 x 32` | 同中心 `40 x 40` | 更强、远离中心 |
| Bottom Strip 四状态 Target | `32 x 32` | 同中心 `40 x 40` | 与 Outer Target 同可见尺寸 |

- Local 中心距为 `44` logical px；Outer 中心距为 `88` logical px；
- 六个 Viewport Target 的槽位和中心永久固定；可见尺寸不同不能改变中心；
- hit rect 独立于 visible rect 计算；
- disabled 保留原槽位，只降低对比度，不消失、不去重、不重排；
- 不能删掉两个 Target 后让其余 Target 偏左，也不能根据当前可用性重新居中；
- 六个 hit rect 无法全部容纳且互不重叠时，整组六 Target 缺席，不显示残缺模板；
- Local 使用细方向块和普通内框；Outer 使用更强的方向块和加粗内框；
- highlighted 统一使用 Accent；disabled 使用禁用色但轮廓仍可识别。

## 7. Preview 与提交

Preview 必须直接回答“现在松手后，Pane 和受影响容器会变成什么样”：

- Local Preview 只覆盖 Main Work Area 内的候选切分；
- Outer Left / Right Preview 覆盖对应 Side，并显示其是否延伸到 Workspace 底部；
- 同方向 Local 与 Outer Preview 的 Side Column 宽度必须一致；Outer 只比 Local 多出 Workspace 底部的
  纵向范围，不得让 Local 退回半屏宽度；
- Outer Bottom Preview 覆盖 Candidate 中 Bottom Strip 的最终矩形；
- Outer Left / Right 如需改变 Bottom Strip coverage，Preview 必须同时显示新的 Side 矩形和新的
  Bottom Strip 覆盖范围；
- Pane Target Preview 只表达目标 Pane tree 内的 Tab 或 Split 结果；
- highlighted Target、选中的 Bottom Strip 状态、Preview 和 Commit 必须来自同一个 Candidate；
- Release 不允许重新求 target 或修补 Candidate。

## 8. Tool Station 与 Side

唯一合法横向顺序是：

```text
Tool Station | Left Side? | Main Work Area | Right Side?
```

- Tool Station 不是 Pane root；
- Tool Rail 与 Context Deck 作为一个固定产品单元占位；
- Context Deck 只向 Main Work Area 方向展开；
- Tool Station 展开或折叠只从 Main 取得或归还宽度；Left / Right Side 的宽度、root 与容器身份不变，
  但 Left Side 会随固定横向顺序整体平移；
- Left Side 永远位于 Tool Station 与 Main 之间；
- 不存在 Tool Station 右置状态，也不存在 Pane 位于 Tool Station 左侧的合法状态；
- 任何 Normalize、Split、Merge、恢复或加载都必须保持这一顺序，否则状态非法。

## 9. Bottom Strip 四种 coverage

Bottom Strip 持续保存：

```text
root? + coverage + collapsed + rememberedHeight
```

`coverage` 由“是否覆盖左侧区域”和“是否覆盖右侧区域”两个明确选择组成，对外显示为四个固定状态：

| 状态 | 覆盖范围 |
|------|----------|
| Main | `[V]`：仅 Main Work Area |
| LeftAndMain | `[L + V]`：左侧区域 + Main Work Area |
| MainAndRight | `[V + R]`：Main Work Area + 右侧区域 |
| Full | `[L + V + R]`：左侧区域 + Main Work Area + 右侧区域 |

其中：

- Main Work Area 包含 Viewport 和全部 Local Pane；Bottom Strip 不会从 Main 内部切开 Local 布局；
- 左侧区域包含固定 Tool Station 和当前存在的 Left Side；
- 右侧区域包含当前存在的 Right Side；
- Side 内部有多少 Split 都只算一个 Side 区域，不增加第五种、第六种状态；
- 四个状态 Target 始终固定、居中显示；不可兑现的状态 disabled，但不消失、不去重、不重排；
- Side 当前缺席不构成不可兑现；用户仍可明确选择该 coverage，并把它作为休眠状态保留；
- `root` 缺席时，coverage、collapsed、rememberedHeight 仍然保留。

### 9.1 Outer Side Dock 与 coverage 的冲突规则

规则只有一句：**最后一次明确操作决定最终覆盖关系。**

用户明确选择 Outer Left 时，新 Left Side 必须延伸到底，因此同一 Candidate 原子清除左覆盖：

| 原 coverage | Outer Left 后 |
|-------------|------------------|
| Main | Main |
| LeftAndMain | Main |
| MainAndRight | MainAndRight |
| Full | MainAndRight |

Outer Right 对称地清除右覆盖：

| 原 coverage | Outer Right 后 |
|-------------|-------------------|
| Main | Main |
| LeftAndMain | LeftAndMain |
| MainAndRight | Main |
| Full | LeftAndMain |

这不是 Local/Outer 身份转换，而是 Outer Dock 对最终几何的完整提交。Bottom Strip root 当前缺席时也要
更新休眠 coverage，避免将来恢复 Bottom Strip 时突然截断刚创建的 Side。

之后用户若明确选择 Bottom Strip 四状态 Target，则该选择成为最后操作：

- Main：左右 Side 都延伸到底；
- LeftAndMain：Left Side 与 Tool Station 停在 Bottom Strip 上方，Right Side 延伸到底；
- MainAndRight：Right Side 停在 Bottom Strip 上方，Left Side 延伸到底；
- Full：左右 Side 都停在 Bottom Strip 上方。

Side 的产品身份始终不变。清空 Side 不自动恢复旧 coverage，也不复活隐藏历史。单 Pane Drag 与 Group
Drag 完全一致。

### 9.2 Collapse

- Collapse 折叠整棵 Bottom Strip tree，只保留当前 Tab 行高度的恢复条；
- Collapse 不关闭 Pane，不改变 Tab 顺序、active、Split 或 coverage；
- 展开按 rememberedHeight 恢复；
- 收起状态仍服从同一 coverage；
- Span Grip 与 Collapse 使用独立命中、手势与 intent。

## 10. Resize、Close、Show 与恢复

- Side splitter 包括 Outer Side 外壳边界，以及 Viewport 到 Main root 水平祖先链上的 Local Side 边界；
- Local Side 拖动在同一事务中更新当前 split ratio 与对应 remembered width，Outer Side 拖动写入同一个
  方向字段；因此用户切换 Local / Outer scope 后继续使用最后一次明确调整的宽度；
- Resize 采用 Press / Move / Release：Press 固定 Accepted State、完整 Workspace Geometry 与指针起点，
  Move 始终按这份快照加指针位移求解。同方向 Local 与 Outer 并存时，Local 边界调整两列总占用并解出
  共享宽度，不允许两条边界按各自上一帧 Geometry 互相改写；
- Side Column 内部和其他 Pane tree splitter 只调整当前 ratio，不覆盖 remembered width；
- Bottom splitter 只调整 rememberedHeight；
- Resize 不改变 root、容器身份或 coverage；
- Close 从当前 tree 抽取 Pane，并记录显式 Recovery candidates；
- Show、Reset 与 Recovery 使用显式容器身份，不从屏幕位置或 Dock Target 猜测；
- 清空 Side 不自动改变 Bottom Strip coverage；
- 完整 Candidate 在自动借用柔性宽度后仍无法满足 Usable Minimum 时 Target disabled；失败必须显式
  取消，不能偷偷换 Target。
- Pane 内左右等分的容量判断覆盖完整 Workspace，不按 Main / Left Side / Right Side 或 Local / Outer
  身份分叉：先调整目标 Pane 的 aligned ancestor，再借用其他柔性列；只有完整活动 minimum 不可满足时
  才置灰，Left 与 Right placement 必须对称。

## 11. Persistence

项目级 `editor_workspace.json` 保存：

- NodeArena 与 Main / Left / Right / Bottom roots；
- Viewport anchor 与左右 remembered width；
- Bottom Strip root、coverage、collapsed、rememberedHeight；
- Tool Station visibility、Context Deck 状态和固定左侧合同所需数据；
- hidden / recovery state；
- floating Pane tree 与 logical rect；不保存 process-local floating id、DGUI viewport id、platform
  WindowId 或 native monitor identity。

Tool Station 位置不是用户可变持久化状态。文件使用当前唯一 schema；加载出的 Tool Station 右置、Pane
位于 Tool Station 左侧、root 重叠或其他非法状态必须显式失败，并进入 deterministic default。不得为本轮
未发布的错误模型保留兼容转换。

## 12. 默认 Scene Workspace

```text
Tool Station | Main Work Area: Viewport | Right Side: Hierarchy / Inspector
               + Bottom Strip: Asset Browser / Console / Output Log
```

- Left Side 初始缺席；
- Right Side 初始为 Hierarchy / Inspector 上下 Split；
- Bottom Strip 初始为 Asset Browser / Console / Output Log Tab Group；
- Bottom Strip 初始 coverage 为 LeftAndMain；
- 用户通过 Viewport 六 Target 明确选择 Local 或 Outer 结果。

## 13. 正式 Editor 人工验收

自动测试不能替代人工 Gate。必须在 100%、125%、150% UI Scale 下逐项验证：

1. Tool Station 始终是最左侧单元，任何路径都不能把 Pane 放到它左边；
2. Viewport 六 Target 固定居中：Local `24 x 24`、Outer `32 x 32`、hit 均为 `40 x 40`；
3. Bottom Strip 四状态 Target 恢复为 `32 x 32`，hit 为 `40 x 40`；
4. disabled Target 留在固定槽位，不去重、不偏移；
5. 单 Pane 与 Group 分别验证 Local L/R/B 和 Outer L/R/B；
6. Local/Outer Left 使用相同左侧宽度，Local/Outer Right 使用相同右侧宽度；左右共用同一容量算法，
   窄空间先借用柔性宽度，不退回 50/50；
7. 整组直接左右 Dock 与逐个 Dock 后合并得到相同 remembered width 和最终列宽；
8. remembered width 暂时放不下时使用 minimum 与首选值之间的最大可行宽度，且不把记忆值写小；
9. 只有完整 Workspace 的活动 minimum 确实放不下时，左右 Target 才对称 disabled；
10. Local 内 Split/Merge 不升级为 Side，Side 内 Split/Merge 不缩回 Local；
11. Asset Browser / Output Log 等同类别 Pane 的 Center 合并双向都能高亮并提交，Group 与单 Tab 行为一致；
12. Main、Left Side、Right Side 内的左右 Pane Split 使用同一容量规则；
13. 分别在四种 coverage 下执行 Outer Left，并核对第 8.1 节映射；
14. 分别在四种 coverage 下执行 Outer Right，并核对第 8.1 节映射；
15. 验证两种操作顺序：先选 coverage 再 Outer Dock、先 Outer Dock 再选 coverage；
16. 在 Bottom Strip root 存在、缺席、展开、收起时重复上述操作；
17. Preview、当前高亮、选中的 coverage Target 和最终 Commit 完全一致；
18. Tool Station、Side、Bottom Strip、状态栏和空白区域不穿透到 Viewport Target；
19. 重启后容器身份、coverage、collapsed 与 remembered size 精确恢复。
20. 单 Tab 与 Group 分别 detach，并 redock 到 Primary 与另一个浮窗；
21. caption move 与 Pane Dock 严格分离，浮窗 X 隐藏完整 hosted tree；
22. Chrome 在极窄 resize 下仍合法；验证 maximize/restore、Snap、任务栏、owner 遮挡和 work-area 可取回；
23. 重启后浮窗 tree 与 placement 恢复，runtime/native identity 重新创建。

任何一步要求用户“稍微拉宽一点再试”“多拖几次等 Target 出现”或“根据位置猜 Local/Outer”，都不
满足本合同。
