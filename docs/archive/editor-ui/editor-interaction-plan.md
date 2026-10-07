# Editor 交互接线计划（菜单 · 多选 · 变换动作 · 右键）

> Status: 已完成并归档（2026-10-07）。D0/I0–I7 主线已收口；I7 提交 `2826e56b`，F/E 修复与整理提交 `5c3d59b5`，V1/X 本地验证说明与原型退休提交 `4d727fd0`。本文件不再作为活跃执行入口。
> 设计来源：[main-menu.md](../../reference/editor-ui/main-menu.md)、[scene-tool-panels.md](../../reference/editor-ui/scene-tool-panels.md)、原型 [scene-tool-panels.html](../../reference/editor-ui/scene-tool-panels.html)。
> 以下分阶段指令、立项事实和当时的验收状态仅保留为执行历史，不再要求继续施工；归档不把未单独观察的现场或视觉项改写为已验证。当前行为以现行模块合同和源码为准。

## 收口与退休记录

- 用户已裁定本任务收口，D0/I0–I7、F/E、V1/X 不再保留为本计划的活跃阶段；正文中的“本轮未提交”“不开始下一阶段”等是当时的执行约束。
- Material / Animation / Profiler 三套早期 workspace surface 及对应测试已整体退休；顶部 Workspace Tab、全部图标资产、角色注册、manifest 和 provenance 保留。功能仍未实现，将来需要时重新设计，不复活本计划的原型。
- I7 撤回的 Paste as Child、粘贴回原父级、Cut 一次性剪贴板、独立 Paste Here 均不再是待办；保留原位顶层 Paste 与视口右键带可选落点 Paste 两种合同。
- A5 保持暂缓至命令表有实际改动时；B2 / B4 有理由保留，B1 / B3 / B5 / D2 / D4 已解决或不存在。Profiler 字体问题不单独修早期原型；报告“不建议改”项不动。
- Scene Context Deck 多选标题仍按控件目录登记为待接线；7 个失去消费者的图标角色继续保留。这些记录不是本计划的继续执行入口。
- 原阶段的单项人工观察缺口保留在正文和交付记录里，归档不补造验收证据；本次文档收口不改变产品行为。
- 当前入口与行为见 [main-menu.md](../../reference/editor-ui/main-menu.md)、视觉见 [control-catalog.md](../../reference/editor-ui/control-catalog.md)、命令合同见 [editor-documents.md](../../architecture/04-editor/editor-documents.md)，实现现状见 [CODEBASE_REALITY](../../architecture/CODEBASE_REALITY.md) 和 [IMPLEMENTATION_STATUS](../../architecture/IMPLEMENTATION_STATUS.md)。

## 0. 执行者先读

必读：根 `AGENTS.md`、[code-maintenance.md](../../engineering/code-maintenance.md) §1–§3、[error-policy](../../architecture/01-core/error-policy.md)、OVR-004/006/007/008/009、[ui-language-contract.md](../../engineering/ui-language-contract.md) §7 与 §11、[control-catalog.md](../../reference/editor-ui/control-catalog.md) 的「Editor 命令菜单」。

起点：分支 `main`。工作区中 `docs/reference/editor-ui/` 下三个未跟踪文件是设计稿，只读。发现其他人的未提交修改时保留原样，不回滚、不覆盖。

### 0.1 本计划的硬约束（针对重复、难读、对答案测试）

以下每条都来自以往批次的实际问题。违反任一条，本阶段不通过。

**一份事实只有一个来源**

- 命令能否执行、为何不能，只由该命令的 handler 回答（§1 的 `CommandAvailability`）。菜单、右键、工具箱、快捷键全部读它；不得在 projector、surface 或菜单构建里另写 `CanXxx` / `IsXxxEnabled`。
- 菜单右侧快捷键文字只能来自 `BindingRegistry` + `FormatChord`，按命令的 `defaultActionName` 查。不得在菜单表里手写 `"Ctrl+S"`。
- 菜单结构只有一张描述表（§I1.2）。顶栏、视口右键、Hierarchy 右键引用同一批条目，不复制条目。
- 工具设置（空间、吸附、步长、轴心模式）只有一个 owner（§I0）。gizmo、context bar、菜单只读这个 owner。

**不新增重复代码**

- 新增任何函数、类型或文件之前，先在 `engine/ui/**` 和 `editor-app/**` 里搜同义实现。交付时列出每个新增的非私有符号、它的真实调用者，以及为什么现有实现不能用。
- 不新建 `*_utils`、`*_common`、`*_helpers`、`*_manager` 文件；不在两个文件里各放一份相同的 lambda 或 helper。
- 同一形状的代码在本阶段第三次出现时停手（例如 `IsErr()` + 包装上下文块、只转发一行的 lambda、同结构的测试），先合并，再在交付的“摩擦”项里说明。
- 被替换的旧实现在同一阶段删除，包括 `LayoutChromeMenuLabels` 的常量数组、只为 Window 走通的分支、以及对应测试和注释。不留兼容路径或 `// TODO remove`。

**代码要能读**

- 从用户操作（点击菜单项、按键、点击 Hierarchy 行）出发，最多经过 surface → intent → 产品 owner → 文档命令几跳，就能找到真正改数据的函数。不为一次性逻辑加一层转发。
- 函数按真实阶段划分，不按行数切碎；私有 helper 放在唯一调用处附近。
- 注释只写原因、单位、所有权；不复述下一行，不写批次号、I1/I2 之类标签。
- 命名遵守 [naming-contract.md](../../engineering/naming-contract.md)，不出现 `New`/`Legacy`/`V2`/`Temp`。

**测试测行为，不测答案**

- 测试从产品入口驱动：`CommandRouter::ExecuteByName`、surface intent 分发、`SelectionController::Apply`，然后断言世界状态、选择集或撤销栈的结果。不直接调用私有 helper，也不为测试在生产代码加 `ForTesting` 入口。
- 禁止把实现里的表或常量抄到测试里再断言相等（例如复制整张菜单描述表逐项比对 label）。菜单测试只断言不变量，写法见 §I1.4。
- 期望值必须独立于实现得出：手算的变换结果、明确的实体数量、明确的撤销次数。不得运行一遍实现、把输出抄进期望。
- 测试失败时先判断是代码错还是期望错，并在交付里写明原因。不得为了变绿修改期望值、放宽容差或删测试。
- 遵守 OVR-006：一个 `TEST` 只测一个可命名的行为；比较用 `EXPECT_EQ` / `EXPECT_NEAR`，不写 `EXPECT_TRUE(a == b)`。
- 新测试加进已有的对应 target（§5 表）。只有找不到职责匹配的 target 时才新建，并在交付里说明理由。

## 1. 执行期现状记录（历史）

| 事实 | 位置 |
|---|---|
| 11 个命令在 `CommandRouter::RegisterBuiltinCommands` 注册，handler 是 `LambdaCommandHandler(CanExecuteFn, ExecuteFn)` | `editor-app/app/workbench/command/editor_command_router.cpp` |
| `CommandDesc{stableName, displayName, defaultActionName}`；`ICommandHandler::CanExecute -> Result<bool>`；返回 false 时 router 按 no-op 处理 | `engine/ui/editor_framework/editor_command_registry.h` |
| 快捷键由 `RegisterBuiltinActionsAndBindings` 注册（Action + `InputChord` + `InputContext`）；`FormatChord` 已有 | `engine/ui/editor_framework/editor_builtin_actions.cpp`、`editor_input_chord.h` |
| `CommandMenuItem{kind, id, label, disabled, checked, children}` 没有快捷键和原因字段 | `engine/ui/editor_widgets/duct_command_menu.h` |
| 顶栏 9 个标签来自常量数组，只有 `Window` 生成命中目标 | `editor-app/app/product/editor_product_surface.cpp` 约 L363–L476 |
| Window 菜单模型与绘制 | `editor-app/app/product/composition/editor_product_main_menu.{h,cpp}` |
| `Selection{primary, selected}` 支持多选；`SelectionRequest{mode, targets}` 整体替换单目标字段，产品经 `SelectionController::Apply` 使用 Replace / Toggle / Extend | `engine/ui/editor_framework/edit_context.h`、`editor-app/app/product/interaction/editor_selection_controller.*` |
| Delete 从整个选择集取稳定 ID，过滤已有选中祖先的项，只删根；文档工厂先排序并创建全部子命令，一个用户操作一个撤销步 | `editor_command_router.cpp`、`delete_entity_command.cpp` |
| Context bar 的 space/pivot/grid/angle/snap 只存在于 UI 模型，全部 `Enabled=false`；dispatcher 拒绝全部 context bar intent | `engine/ui/editor_surfaces/editor_context_toolbar_surface.h`、`editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.cpp`、`.../projection/editor_scene_controls_projector.cpp` |
| gizmo 支持 `GizmoMode{Local, World}` 与 `snapEnabled/snapValue`，但 `GizmoToolBase` 写死 `World`，不传 snap | `engine/ui/editor_tools/gizmo_tool_base.cpp` L117 |
| 命令类：`CreateEntityCommand` 由 Create Empty / Empty Child 消费；`ReparentEntityCommand::Create` 由 Set Parent / Clear Parent 工厂消费；`SetTransformCommand` 由 Reset 和多对象 gizmo 消费；`DeleteEntityCommand::Create` | `engine/ui/editor_documents/` |
| `CommandStack::Execute` 一次压入一个命令；`CompositeCommand` 将多个子命令作为一个撤销项提交 | `engine/ui/editor_framework/editor_command_stack.h` |
| 选中描边已遍历整个 `selection.selected`，`ProductFrameSnapshot` 也填入整个选择集；Hierarchy projector 按 `frame.selectedEntities` 标行 | `editor_workbench.cpp::SnapshotSelectedSceneEntities`、`editor_product_frame_snapshot.cpp`、`editor_hierarchy_projector.cpp` |
| 已有右键菜单：Asset Browser（本地 `MenuCommand` 表）、Workspace Tab。Hierarchy 和视口没有 | `engine/ui/editor_surfaces/editor_asset_browser_surface.cpp` |
| Tooltip 只有 ToolRail 私有实现（`ToolRailTooltipDesc{shortcut, hint}`） | `engine/ui/editor_widgets/duct_tool_rail.h` |

## 2. 固定决定

1. **预留项不进 `CommandRegistry`**。预留项只在菜单描述表里占位，带 `reserved` 标记和计划中的 stable name；构建菜单时画成 disabled，原因写 `Not available yet`。以后实现一项，就注册命令并去掉标记。菜单结构不变。
2. **能否执行由 handler 统一回答**。`ICommandHandler::CanExecute` 的返回类型从 `Result<bool>` 改为 `Result<CommandAvailability>`，其中 `CommandAvailability{bool executable; std::string_view reason;}`，`reason` 只指向静态字面量。router 在不可执行时仍按 no-op 返回 Ok。这是整体替换，所有 handler 和测试一起改，不保留 bool 版本。
3. **菜单项点击走现有命令执行**。surface 把 `activatedId` 拷成一个 typed intent，产品层调用现有的 `ExecuteByName`（与 `ExecuteGlobalCommand` 同一路径），不另写分发器。
4. **工具设置只在会话内有效**，不写场景文件，也不写 `editor_workspace.json`。要持久化另行决定。
5. **多选语义**：
   - 普通点击：替换选择。
   - Ctrl+点击：切换该对象是否选中。
   - Shift+点击：Hierarchy 里按可见行顺序选一段；视口里是加选。
   - 最后点中的对象成为 primary。
   - 被删除或失效的实体由现有的 `Reconcile` 清掉。
6. **一次用户操作只算一个撤销步**。多对象的删除、重置、设父级都打包成一个撤销项（§I2.1 的组合命令）。
7. **Set Parent 按 Blender 语义**：primary 当父级，其余选中对象成为它的子级。Set Parent 和 Clear Parent 都保持对象的世界变换不变。
8. **快捷键调整**：`Deselect All` 改为 Alt+A，因为 Esc 已在 Global/Viewport 绑给 `interaction.cancel`，同一上下文不能重复绑定。main-menu.md 已同步。
9. **不得加宽中央清单**：不给 `InputContext`、`EditorPaneKind` 等 OVR-009 冻结的类型加成员。需要时停下。

## 3. 阶段

### D0 目录条目（已批准 2026-09-30）

已写入 [control-catalog.md](../../reference/editor-ui/control-catalog.md)：「Editor 命令菜单」扩展、新增「Tooltip」、「Scene Context Bar 接通状态」。执行者按目录实现，目录没写的画法仍然停下询问。Tooltip 家族卡已加入 [ui-language-contract.md](../../engineering/ui-language-contract.md) §7.2。批准内容：

- 「Editor 命令菜单」扩展以下三项：
  - 快捷键列：右对齐，使用 `TextDisabled`。
  - disabled 行可以悬停并显示原因，但不提交任何操作。
  - 顶栏 11 个标签都可以点开，并能随鼠标悬停在标签之间切换。
- 新增 **Tooltip** 家族：把 ToolRail 私有的 tooltip 提升为 `editor_widgets` 的唯一 owner，ToolRail 和 CommandMenu 都是它的消费者。
- Context bar 的 Space / Snap / 步长控件保持现有目录画法，只把它们从 disabled 改为可用。

- 轴心组替换为 Median / Active / Individual 三项文字项（I3 实施）。

### I0 工具设置接线

目标：context bar 的 World/Local、Grid Snap、Angle Snap、Grid Size、Angle Step 真正可用，并影响 gizmo。

1. 产品侧新增唯一 owner `SceneToolSettings`，字段为 `space`、`gridSnap`、`angleSnap`、`gridSizeIndex`、`angleStepIndex`，由 `SceneEditCoordinator` 持有。放进现有的 interaction 文件，不单独建 manager。
2. `DispatchContextToolbarIntents` 开始接受这 5 类 intent 并写入 owner。越界索引和非有限值继续返回 Err。Pivot、VertexSnap、SurfaceSnap、LockSelection 仍然拒绝，错误文案保持现有形式。
3. projector 从 owner 投影这 5 项，并设 `Enabled=true`；其他项保持 disabled。
4. `GizmoToolBase`（engine）不能依赖 editor-app 的 owner。`ToolFrameDesc` 增加一组按值传入的 gizmo 设置（space、平移步长、角度步长；步长为 0 表示不吸附），由 `ToolManager::Tick` 的产品调用方从 owner 填入；`GizmoToolBase` 用它填 `GizmoDrawDesc`，不再写死 `World`。步长数值来自 context bar 现有的选项表，不再复制一份。如果选项表是 surface 私有的，把它移到 surface 与产品层都能引用的现有头文件里，只保留一份。
5. 测试：
   - intent 分发后，owner 的值正确。
   - 投影结果带上当前值，且 `Enabled=true`。
   - Local 模式下，旋转过的实体经 gizmo 拖动后世界位置的手算结果正确。
   - 开启吸附后，位移按步长量化，期望值手算。

### I1 命令可用性与菜单

1. **可用性**：按固定决定 2 替换 `CanExecute`。11 个 handler 给出原因；工作区重置由 ProductSurface 管理，沿原有确认流程执行，不进入 DomainSession 的命令注册表：
   - Save：`No unsaved changes`
   - Undo：`Nothing to undo`
   - Redo：`Nothing to redo`
   - Delete：`Select an object`
   - 其余：总是可执行
2. **菜单描述表**：新增 `editor-app/app/product/composition/editor_command_menus.{h,cpp}`。
   - 这个文件持有顶栏 11 个菜单和各右键菜单的静态描述，条目字段为 `{label, stableName, reserved, children, checkedSource?}`。
   - 它提供一个构建函数，对照 `CommandRegistry` 和 `BindingRegistry` 把描述解析成 `CommandMenuItem`，填入 disabled、原因和快捷键文字。
   - 条目与 main-menu.md 一一对应。当前 ✓ 项解析到已注册命令；◐ 和 ○ 项在本阶段都标 `reserved`。
   - Window 下的 Panels/Utilities 组仍由 `editor_product_main_menu` 动态生成，接在描述表的对应位置。
3. **控件**：`CommandMenuItem` 增加 `shortcut` 和 `disabledReason`，均为借用的 `string_view`。`CommandMenu` 按 D0 绘制快捷键列和原因 tooltip。`CommandMenuResult` 只对可执行行返回 `activatedId`。
4. **顶栏**：删除 `LayoutChromeMenuLabels` 的常量数组，改为从描述表生成 11 个芯片和命中目标。打开一个菜单后，鼠标移到别的芯片会切过去。Asset Browser 现有的本地 `MenuCommand` 表不在本阶段改动。
5. **测试**（只测不变量）：
   - 每个非 reserved 条目都能在 registry 里找到；每个 reserved 条目都找不到。这条保证实现某项后必须去掉标记。
   - Save 和 Undo 行的快捷键分别以手写字面量 `Ctrl+S`、`Ctrl+Z` 验证；期望值不调用 `FormatChord`。
   - 无撤销历史时，Undo 行是 disabled，原因是 `Nothing to undo`；执行一个命令后变为可用。
   - 点击 reserved 行不产生 intent。
   - 点击 Save 行只执行一次 save。

### I2 多选与组合命令

范围：多选输入、选择命令、组合命令和多根 Delete。多选时 gizmo 仍只作用于 primary；不开始 I3。

源码差异已核实：选中描边已消费 `ObjectMaskRequest.selectedSceneEntityIds` 全列表；Workbench 的
Delete 路由一致性检查已比较整个 `selection.selected`；Hierarchy 已按 `frame.selectedEntities`
逐行标 selected，frame snapshot 填整个选择集。`dgui::InputState` 已有 ctrlDown / shiftDown，
`ViewportPointerSelectionRequest` 已带 input，不扩渲染或视口输入字段，不重写已满足的路由检查。

本阶段裁定：

1. context deck 的 `N objects` 标题**待目录条目**，本阶段不做。
2. 所有选中行用现有 selected 样式，不区分 primary，不新增行样式。
3. 修饰键映射只有产品层一处 `SelectionModeFromModifiers`：Shift（含 Ctrl+Shift）→ Extend；
   其余 Ctrl → Toggle；否则 Replace。surface 只上报 ctrl/shift，Hierarchy 与视口共用映射。
4. Extend 并入目标，不替换；最后目标成为 primary。Hierarchy Shift 范围从当前 primary 的
   可见行到被点行，按 `ProjectRows` 现有可见顺序，被点行排最后；primary 不可见时只 Extend
   被点行。视口 Shift Extend 单个拾取目标。
5. Replace + 空目标清空；Toggle / Extend + 空目标不变。
6. Toggle 掉 primary 沿用 `Selection::Remove` 规则。
7. 选择变化不进 CommandStack。`SelectionRequest` 整体替换为 mode + targets；控制器先完成
   所有实体查找，目标不存在返回 EntityNotFound，不产生部分选择；实际变化前先 Cancel 交互，
   其他来源未变化不递增 Generation；DocumentLifecycle 无论选择是否变化，都先 Cancel
   SelectionChanging 再递增 Generation，保留文档切换的失效通知合同。
8. Select All / Deselect All / Invert Selection 经 coordinator 调用控制器的 Replace 请求。
   Select All 将已有 primary 排最后以保留 primary；Invert 的 primary 是目标列表最后一个。
   Select All / Invert 不可用原因 `Scene is empty`；Deselect All 为 `Nothing selected`。
   命令与 action 注册，Workspace 绑定 Ctrl+A / Alt+A / Ctrl+I，菜单去掉 reserved。
   SelectionSource 的 Command 不在 OVR-009 冻结清单内，未加宽冻结类型。
9. CompositeCommand Apply 顺序、Revert 逆序。Apply 失败逆序 Revert 已执行部分；Revert 失败
   顺序重新 Apply 已撤销部分，配合 CommandStack 的 Undo 失败不移游标。返回原始错误，次级
   恢复失败用 WithRelated 附加。MergeWith 为 false；Label 由创建方传入；创建时拒绝空列表。
10. Router 只将整个有效选择集映射为 SceneEntityId 并调用工厂，不处理祖先或兄弟顺序。
    `CreateDeleteEntitiesCommand` 位于 editor_documents，紧邻 DeleteEntityCommand；接收任意
    选择顺序及父子同选，在工厂内部先过滤选中祖先下的项，再排序。创建任何
    快照前读取各根的兄弟位置，按位置降序稳定排序，无父根排最后且彼此保留选择顺序。
    兄弟位置查找复用模块私有 `FindSiblingIndex`（Reparent 同用），不改变 DeleteEntityCommand
    或 RestoreSubtree 的快照/恢复合同。1 个根返回 DeleteEntityCommand，≥2 个根返回
    CompositeCommand；所有子命令在 Apply 前创建。router 只调用工厂，不知道排序规则。
    CanDeleteSceneEdit 要求至少一个有效选中，原原因文案不变。
11. 视口拾取通过 ViewportPointerSelectionRequest.pointerOwned 消费 QueryPointerHover 的
    原生 hover 归属；ViewportLmbFacts.pointerInImage 直接取该值，不再重新做矩形包含判断，
    interactionEnabled 只表达产品交互是否开启。菜单弹出层遮挡时不拾取，
    不在 Delete 命令中绕过选择状态。Select All / Invert 的可用条件与执行遍历一致，
    都查询带 SceneId 的实体，不使用统计 Transform 的 EntityCount。

测试与验证：组合命令顺序/失败补偿；控制器 Toggle / Extend / 空请求 / Reconcile；dispatcher
驱动的可见范围（折叠子树不进入范围）、Ctrl；ApplyViewportPointerSelection 的 Ctrl / Shift；
三条 Workspace 绑定与文本 capture；P 下 [A,B,C] 选 A/C 的两种选择顺序，Delete 后 [B]，
一次 Undo 恢复 [A,B,C]，Redo 后 [B]；父子同选只删祖先；描边 snapshot 包含全部 ID。
现有菜单 reserved / registered 不变量复用，不增加同结构测试。

翻转检查后必须还原：Revert 改正序、去祖先过滤、Extend 改 Replace、去掉删除工厂排序；
每项至少一条测试变红。多个顶层根恢复顺序只对照单删的既有行为，若不同则报告，本轮不修。
删除快照冲突已复现，判断者裁定按上述工厂排序解除，禁止改快照合同。

现场验收尚未闭合：全选与反选曾显示预期的行高亮和轮廓，取消选择菜单清空选择；Alt+A
被桌面取色工具截获。当前 UI 工具不能按住 Ctrl/Shift 点击；注入 Delete 未见删除，菜单
Delete 点击后选择清空但对象仍在：已确认原生菜单点击穿透到视口 Replace 空目标，
修复为原生 pointerOwned 归属并排除 popup hierarchy。真实菜单装配的删除/撤销与
面板焦点保留回归覆盖此问题；修后现场复查被用户 Escape 中止，不能据自动测试替代
上述现场复查与用户验收。

### I3 变换动作

状态：T1–T7 及文档实现完成；701 个具名消费者测试通过，五次翻转均失败并逐字节恢复后通过。T5：Import 由 ProductSurface 负责，经 QueuePaneAction 进入 Apply；本次自动验证覆盖 Session 的 Import intent、纯函数路由类别和菜单投影 / slot intent；Workbench 在 Hierarchy、Viewport、Asset Browser 三种焦点下的实际转发，以及对话框弹出与导入落点留给人工验收。不新增 pending 读取入口，不拆分路由与 Commit。P / Alt+P 的视口和 Hierarchy 效果、三种轴心多选拖动手感留给用户人工验收；不提交，不开始 I4。

菜单现场复核发现 Mesh、Transform、Parent 和共享 Create 父项仍为 reserved，阻断已实现的子命令入口；已移除这四处标记。补真实 Create → Mesh → Box 点击、原点创建/选中/一次撤销及主菜单/右键菜单分组可达性测试，本次 product_projection 的 41 项通过。恢复 Mesh 的 reserved 后两条新增测试均失败，逐字节还原后复测通过。新 Editor 构建通过；Windows 桌面控制初始化失败，未声称新程序现场复验通过。

本次裁决 R1–R10：

1. **R1 世界变换保持**：ReparentEntityCommand::Create 先 ComputeWorldTransforms，读 child 和 destination 的 LocalToWorld，DecomposeWorldMatrixToLocal 求 after-local，并记录 before-local。Apply 写 parent/index/after-local；Revert 写 parent/index/before-local。分解失败时不改 authored 状态，返回 Err；调用方不补偿 local。
2. **R2 Set Parent（P）**：primary 作父，过滤选中祖先所覆盖的子孙，其余根按选择顺序追加。无非 primary 目标或成环时不可用。工厂为整个序列计算执行时的 sibling index，多对象作为一个 CompositeCommand。
3. **R3 Clear Parent（Alt+P）**：过滤后的选中根解除父级，保持世界变换；根全部无父级时不可用。与 Delete / Set Parent / gizmo 共享 editor_documents 私有祖先过滤。
4. **R4 Reset Position / Rotation / Scale（Alt+W/E/R）**：local translation=0 / rotation=identity / scale=1，保留其余分量。跳过目标值已相同的对象，空工作不进入历史；多对象一个 CompositeCommand。至少选中一个 SceneEntity 时可用，活动交互期间不执行。
5. **R5 Empty / Empty Child**：CreateEntityCommand；命名沿用 PlaceBox 的直接领域名称，创建后 Replace 选中稳定 ID。Child 的 parent 为 primary，无 primary 时不可用。Ctrl+Shift+N 为 Workspace，Panel 的 folder.create 保留同键；Alt+Shift+N 为 Child。
6. **R6 Mesh Box**：coordinator 复用 PlaceBox({worldPosition={0,0,0}})，由现有 PlaceMesh 路径选中新对象。
7. **R7 Import**：Import 由 ProductSurface 负责，经 QueuePaneAction 进入 Apply；菜单 ImportAsset command slot 与 Workspace 的 duct.action.file.import_asset（Ctrl+Shift+I）共用 AssetBrowserSession::QueuePaneAction，不论焦点在哪都送到 Asset Browser。当前 Content 文件夹存在、importAssets 可用、没有 modal / NameEdit 时产生与工具栏相同的 RequestActionIntent{Import}；否则禁用或不追加。session 和当前目录仍归 ProductSurface::Impl，router/coordinator 不新增指针、回调或 poll 标志；Apply 的单操作互斥、Content 校验与 BeginImportDialog 保持现有路径。
8. **R8 轴心**：surface 原位唯一枚举 PivotPoint{Median, Active, Individual}，SceneToolSettings 默认 Median。Median 取过滤根的世界原点平均；Active 取 primary 世界原点；Individual 平移一致，旋转/缩放各绕自己的原点。intent 为 SelectPivotPointIntent。
9. **R9 多对象 gizmo**：gizmo 位于轴心，World 轴向 identity，Local 轴向 primary 朝向；只作用于过滤后的根。冻结 before-world 和 parent-world，每帧把总 delta 应用到 before-world 再分解为 local。一个 Transaction、一份覆盖全部对象的 preview mutation，Commit 一个 CompositeCommand（单对象 SetTransformCommand）。
10. **R10 位置与接线**：动作归 SceneEditCoordinator；router handler 只查询 coordinator 可用性和调用动作；多对象规则归 editor_documents 工厂。Transform 类 deck 的 Reset 组接同一 Reset 动作，To Floor / Flip / Align / Turn / Fit 保持 disabled，Transform/Pivot 工具本身的既有 reserved 状态不扩张。

验证：手算重父 TRS、Clear Parent 反过程、成环不可用、选择顺序和一撤销步、Reset 跳过/空操作、Median/Active/Individual 双对象 Z+90°、父子不重复叠加、创建后选中；至少四次错误实现翻转并恢复。仅跑具名消费者，门禁及交付遵守 §5/§7。不开始 I4，不提交。

### I4 右键菜单

本阶段裁决 R1–R7（2026-10-07），实现与验证记录对应以下合同：

1. **R1 点击判定由 ViewportInputRouter 持有**。视口 Pointer 上 RMB 按下开始 capture，
   记录按下时窗口 local 逻辑位置，进入待定状态且指针保持 Absolute。待定期间累计
   MouseMove 的 dx/dy，路由给 Editor，位移不交给相机；累计位移平方超过 `6.0F²`、
   路由给 Engine 的键或滚轮在同一处结束待定，触发事件及后续移动恢复 Engine 路由；
   该事件处理后由既有 SyncPointerMode 切到 Relative。capture 不变，抬起后恢复 Absolute。
   阈值内位移丢弃，不补发。RMB 抬起仍待定时输出一次 `contextMenuAt`。不判时长。
   EndCapture / Reset / lifecycle 失效清除候选。
2. **R2 视口打开请求由 Workbench 持有**。Impl 内一个 optional 保存位置和窗口，下一帧
   Draw 一次消费；ProductSurface 在一处检查 modal、popup、pending interaction，
   CancelInput 清除请求；不在事件或 blocked 分支重复清除。产品绘制经与 LMB 共用的
   坐标换算和 ViewportPicker 拾取：未选中命中对象 Replace，已选中命中对象或空白保留
   选择。随后按当前选择使用 Viewport Selected / Empty 描述。
3. **R3 Hierarchy 只提交右键 intent**。行发送稳定 UiKey 与屏幕位置，空白发送屏幕位置。
   产品通过 SelectionController 处理：未选中行 Replace；已选中行 Extend，使其为 primary
   且选择集不变；空白不改选择。选择不进入 CommandStack。
4. **R4 行 Create 只含 Empty Child**，显示文字 Empty，引用
   `duct.command.create.empty_child`，由 primary 确定父级。行菜单专用 Create 描述组与
   kCreateGroup 并列；视口 / Hierarchy 空白仍使用 kCreateGroup。Box 子级没有命令，不加入。
5. **R5 标题由 CommandMenuDesc::title 借用**。只有 Viewport Selected 和 Hierarchy Row
   带标题，仅在菜单已打开或本帧请求打开时计算：单选取 Hierarchy 投影行 label（含后备名称），
   多选为 `N objects`，关闭菜单时不遍历投影；两个 Empty 菜单不带标题。调用方字符串活过绘制。
   Body 11 / TextDisabled / 24px 不可命中标题行下接分隔线，空标题不画；顶栏不使用标题。
6. **R6 顶栏与右键共用 DrawProductCommandMenu**：构建描述 → CommandMenu → activatedId →
   ExecuteMenuCommandIntent → Commit 的 ExecuteByName。每种右键一个稳定 popupId；打开状态
   只由 dgui popup 持有，不增加 UiState 或另一套右键状态机。四份描述以具名 const 引用
   导出，ProductSurface 直接引用；右键 intent 抽取、标题与绘制放在 Draw 旁的文件内函数。
7. **R7 不扩范围**：Asset Browser / Workspace Tab 右键不改；不加宽 InputContext 或
   EditorPaneKind；Frame Selected / Hide 等预留项不注册命令。

初次实现（本次返工前）的自动验证：router 的按下位置、5/7px 累计移动、导航键、非视口与取消；
产品视口和 Hierarchy
右键选择、标题、菜单类型、Empty Child 与多选 Delete 的一步撤销；标题绘制不建立命中。
翻转项：去位移阈值、去未选中 Replace、交换 Selected/Empty、行 Create 改回 kCreateGroup；
四项均使对应测试失败，已逐字节恢复。受影响消费者共 664 条测试通过（其中新增 16 条），
clang-format 22.1.4、UI 边界、test edits 和 diff check 已执行。Editor 已链接并在隔离的
InteractionCheck 项目复验：视口对象 / 空白、Hierarchy 行 / 空白菜单、Delete 后 Ctrl+Z
恢复对象、Empty Child 创建到被点行下面且一次 Ctrl+Z 撤销。操作工具不支持持续按住右键，
RMB 拖动 / RMB+W 的现场操作留待人工；视觉验收仍由用户决定。本轮未提交。

本次 I4-fix（2026-10-07）：按 F1/F2 加 RMB 待定死区与滚轮导航；按修订后的 F3 保留
投影行 label，只有 Selected / Row 在 popup 打开或请求打开时计算标题，Empty 不传标题。
“直接 GetName”和“折叠子对象”要求已撤回：投影递归包含全部子对象，折叠仅影响绘制。
F4 删除事件/blocked 分支的请求清理，将消费检查集中在 ProductSurface；F5 四份描述具名
引用，右键块移到 Draw 旁文件内函数，删除 Empty Child 用例的描述表断言，行为断言保留。

限定消费者 266 条测试全部通过（router 26、product_projection 53、editor_widgets 113、
scene_panel_integration 49、delete_integration 25），其中本次新增 4 条。真实 Workbench
入口 RMB + 3px 移动不改变 yaw/pitch；Hierarchy 空白右键在有选择时不画对象标题。
三次翻转：移动直接路由 Engine、去滚轮判断、所有菜单传标题，均使对应测试失败，
已逐字节恢复后复测通过。Editor 和五个限定测试目标构建通过；clang-format 22.1.4、
UI 边界、test edits、diff check 已通过。证据见 build/verification/I4-fix/delivery.md。
隔离 InteractionCheck 项目现场复验：Hierarchy 行和 Viewport Selected 显示 Empty 标题；
保持选择后 Hierarchy 空白菜单从 Create 开始，不显示对象标题。未保存场景修改；
持续 RMB 拖动手感仍留给人工。本次不提交，不开始下一阶段。


### I5 视图定位与会话可见性

本阶段分 I5a / I5b；I5a 交付后停下，验收后才执行 I5b。不提交。

#### I5a Frame Selected / Frame All

1. `duct.command.view.frame_selected` / `duct.command.view.frame_all` 由独立的
   LambdaCommandHandler 注册，Workspace 绑定 F / Home；菜单及右键共用命令可用性。
   无有效选择时 Selected 返回 `Select an object`；没有 SceneId 实体时 All 返回
   `Scene is empty`。RMB 导航捕获中均不执行，不产生撤销步。
2. 包围盒计算紧挨 ViewportPicker，复用其网格解析。Selected 共用 documents 的
   `FilterSelectedRoots`，遍历根及其子树；All 遍历全部 SceneId 实体。
   合并可解析网格的世界 AABB；没有网格的对象以 LocalToWorld 平移作为点。
   FrameViewportScene 以 ViewportFrameScope::Selected / All 显式区分范围，Selected 空列表
   保持空操作；Router 经 coordinator 的公共 SelectedSceneIds 读取选择，复用原身份转换。
3. 保持 yaw / pitch；半径 `r = max(包围盒半对角线, 1.0F)`，单位米，1.0F 是最小半径。
   当前视口宽高比用于从 hfov 计算 vfov；`d = r / sin(min(hfov, vfov) / 2)`，
   `position = center - forward * d`。只有 camera position 改变。
4. Platform 补齐 SDL 标准 Home 键码，Chord 支持 Home 的解析和格式化；BindingRegistry
   校验 Workspace 的两个裸键绑定，保留既有 RMB 门控 F 导航绑定。
5. 从 ExecuteByName 验证 Box / 点对象 / 子树 / 世界缩放与非零朝向、空选择、空场景及
   导航捕获。翻转最小半径与 yaw，确认对应手算期望失败后逐字节恢复。

状态：I5a 实现与自动验证完成：13 个具名消费者共 473 条通过（新增 10 条），最小半径 / yaw 两次翻转变红并逐字节恢复。四项门禁与 archmap 检查通过，archmap 的 13 条工具测试通过。现场 F 将 Box 定位到中央，菜单 Frame All 显示全部三个 Box；自动化发送 Home 未观察到变化；用户随后用物理键盘确认 Home 正常显示全部对象，现场证据已补齐。证据见 build/verification/I5a/delivery.md。Frame 显式范围和 SelectedSceneIds 复用已包含在提交 62689d32；本轮按用户授权执行 I5b，不提交。

#### I5b Hide / Unhide All / Isolate / Lock

1. SceneEditCoordinator 在现有 interaction 文件中持有 hidden / locked SceneEntityId 集合，
   不写场景、不进 CommandStack。DocumentLifecycle 清空；删除后保留 ID，Undo 恢复状态。
   Hide / Isolate / Lock 共用现有 SelectedSceneIds 读取身份；Frame Selected / All 的显式
   ViewportFrameScope 和 Router 身份复用已包含在起点 62689d32，不重复实现或修改原测试断言。
2. Hide（H）直接隐藏选中对象，不过滤祖先、不连带子级，经 SelectionController Replace
   移出选择。Unhide All（Alt+H）清空 hidden。Isolate（/）隐藏全部 SceneId 实体减去
   选中根及其子树。Lock 不绑定按键，全部已锁则解锁，否则全部加锁。
   Hide / Isolate / Lock 无选择时返回 `Select an object`；Unhide All 返回 `Nothing hidden`。
3. ViewRequest 增加 hiddenSceneEntityIds，经 RenderSceneCaptureRequest 传入；在
   CollectCandidates / SceneRenderer 的 MeshRenderer::visible 检查位置过滤，沿用
   HiddenByAuthoring。EditorRenderPath 读 coordinator 状态；描边随 preparedGeometry 消失。
   若请求结构或分类属于 OVR 冻结范围，或破坏既有 render 测试，停下报告。
4. ViewportPickRequest 直接借用 hidden / locked 两个集合，拾取时以 contains 跳过；
   Create 放置不变。Capture 将隐藏列表构建到 Impl 持有、跨帧复用容量的集合，
   每次只构建一次，候选收集与 SceneRenderer 同步借用；ViewRequest 仍拥有 vector。
   Select All / Invert 跳过 hidden；Hierarchy 点击隐藏或锁定行仍可选中。
5. 打开 Hierarchy visibility / locking 能力，投影读集合，行 intent 转发 coordinator 同一组
   单对象动作；删除无后端拒绝。隐藏行只降低图标透明度，文字、选中背景不变；锁定只换图标。
6. 覆盖隐藏后选择 / 拾取 / ViewRequest、恢复、Isolate 子树、Lock 层级选择、Select All、
   文档切换及 render HiddenByAuthoring；翻转拾取过滤、Isolate 子树、Hide 移出选择。
   修改既有拒绝测试时逐条说明合同变化；同步 rendering 合同和隐藏 / 锁定视觉目录。

I5b 实现及验收返工的自动验证完成。原实现的 26 个 CPU 消费者共 1,048 条通过，三次翻转
均变红并逐字节恢复。返工后重跑 21 个受影响 CPU 消费者，813/813 通过；GPU 专用树的
四个消费者共 7 条通过、1 条因缺少模型资源跳过。其余 235 条 CPU 用例未受本次返工影响，
沿用原实现的有效结果；累计 I5b 1,055 条通过、1 条跳过。本次四项门禁通过。

此前 GPU 的 C3 失败由 8a73175e 的严格材质槽合同与旧夹具不一致引起，与 I5b 修改无关：
两个 submesh 使用 slot 0/1，夹具却只有一个材质。夹具现已注册并提供两个不同身份的材质，
保留原行为断言，数量检查改为索引前的 ASSERT_EQ，并补第二个 item 的材质身份断言；
严格槽规则未放宽，SceneRendererE2EIntegration.BuildsSceneRendererResources 已复验通过。
证据见 build/verification/I5b-fix/delivery.md；原翻转记录见 build/verification/I5b/delivery.md。
本轮不提交，停下等待现场验收：H / Alt+H / / / Lock、层级眼睛和锁按钮、隐藏行图标透明度、
锁按钮状态浓淡。未将现场或视觉验收标为完成。

### I6 Hierarchy 实体重命名

- 命令：RenameEntityCommand 记录稳定 ID 与 before/after 名称，Apply/Revert 调用 SetName；
  coordinator 检查可编辑状态并去掉首尾空白，允许重名且不限长度，空名或名称不变不提交，无 merge key。
- 状态：HierarchyUiState 持有目标、草稿、聚焦请求与文档代次；目标删除或文档切换静默结束。
  行输入框复用 Asset Browser recipe：Esc 取消，Enter / 失焦提交，失败保留草稿并重新聚焦，
  完整错误进入 Output Log，分发返回 Ok 并继续本帧的其他意图。
- 入口：F2 在 Hierarchy 编辑主选中行；Edit / 视口 Selected / Hierarchy Row 的 Rename slot
  只允许恰好一个有效选中实体，否则原因是 Select one object。Asset Browser F2 不变。
  开始编辑展开祖先与场景根；用户追加授权滚动能力，使用现有滚动偏移把输入行滚进可见区域。
- 输入：Hierarchy 聚焦请求加入 HasPendingInputActivation，排队的文本等原生焦点就绪；
  编辑期间沿用 imguiWantsTextInput 抑制快捷键，不改变双击折叠。
- 验证：产品入口覆盖 F2、三个菜单、空白 / 未改名 / Esc 无撤销步、Undo/Redo、折叠子行，
  并覆盖目标删除、文档切换、失败保留草稿、无名命令往返和滚动定位。翻转 trim 与未改名判断。

状态：实现完成，12 个具名测试消费者共 615 条通过（新增 15 条）；trim 与未改名判断两次翻转
均按预期失败并逐字节恢复。四项门禁通过。现场复验 F2、Edit / 视口 / Hierarchy Rename、
Esc、空白名和 Ctrl+Z；改名已撤销恢复且未保存，Editor 保持打开，输入框视觉待用户验收。
证据见 build/verification/I6/delivery.md；不提交，不开始下一阶段。

### I7 Duplicate / Copy / Paste / Cut

基线 main @ ca95147c，不提交，交付后停下。

1. SceneEditCoordinator 持有进程内共享只读子树快照、复制时根的世界矩阵；
   名称与 Tag 同源于快照元数据，不在剪贴板重复存根名；文档切换保留。
2. SceneWorld 新 ID 恢复参数化原有 PreflightRestore / ApplyRestore / Rollback；原 ID 恢复
   使用恒等映射，保留 sibling index / Tag。新 ID 根追加到指定父级，可覆盖 local 与名称，
   内部父级及 unknown owner ID 按映射恢复；失败世界不变。
3. InstantiateSubtreeCommand 供 Duplicate / Paste 共用，创建时保存新 ID，Redo 复用；
   Undo 按新根销毁。多根 CompositeCommand 只占一个撤销步，命令不写选择。
4. Duplicate（Ctrl+D）抓过滤根的快照，原父级末尾追加、local 不变，不经过剪贴板。
   选择集为原选择每个实体的副本，含随子树复制的选中子级；primary 为原 primary 副本。
5. Copy（Ctrl+C）捕获后替换剪贴板，不改场景 / dirty / 历史，只要求场景与有效选择。
6. Paste（Ctrl+V / Edit / Hierarchy）全部根放到顶层，把复制时世界矩阵相对 identity
   分解成根 local，保持世界位置；分解失败不提交。选择全部新根，primary 最后一个根。
   工厂不接收目标父级参数；coordinator 保留 Paste() 与 Paste(at) 两个入口和一个可用性函数。
7. Cut（Ctrl+X）先捕获，再用 CreateDeleteEntitiesCommand 删除，删除成功才写剪贴板；
   一撤销步，Undo 恢复原 ID / 名称 / Tag。Copy / Cut 剪贴板均可重复粘贴，不记录来源或父级。
8. 副本根名称在场景现有及本批已分配名称中空闲则保留并记录，冲突才编号：冲突时去掉
   末尾点加恰好三位数字，取最小空闲编号，从 001 到 999 后继续 1000。
   工厂一次 ForEachEntityWith<const Name> 收集名称，名称创建时固定，Redo 不重算；
   无名根及子级名称不变。Duplicate / Paste 共用命名函数，工厂不区分 Copy / Cut 来源。
9. 新 ID 每个实体的 Tag，仅在目标场景 FindByTag 未占用且本批尚未分配时保留；
   工厂用局部集合判断，保存于 ID 映射，Redo 不重算。恢复入口照映射执行，Tag 冲突预检 Err。
10. 可用性由 handler 返回：Copy / Cut / Duplicate 无选择为 Select an object，Paste 空
    剪贴板为 Clipboard is empty，场景不可编辑为 Scene action is unavailable。
11. Workspace Ctrl+C/V/X/D 与 Delete 共用 Hierarchy / Viewport 焦点和 receipt 校验；
    Asset Browser 不触发，文本输入抑制。四项菜单去 reserved，描述表结构不变。
12. 已登记快照组件无跨实体引用；若新增引用需另裁定映射。不得复制恢复路径或改冻结 InputContext。
13. 视口两种右键菜单只有一项 Paste，打开时冻结拾取表面点，未命中则用射线与 y=0
    构造平面交点；仍无落点则原位粘贴，不禁用。菜单模型构建时写入可选落点，绘制只读；
    surface slot 发出带可选落点的 typed intent，不进 Registry 或 coordinator 全局状态。
    根世界原点平均值复用 Pivot Median 计算，整体平移到落点、全部顶层，旋转 / 缩放 /
    相对位置不变；同一 Paste 工厂仅接收可选世界平移。DomainSession 内统一 Box、资产拖放
    与视口 Paste 的屏幕点到构造平面计算，原失败行为不变。

验证：撤回原父级、子级粘贴及 Cut 一次消费测试；保留名称、Tag、Duplicate、Undo/Redo、
原位世界位置与菜单落点冻结测试，覆盖无落点原位粘贴、Cut 重复粘贴原名 / .001、第二批无 Tag。
状态：粘贴合同已按最新裁决收敛；14 个具名消费者 563 条全部通过，无失败 / 跳过 / 禁用；
去掉中位点平移的翻转变红，逐字节恢复后通过。追加 viewport 焦点原位 Ctrl+V 断言后，
product projection 69 条再次全部通过。四项门禁通过；现场复验 Ctrl+C/V、Ctrl+X/V 重复粘贴、
视口地面 / 表面 Paste、Ctrl+D 与 Undo/Redo，本轮操作已撤销且未保存。完整证据见
build/verification/I7-paste/delivery.md。已随 `2826e56b` 提交。

### F 快照恢复、右键拾取与 Deck 快捷键修复

- 快照内部 sibling order 校验仅依赖快照；原 ID 恢复保留外部父级、兄弟位置、身份冲突与回滚预检，新 ID placement 不受源层级当前状态约束。
- BuildViewportPickRequest 统一借用 hidden / locked，左右键共用过滤；构造平面求交不使用这些集合。
- 展开 Deck 标题读取本帧 sceneTools 的绑定投影快捷键。
- 状态与验证：实现完成，新增 6 条回归；与 E 共 16 个具名消费者、761 条测试通过，旧快照校验两条用例变红、旧 Deck 标题读取一条变红，逐字节恢复。现场已复验源层级删除后的粘贴、隐藏 / 锁定右键过滤、后方表面落点与 Deck 快捷键。具名消费者、门禁及现场记录见 `build/verification/F/delivery.md`，已随 `5c3d59b5` 提交。

### E 收尾整理

- 完成构造平面有限性收敛、Paste intent 提交前可用性检查、Delete action 常量、37 行普通 Trigger 绑定表、共享后备实体名称、指定括号与单次选择读取整理；特殊导航绑定和注册顺序保留。
- World::RestoreSubtree 直接读取实体构造恒等映射；glTF 深度错误传播使用 Result 宏，错误文案与限值不变。
- 两个顶层粘贴测试只改名；13 种非法输入增加 SCOPED_TRACE，删除重叠断言与无调用者 MakeEntry；其余既有断言不变。
- 目录登记 Deck 多选标题为待接线；状态与配置签名文档同步当前合同。B2 / B4 保留，A5 暂缓。
- 状态与验证：整理完成，未新增测试；按公共头 include 映射具名消费者，与 F 共 761 条通过，input ownership / input system 原样通过。四门禁通过，现场 Ctrl+C/V/X/D、F2、Q/W/E/R、Ctrl+Z/Y、菜单 Delete 与视口 Paste 已复验；自动化发送 Delete 未观察到删除，保留现场缺口。证据见 `build/verification/E/delivery.md`，已随 `5c3d59b5` 提交。

### V1 本地 startup builder 验证说明

- 在既有 startup assets README 写明 8 个 builder 用例需要本地 Pillow 12.1.1；CI 缺包时跳过，未改 CI。
- 本地命令 `python -m pytest tools/tests/test_editor_startup_assets.py -q -rs` 实际执行 16 条（8 builder + 8 checker），全部通过，0 跳过。
- 说明已随 `4d727fd0` 提交，证据见 `build/verification/X/startup-assets.log`。

### X 未接入产品的 workspace 原型退休

- 删除 Material / Animation / Profiler 三套 .h/.cpp、3 份合同测试及 CMake 源条目；清单外没有产品调用者。顶部入口、图标与来源记录不删除。
- 现行 control inventory、UI 合同、模块现状同步移除原型已实现的声明，保留功能未实现的事实。
- `duct_editor_surfaces`、`duct_test_editor_surfaces`、`duct_editor` 构建通过；surfaces 181 条全过，startup 16 条全过，UI 边界、测试编辑、格式版本与 diff 检查完成。
- 删除后无调用消费者的 `EditorGpu`、`EditorMaterialMath`、`EditorMaterialNode`、`EditorMaterialTexture`、`EditorMemory`、`EditorParameter`、`EditorProfilerFrame` 均按裁定保留。
- 已随 `4d727fd0` 提交，完整证据及逐项保留/暂缓理由见 `build/verification/X/delivery.md`。

## 4. 执行者可自行决定

- 私有 helper、局部变量命名、同一文件内的代码组织。
- 测试文件里 `TEST` 的分组方式（但遵守 OVR-006）。
- 描述表的具体 C++ 写法（constexpr 数组、span 组织），前提是只有一份。

以下由判断者决定，执行者遇到时交回：

- 任何可见外观或新控件。
- 持久化。
- 新增 engine 库或 DGUI widget 级 API。
- 修改 Dock 冻结文件。
- 改变现有命令或文档命令的失败语义。

## 5. 验证

构建树只用 `build/debug-msvc-ninja`（OVR-011），长任务用 `tools/run_with_watchdog.ps1` 包装。每阶段先对具名目标做 Ninja dry-run，再构建：

| 目标 | 覆盖 |
|---|---|
| `duct_editor` | 产品可执行文件 |
| `duct_test_editor_command_registry` | 可用性类型替换 |
| `duct_test_editor_command_stack` | 组合命令（I2）；新测试也可放进该 target 同目录的新文件 |
| `duct_test_editor_widgets` | CommandMenu 快捷键列、原因、Tooltip |
| `duct_test_editor_app_services` | 主菜单描述与顶栏（`test_editor_workspace_product_path.cpp` 或同 target 新文件） |
| `duct_test_editor_scene_panel_integration` | context bar 与 deck 的分发、投影 |
| `duct_test_editor_delete_integration` | 多选删除 |
| `duct_test_editor_gizmo_interaction` | Local 空间、吸附、轴心 |
| `duct_test_editor_viewport_picker`、`duct_test_editor_viewport_input_router` | 修饰键点击、右键与导航 |
| `duct_test_editor_input_system` | 新绑定无冲突 |
| `duct_test_reparent_entity_command`、`duct_test_create_entity_command`、`duct_test_set_transform_command` | 文档命令消费 |

- 运行测试前先用 `ctest --test-dir build/debug-msvc-ninja -N` 核实过滤器匹配数不为零。
- 不跑全量 CTest。改了公共头时，按 code-maintenance §2 只跑直接消费者：先用 `grep` 列出 include 该头的测试源文件，映射到 target 后逐个运行，在交付里列出这份清单。全量回归在全部阶段集成验收时由判断者统一安排。
- I0 已知的 `editor_tool.h` 消费者：`duct_test_editor_tool_manager`、`duct_test_editor_gizmo_interaction`、`duct_test_editor_delete_integration`、`duct_test_editor_inspector_interaction`、`duct_test_editor_scene_document_controller`、`duct_test_editor_scene_edit_ownership`、`duct_test_editor_viewport_picker`，再加上 `duct_test_editor_scene_panel_integration`（context bar）和 `duct_editor`。
- 跑 `python tools/check_clang_format.py`、`python tools/check_ui_architecture_boundaries.py` 和 `git diff --check`。
- 人工验收：执行者启动 `build/debug-msvc-ninja/editor-app/duct_editor.exe`，逐项走一遍本阶段新增的操作，报告看到的结果。视觉是否通过由用户判定，执行者不写“视觉通过”。
- 单阶段构建加测试的预算是 40 分钟。预计超出时，先报告已完成的检查和剩余项。

## 6. 停止条件

遇到以下情况，停下，写明位置、冲突点和最小的待定问题。互不依赖的工作可以继续。

- 源码事实与 §1 不符，并且会影响固定决定。
- 需要加宽 OVR-009 冻结的清单，或者修改 Dock 冻结文件。
- 选中描边、`ReparentEntityCommand`、RMB 阈值属于 I2/I3/I4 中写明的那几种情况。
- 需要画目录里没有的东西，或者 D0 还没批准就要改动 UI 外观。
- 同一个失败换两种改法后仍然存在。
- 预算即将超出。

## 7. 每阶段交付

- 实际 diff 范围，以及删除了哪些旧实现。
- 新增的非私有符号清单：每个符号的调用者，以及为什么现有实现不能用。
- 实际运行的命令、测试数量和结果；没跑的项写明原因。
- 人工操作记录，说明看到了什么。
- 一行“摩擦/缺口”：重复出现在哪里、哪里绕行了、建议补什么；没有就写“无”。
- 不自动开始下一阶段。
