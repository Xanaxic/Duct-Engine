---
id: editor-workspace-runtime
layer: 12
title: Editor Workspace Runtime
status: planned
path: editor-app/app/workspace/
group: tools
cmake_targets: []
depends_on: [core, editor-framework, editor-widgets, dgui, ui-runtime]
depends_on_planned: [editor-window-hosts]
standards:
  layer-discipline: n/a
  result-error-handling: n/a
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L12: Editor Workspace Runtime

## 文档状态

本文是 **planned 目标架构**，不是当前实现说明。产品交互以
`docs/plans/editor-workspace-product-logic-plan.md` 为准。本文定义所有权、数据模型、事务、
接口和持久化。上一版固定 Region / LayoutOwner cutover 已中止。

当前代码是 EW-02A：`EditorSceneWorkspaceDocking` 持有三 Region DGUI Host，并可被 native
topology 反写。替换时删除该路径，不包兼容层。

## 职责

app-private Scene Workspace 布局运行时。它拥有：

1. 普通 Pane 的启动期登记与冻结快照；
2. 主窗口可见布局树、浮动布局树、隐藏恢复、Tool Station 吸附状态；
3. Scene 工作区停靠规矩（产品约束，不是树的合法形状）；
4. 布局命令的原子提交；
5. 用户本地布局文件；
6. 把已接受布局投影成矩形，交给 composer / DGUI 绘制。

不拥有：Pane 业务数据、Scene/Document/Command、Application 窗口与 GPU、多 Workspace。

## 依赖

- `core`：`Result`、错误、原子写文件。
- `editor-framework`：不拥有布局。本模块不接收 menu/command/document 所有权。
- `dgui` / `editor-widgets` / `ui-runtime`：绘制与命中。`DguiDockRuntime` 不是产品拓扑 owner。
- `editor-window-hosts`（planned）：系统浮窗。布局模型可表达浮着的树；第一期不创建 native 浮窗。

## 目标路径

```text
启动
  EditorPaneRegistry::RegisterPane(provider)
  FrozenEditorPaneRegistry = Freeze()
  EditorWorkspaceSession::LoadOrDefault(frozen, project)

每帧
  EditorProductSurface::Draw
    -> session.Snapshot()
    -> SolveEditorWorkspaceGeometry(snapshot, workspaceRect)
    -> ComposeEditorSceneWorkspace(solved rects, providers)
    -> DGUI draw / hit-test
  EditorProductSurface::Commit
    -> session.Apply(command) | UpdateDrag | CommitDrag

DGUI 只返回 pointer / focus / content rect。
不得把 native DockNode / Tab 成员写回 session。
```

## 所有权

| 状态 | Owner |
|---|---|
| Pane 身份、能力、尺寸、Draw/Availability | `FrozenEditorPaneRegistry` |
| 已接受布局树、吸附件、底边收起、隐藏恢复、revision、dirty | `EditorWorkspaceSession` |
| Scene 停靠是否合法 | `EvaluateSceneWorkspacePolicy`（纯函数） |
| 矩形 | `SolveEditorWorkspaceGeometry`（纯函数） |
| 默认树怎么长 | `BuildDefaultSceneWorkspaceLayout`（Scene 产品函数） |
| Tab / splitter 像素与命中 | DGUI |
| native Window / swapchain / retirement | Application / backend |
| Pane 内容（Hierarchy 树、Inspector 属性、Console 日志） | 各 Pane 的 domain owner |

Session 是唯一可变布局权威。Composer、DGUI、persistence codec 不保存第二份拓扑。

## 数据模型

命名空间 `duct::editor`。下列类型是合同，不是当前代码。

### Pane 登记

```cpp
enum class EditorPaneCategory : std::uint8_t { Utility, Panel };

struct EditorPaneDockCapabilities {
    bool canClose = true;
    bool canTab = true;
    bool canSplit = true;
    bool canFloat = false;
};

struct EditorPaneSizeContract {
    float2 ideal{};
    float2 usableMinimum{};
    float2 emergencyMinimum{};
};

struct EditorPaneRegistration {
    EditorPaneStableKey stableKey;
    std::string title;
    ui_theme::EditorIconRole icon;
    EditorPaneCategory category;
    EditorPaneDockCapabilities capabilities;
    EditorPaneSizeContract sizeContract;
    bool inDefaultLayout = true;
    std::unique_ptr<IEditorPaneProvider> provider;
};
```

- `stableKey` 是持久身份。禁止持久化显示名、enum ordinal、TypeId、hash。
- `EditorPaneTypeId` 仅进程内，Freeze 时分配，不落盘。
- Viewport 不登记。Tool Station 不登记。Inspector 内部扩展不登记。
- 内建与插件同一 `RegisterPane`。`inDefaultLayout == false` 的 Pane 默认隐藏，不进默认树。
- 种类只有 Utility / Panel。第三种行为用 `capabilities`，不新增 category。

### 布局树

```cpp
enum class EditorWorkspaceSplitAxis : std::uint8_t { Horizontal, Vertical };
enum class EditorWorkspaceNodeRole : std::uint8_t { None, Center };

struct EditorWorkspaceViewportLeaf {
    EditorPaneInstanceId pane;
};

struct EditorWorkspacePaneGroup {
    EditorPaneCategory category;
    std::vector<EditorPaneInstanceId> panes; // 1..N
    EditorPaneInstanceId activePane;
};

struct EditorWorkspaceSplit {
    EditorWorkspaceSplitAxis axis;
    std::vector<EditorWorkspaceLayoutNodeId> children; // 2..N
    std::vector<float> weights;                        // 与 children 等长，有限正值
};

using EditorWorkspaceNodeContent =
    std::variant<EditorWorkspaceViewportLeaf, EditorWorkspacePaneGroup, EditorWorkspaceSplit>;

struct EditorWorkspaceLayoutNode {
    EditorWorkspaceLayoutNodeId id;
    EditorWorkspaceNodeRole role = EditorWorkspaceNodeRole::None;
    EditorWorkspaceNodeContent content;
};

struct EditorWorkspaceLayout {
    EditorWorkspaceLayoutNodeId primaryRoot;
    std::vector<EditorFloatingHost> floating;
    std::vector<EditorWorkspaceLayoutNode> nodes; // 主窗口与浮窗共用节点池
};
```

树节点只有三种：`ViewportLeaf`、`PaneGroup`、`Split`。

没有 `Documents` / `Panels` / `Utilities` Region，没有 `MainWorkArea` / `BottomRegion` 节点类型。
PRD 里的「主工作区」是某个节点上的 `role == Center`，由 Scene 默认布局打标，供规矩和几何使用。
内核把 `Center` 当不透明标签，不解释。

普通 Pane 只存在于 `PaneGroup`。Docked 单 Pane 仍是长度为 1 的 Group；是否画成单 Tab 是绘制问题。
Viewport 永远是 `ViewportLeaf`，不能进 Group。

### 吸附件、底边、隐藏、浮窗

```cpp
enum class EditorToolStationPlacement : std::uint8_t {
    DockLeft, DockRight, Floating, Hidden
};

struct EditorToolStationState {
    EditorToolStationPlacement placement = EditorToolStationPlacement::DockLeft;
    bool deckOpen = true;
    std::optional<EditorPersistedWindowPlacement> savedFloatingGeometry;
};

struct EditorWorkspaceBottomStrip {
    EditorWorkspaceLayoutNodeId node;
    bool collapsed = false;
    float lastExpandedExtentLogical = 0.0F;
};

struct EditorFloatingHost {
    EditorFloatingHostId id;
    EditorWorkspaceLayoutNodeId root;
    EditorPersistedWindowPlacement savedGeometry;
    bool visible = true;
};

struct EditorPaneRecovery {
    EditorPaneStableKey stableKey;
    EditorPaneInstanceId pane;
    // 相对仍存在节点的关系：所在 Group 与 tab 下标，或所在 Split 的侧与 weight。
    // 不是一棵可绘制的树。
};

struct EditorWorkspaceState {
    EditorWorkspaceLayout layout;
    EditorToolStationState toolStation;
    std::optional<EditorWorkspaceBottomStrip> bottomStrip;
    std::vector<EditorPaneInstanceState> panes;
    std::vector<EditorPaneRecovery> hidden;
    std::uint64_t revision = 1;
    bool persistenceDirty = false;
};
```

- Tool Station 不在 `nodes` 里。它吸附在含 Viewport 的 `Center` 节点的左边或右边。
- `bottomStrip` 指向当前贴住主窗口底边的那棵子树。不是节点类型。子树被拖离底边后清空该字段。
- 隐藏 Pane 从所有 `PaneGroup` 删除，写入 `hidden`。可见树立即规范化。禁止在可见树留空 Group / 空 Split。
- `floating[].visible == false` 表示整窗隐藏；树仍在该 Host 的 root 下，供逐个恢复。第一期不创建
  native 窗口，visible 浮窗不得投影到屏幕。

### Pane 运行期实例

```cpp
struct EditorPaneInstanceState {
    EditorPaneInstanceId id;
    EditorPaneStableKey stableKey;
};
```

实例 id 是进程内句柄，布局树用它引用 Pane。落盘只写 `stableKey`。当前产品单实例：每个
`stableKey` 在 `panes` 中最多一条，且最多出现在一处可见位置或一条 `hidden` 记录。

## 三道检查，不要合成一个「合法布局」谓词

1. **结构规范化** `NormalizeEditorWorkspaceLayout`（内核，幂等）
   - 删除空 Group；Split 只剩 1 个 child 则折叠；同轴相邻 Split 拉平。
   - 不跨越 `primaryRoot` 与各 `floating.root`。
   - 不根据屏幕矩形猜测 Center / 底边。
2. **结构校验** `ValidateEditorWorkspaceLayout`（内核）
   - 无环、无共享子节点、无重复 node id。
   - 每个单实例 Pane 至多一处；Viewport 在 primary 恰好一次，不在浮窗。
   - Group 非空、category 与成员一致；Split 的 children/weights 合法。
   - `bottomStrip.node` 若有，必须是 primary 内节点。
3. **产品规矩** `EvaluateSceneWorkspacePolicy`（Scene，纯函数）
   - 读 category / capabilities / role / 底边位置，回答这次命令或拖放是否允许。
   - 不改树。拒绝混 Tab、顶边外层停靠、Tool Station 进 Group、Viewport 关闭等。

几何放不下（低于可用下限、超过深度上限）由几何求解在规矩之后拒绝，不进规范化。

## 事务

```text
accepted S, revision R
  clone candidate
  apply command or dock proposal
  Normalize
  Validate
  EvaluateSceneWorkspacePolicy
  SolveEditorWorkspaceGeometry（拖放预览与尺寸门）
  全部成功 → S' / R+1 / dirty
  任一步失败 → S 与 R 不变
```

`Apply` 失败对用户静默，写内部诊断。禁止半提交。写盘失败不回滚已接受的内存布局，保持
`persistenceDirty`。

Reset 调用 `BuildDefaultSceneWorkspaceLayout`，一次性替换整份 `EditorWorkspaceState` 的布局部分。
不得重建 Pane 内部 UI 状态。Hide/Show 禁止调用默认布局构造。

## 接口

`EditorWorkspaceSession` 独占 `EditorWorkspaceState`。

```cpp
class EditorWorkspaceSession {
public:
    static auto LoadOrDefault(const FrozenEditorPaneRegistry&,
                              const std::filesystem::path& layoutPath)
        -> Result<EditorWorkspaceSession>;

    auto Snapshot() const -> const EditorWorkspaceState&;
    auto Revision() const -> std::uint64_t;

    auto Apply(const EditorWorkspaceCommand&) -> Result<void>;

    auto BeginDrag(EditorWorkspaceDragPayload) -> Result<void>;
    auto UpdateDrag(pointer, solvedHits) -> Result<EditorWorkspaceDragPresentation>;
    auto CommitDrag() -> Result<void>;
    auto CancelDrag() -> Result<void>;

    auto SaveIfDirty(const std::filesystem::path&) -> Result<void>;
};
```

`EditorWorkspaceCommand` 至少包括：`ShowPane`、`HidePane`、`ActivatePane`、`MovePaneToDefault`、
`ResetLayout`、`ResizeSplit`、`SetBottomCollapsed`、`SetToolStationDeckOpen`、
`SetToolStationPlacement`。

拖放目标由内核表示为 `(nodeId, operation)`。Scene 规矩把 PRD 的叶子 / 主工作区 / Workspace
映射到 nodeId：叶子 = 命中节点，主工作区 = 带 `Center` 的祖先，Workspace = `primaryRoot`。
不合法目标不进入 `DragPresentation`。Preview 矩形必须来自即将提交的同一份 solved geometry。

## 几何

`SolveEditorWorkspaceGeometry(state, workspaceRect, uiScale)`：

1. 在 `workspaceRect` 内按 Split 权重铺 `primaryRoot`。
2. `bottomStrip.collapsed` 时，把该节点高度改为恢复条高度，余量给同轴兄弟。
3. 在 Viewport 叶子矩形的左或右侧切出 Tool Station 带宽（Rail 40，Deck 展开另加）。切下的宽度只
   来自 Viewport 矩形，不移动 Center 外的 Panel 子树。
4. 若 `bottomStrip` 与 Viewport 同属 `Center`，底边矩形应覆盖 Tool Station + Viewport 的宽度，
   不延伸到 Center 外的 Panel 列。
5. Tool Station / 固定 chrome 宽度不参与 Split 比例。用户比例在紧急下限锁住时只临时偏离，不写回
   weights。

输出：每个 node 的矩形、splitter 矩形、accessory 矩形、可选底边恢复条矩形。Composer 只消费这份
输出。投影分块按矩形产生，不按 Pane category 固定成三 Host。

## 持久化

单文件、单版本。按用户、按项目存在本地，不进项目资产。

保存：`schemaVersion`、primary 树、各 floating 的 root 与 `savedGeometry`、Tab 顺序与 active、
Split 权重、节点 `role`、`toolStation`、`bottomStrip`、`hidden`、Pane `stableKey` 与 open/hidden
事实。

禁止保存：DGUI / ImGui / native id、DockNode、ini、blob、Region、运行期 TypeId、adapted geometry、
presentation resource。

读盘：版本不等于当前常量 → 保留原文件，warning，`BuildDefaultSceneWorkspaceLayout`。
缺 Pane：该 Pane 进 `hidden` 或丢弃可见引用后规范化，不整表 Reset。
规范化后无 primary root、或单实例冲突无法判定：整表默认布局，原文件仍保留。

不读当前 EW-02A 文件。落地后用户本地旧布局作废。

## 模块划分

| 单位 | 职责 |
|---|---|
| `editor_pane_registry.*` | 登记 / Freeze / 按 stableKey 解析 provider 与合同 |
| `editor_workspace_layout.*` | 树类型、Normalize、Validate |
| `editor_scene_workspace_policy.*` | Scene PRD 规矩 |
| `editor_workspace_geometry.*` | 矩形求解 |
| `editor_scene_workspace_defaults.*` | 默认树：Viewport + Center(Viewport/Utilities) + 右侧 Panel Split |
| `editor_workspace_session.*` | 已接受状态、Apply、Drag、LoadOrDefault、SaveIfDirty |
| `editor_workspace_persistence.*` | 当前 schema 编解码；旧版本拒绝 |
| `editor_scene_workspace_composer.*` | 按 solved rect 画 Pane / Tool Station |
| `editor_product_surface.*` | 把 intent 变成 `Apply` / Drag |

删除：`editor_dock_region.h`、`editor_workspace_presets.*`、`editor_workspace_shell_layout.*`、
`editor_scene_workspace_docking.*` 作为拓扑 owner、`editor_workspace_runtime.*`（Workspace Tab Host）、
`editor_workspace_host_reducer.*`、`editor_workspace_drag_transaction.*`。

`editor_window_host_runtime.*` 第一期不接入产品路径。

## 不变量

- 可变布局状态只有一份，在 Session。
- 普通 Pane 身份来自 Frozen Registry；Viewport / Tool Station 不在 Registry。
- 树节点只有 ViewportLeaf / PaneGroup / Split。
- 产品约束只出现在 Scene policy 与默认布局构造，不出现在 Normalize。
- DGUI 不能成为 Tab 成员的来源。
- Hide 不调用默认布局构造。
- 磁盘只有一版 schema；失败不迁、不双读。

## 设计决策

| 决策 | 选择 | 原因 |
|---|---|---|
| 产品约束放哪 | Scene policy + 默认构造，不放进 variant | 插件与未来工作区换规矩时不必改存储形状 |
| 主工作区 | 节点 `role=Center`，不是独立节点类型 | 拖放范围需要稳定祖先，又不能恢复成 Region |
| Tool Station | Session 字段，树外吸附件 | 禁止与普通 Pane 并 Tab / Split |
| 底栏收起 | `bottomStrip` 指向现有节点 | 收起是边的能力，不是第三种节点 |
| 旧布局 | 拒绝 | 产品初期迁徙通道会变成永久双栈 |
| 浮窗 | 模型先有树；native 后接 | `editor-window-hosts` 尚未进入正式 Editor |

## 明确不做

- 运行期 Register/Unregister、插件 ABI、第二张 Pane 表
- 多 Workspace、跨工作区拖 Pane、Workspace 顶层 Tab Host
- 自研第二套 dock 绘制器或第二套 native Window owner
- 旧 Region / blob / docking owner 的运行时回退路径
- 第一期正式 MultiViewport

## 验证

替换完成后，自动测试至少锁定：默认树形状与 `Center` 标记；Normalize 幂等；policy 拒绝混 Tab 与
顶边外层；Hide 后树不含该 Pane 且不是默认树重建；旧 schema 拒绝；snapshot 在 Apply 失败后逐字段
不变。用户可见变化走正式 `duct_editor` 人工验收。
