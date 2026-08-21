# Editor Workspace V1 重做执行手册

> 状态：**Approved architecture / implementation pending clean rewrite**。
>
> 产品合同：`editor-workspace-product-logic-plan.md`。
> 架构最高裁决：
> [`duct-editor-dock-architecture.svg`](../reference/editor-workspace/duct-editor-dock-architecture.svg)。
> 文字合同：`../architecture/04-editor/editor-workspace-runtime.md`。

## 0. 结论

当前 Region + DGUI native topology + Pane/Workspace Runtime 路径整体作废。V1 从产品二叉树、Scene Policy、
Geometry 和 Session 重建；正式路径一次切换并在同一批删除旧 owner。旧代码不是迁移源，不提供 adapter、
兼容层、双读写、feature flag 或 runtime fallback。

Git 历史保留用于审计和整批回退，不为回退保留生产代码。

## 1. 完成后的唯一产品路径

```text
startup modules
  -> EditorPaneRegistry::RegisterPane
  -> Freeze once
  -> EditorWorkbench(FrozenRegistry, EditorWorkspaceSession)
  -> EditorProductSurface::Draw
  -> ComposeEditorWorkspaceFrame(snapshot, solved geometry, providers)
  -> typed intents
  -> EditorWorkspaceSession transaction
  -> atomic accepted-state commit
  -> layout.v1.json atomic persistence
```

正式 Editor 不经过 `EditorSceneWorkspaceDocking`、`EditorPaneRuntime`、`EditorWorkspaceRuntime` 或
`DguiDockRuntime`。

数据流总图以 `editor-workspace-runtime.md` §1.1 为准：Registry 只读可查；Session 独占可变布局；
Policy / Geometry 是 Session 内部纯函数；DGUI Dock View 只绘制并回传 Intent。

## 2. 永久红线

- 一个 Session 是唯一可变布局 owner。
- 产品模型只有 ViewportLeaf、PaneGroup、BinarySplit。
- Tab 直接保存 StableKey；V1 每个 StableKey 单实例。
- PRD 约束只进 Scene Policy，不进 Layout Core 或 Pane Descriptor。
- DGUI 只画和 hit-test，不拥有、捕获或反写产品 topology。
- Preview 和 Commit 使用同一个 PreparedProposal。
- 持久化只有 `layout.v1.json` 产品状态。
- 不保存 Region、WorkspaceKind、runtime/native/DGUI ID、DockNode、ini 或 blob。
- Tool Station 不建模成普通 Pane。
- M4 前正式 Editor 保持 `MultiViewportPolicy::Disabled`。
- 不建立第二套 native window/presentation service。

## 3. 当前代码处置表

### 保留并清理

- `editor_pane_registry.*`
- `editor_pane_identity.*`
- `editor_pane_provider.h`
- `editor_scene_pane_providers.*` 和 Pane context
- Pane surface、projector、theme

Registry 清理目标：Descriptor 只剩 StableKey、显示信息、category、capabilities、size contract 和
Provider；删除 Region、Workspace、DefaultPlacement、DGUI identity、Instance identity 和 multiplicity。

### 新写或整份重写

- `editor_workspace_state.*`
- `editor_workspace_layout_ops.*`
- `editor_scene_workspace_policy.*`
- `editor_workspace_geometry.*`
- `editor_workspace_session.*`
- `editor_workspace_intent.h`
- `editor_scene_workspace_defaults.*`
- `editor_workspace_persistence.*`
- `editor_scene_workspace_composer.*`
- `editor_product_surface.*`

### Cutover 同批删除

- `editor_dock_region.h`
- `editor_pane_runtime.*`
- `editor_workspace_model.*`
- `editor_workspace_runtime.*`
- `editor_workspace_host_reducer.*`
- `editor_workspace_drag_transaction.*`
- `editor_workspace_presets.*`
- `editor_workspace_shell_layout.*`
- `editor_scene_workspace_docking.*`
- 当前 `editor_window_host_runtime.*`
- 上述类型对应的旧测试和 CMake 条目

`DguiDockRuntime` 只从正式 Editor 断开；其他消费者存在时不顺手删除 engine 设施。

## 4. 批次顺序

每批只做本节列出的事。前一 Gate 不通过，不进入下一批。

### EW-R0：边界锁和测试骨架

目标：先让错误架构无法重新进入新 public/app-private state headers。

工作：

1. 增加 source-boundary 检查，目标文件禁止出现 Region、DguiDock、DockNode、NativeHost、Blob。
2. 建立新 pure-core 测试 target/file 列表，不复制旧 runtime 测试。
3. 记录旧文件删除清单和 CMake 引用；不改正式产品路径。

Gate：边界测试在当前旧 header 上按预期 RED；测试原因必须是命中被禁类型，而不是脚本错误。

### EW-R1：清理并冻结 Pane Registry

目标：完成唯一 Pane 元数据入口。

工作：

1. Descriptor 收敛到 StableKey、title/icon、category、capabilities、size contract、provider。
2. V1 删除 TypeId、Instance GUID、Multiplicity、Region、Workspace、DefaultPlacement 和 DGUI identity。
3. Built-in 与启动插件登记后恰好 Freeze 一次；Freeze 后注册明确失败。
4. Window menu 从 Frozen Registry 列出默认隐藏插件 Pane。

Gate：重复 key、非法 capability/size、Freeze 后注册、Provider 缺失、built-in 注册顺序测试通过。

### EW-R2：纯二叉产品树

目标：建立不依赖 DGUI、platform 和产品特例的 State + Layout Ops。

工作：

1. 实现 NodeArena、ViewportLeaf、PaneGroup、BinarySplit、primaryRoot、floatingRoots。
2. 实现 StableKey singleton、父子关系、root、cycle、orphan、active Tab 验证。
3. 实现 move/merge/split/hide/show/normalize。
4. 一次 Dock 只创建一个 BinarySplit；拒绝 N 叉模型和自嵌套。

Gate：pure unit tests 覆盖合法树、每条非法状态、移动不复制、空组折叠和同轴规范化。

### EW-R3：Scene 默认布局、Policy 与 Geometry

目标：把产品规则和结构能力分开，并让 Preview 可精确求解。

工作：

1. 默认 builder 用 StableKey 构造 Scene 默认二叉树与 anchors。
2. Scene Policy 实现 PRD 的 category、scope、顶部禁停、Tool Station、Bottom Strip、深度和尺寸规则。
3. Geometry Solver 递归计算 leaf/group/split、splitter、target 和最小尺寸。
4. 对每个合法 proposal 输出最终精确 PreviewRect。

Gate：PRD 中关键 ASCII 布局逐一成为 policy/geometry 表驱动测试；同一 Candidate 的 preview 和 committed
geometry 字段级一致。

### EW-R4：Session 事务

目标：建立唯一可变 owner。

工作：

1. Session 拥有 Accepted + Interaction、anchors、Tool Station、hidden、revision、dirty。
2. Intent 流程固定为 clone、Apply、Normalize、Validate、Policy、Geometry、PreparedProposal。
3. stale revision、目标消失、尺寸变化和 Provider 不可用时取消，不修改 Accepted。
4. Commit 原子 swap，revision + 1，dirty = true。

Gate：所有失败注入都证明 Accepted/revision 不变；成功提交只增加一次 revision。

### EW-R5：Immediate Dock View

目标：使用 DGUI primitives 表达产品树，不使用 DGUI native Dock topology。

工作：

1. Composer 绘制单/多 Tab strip、active state、splitter、target、preview。
2. Provider 只获得自己的 content rect 和 pane context。
3. 拖 Tab、Group、splitter 和 Tool Station grip 只产生 typed intent。
4. ProductSurface 每帧只 snapshot、compose、收集 intent、交 Session。

Gate：focused UI tests 验证 hit target/intent；代码边界检查证明正式 composer 没有 DockNode、DockBuilder、
DguiDockRuntime 或 topology capture。

### EW-R6：一次正式 Cutover + layout.v1

目标：默认 Editor 只剩新路径，旧实现当批消失。

同一个 coherent change 必须完成：

1. `EditorWorkbench` 构造 Frozen Registry + Session。
2. 正式 `EditorProductSurface` 切到新 composer/session。
3. `layout.v1.json` codec、原子写、未知/损坏 schema 拒绝并构造默认布局。
4. 删除 §3 的全部旧 runtime/model/preset/region/shell/window-host 文件及旧测试。
5. 删除正式 Editor 对 `DguiDockRuntime` 的所有调用和 CMake 引用。

禁止拆成“新路径已接入但旧 owner 暂留”的中间提交。

Gate：`duct_editor` 构建；focused tests；旧符号零引用；正式启动、Tab、Split、Hide/Show、重启恢复人工验收。

### EW-R7：产品交互补齐

目标：在唯一架构上补完已批准 PRD，不加第二套模型。

顺序：

1. scope-aware drop targets 和 preview；
2. group drag、Tab merge/reorder；
3. Bottom Strip 收起/展开与逐 Pane 恢复；
4. Tool Station 左右 dock、Context Deck 和 floating product state；
5. 键盘、取消、focus、resize/DPI 边界；
6. Reset Layout 与单 Pane “移回默认位置”。

每个可见小批必须进入正式 Editor，由用户人工验收后再继续。

### EW-R8 / M4：Native Floating Windows

这是独立 Gate，不与 docked layout 混做。

前提：R0-R7 稳定，Application/backend capability 和错误路径满足
`editor-window-hosts.md`。届时才允许把正式 Editor 的 MultiViewport policy 从 Disabled 改为 Required。

Session 仍只保存产品 floating root；Window Host Adapter 只物化 native window，不保存第二份 topology。

## 5. 测试合同

至少覆盖：

- Registry freeze 和 StableKey singleton；
- Binary tree 全部结构不变量；
- Tab move/merge/reorder、Split、hide/show、normalize；
- Scene Policy 的合法/非法 target scope；
- size/depth/self-nesting；
- exact preview = committed geometry；
- stale revision 和每个失败点不修改 Accepted；
- layout.v1 round-trip、unknown version、corrupt tree、missing key；
- 正式路径无旧 owner/native topology；
- Provider failure 的整帧错误传播。

不得把 lab、backend capability 或只构造 pure helper 当成正式产品验收。

## 6. 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_editor
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "editor.*workspace|editor.*pane|editor.*product"
python tools/check_include_boundaries.py
git diff --check
```

改动 architecture front matter 时再运行：

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
python -m pytest tools/archmap/tests -q
```

## 7. 提交切片

推荐逻辑提交：

1. `docs(editor): establish workspace v1 architecture authority`
2. `test(editor): lock workspace v1 architecture boundaries`
3. `refactor(editor): simplify frozen pane registry`
4. `feat(editor): add binary workspace state and policy`
5. `feat(editor): add workspace session and immediate dock view`
6. `refactor(editor): cut over workspace v1 and remove legacy dock runtime`
7. 后续交互按一个可见行为一个提交。

第 6 个提交必须原子完成新正式路径与旧路径删除。失败时用 Git 整体 revert/reset 该开发批，不在 runtime
加入 fallback。

## 8. Stop 条件

出现以下任一情况立即停下修正架构或计划：

- 新 state header 需要包含 DGUI/native topology 类型；
- Layout Core 开始判断具体 Pane 名称或 category；
- Pane Descriptor 开始保存默认节点、Region 或恢复位置；
- Preview 和 Commit 需要分别求解；
- 为了保留旧文件而增加 adapter、migrator、dual path 或 feature flag；
- ProductSurface、Composer、Persistence 或 Window Host 开始保存第二份 topology；
- M4 前需要启用正式 MultiViewport 才能证明 docked 功能。
