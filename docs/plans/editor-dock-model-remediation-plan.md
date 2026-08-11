# Editor Dock 系统重整执行方案

> 状态：可执行  
> 目标分支：`codex/editor-ui-preview`  
> 规划基线：`c40d2e607be73b5e035b7c7b6deda7e5c09d5f7f`  
> 建议落盘位置：`docs/plans/editor-dock-model-remediation-plan.md`  
> 本文应**替换**该文件现有内容，不要在 `docs/plans/` 再新建第二份同类计划。

---

## 0. Agent 执行指令

开始编码前，依次阅读：

1. `CLAUDE.md`
2. `AGENTS.md`
3. `docs/architecture/CODEBASE_REALITY.md`
4. `docs/architecture/04-editor/dgui.md`
5. `docs/architecture/04-editor/editor-workspace-runtime.md`
6. `docs/architecture/04-editor/editor-widgets.md`
7. `docs/engineering/agent-coding-guidelines.md`
8. `docs/engineering/project-coding-overrides.md`
9. 本计划

然后执行：

```powershell
git status --short
git rev-parse HEAD
```

若工作区存在与本任务无关的未提交修改，停止并报告，不得覆盖、清理或顺手吸收。

本任务不是“再修一个 dock bug”，而是收口 dock 的产品模型、尺寸所有权和代码目录。禁止：

- 继续给 Dear ImGui splitter 打补丁；
- 拦截或伪造 native drag payload；
- 猜 `ImGuiDockNode` / splitter ID；
- 增加新的 `Transitioning`、fallback、clamp 层掩盖合同冲突；
- 保留旧字段、旧节点、旧 wrapper 作为“以后再删”的兼容桥；
- 为了快速通过测试复制一份布局公式到测试；
- 在 `editor_product_surface.cpp` 里继续堆积新的 dock 状态机；
- 把 multi-window、Tool Host 或 Workspace Host rollout 混入本任务。

每个批次结束必须能正常启动正式 Editor Scene 路径。B3 是一次原子架构切换，B3 内部允许多个本地提交，但在 B3 全部完成前不视为可合并检查点。

---

## 1. 目标

完成后，Duct Editor 的布局模型固定为：

```text
Editor Window
├─ Product Chrome
│  ├─ Title/Menu
│  ├─ Global Toolbar
│  └─ Context Toolbar
├─ Workspace Shell                         产品拥有外层几何
│  ├─ Left Work Area
│  │  ├─ Main
│  │  │  ├─ Tool Rail                      固定区域，不是 Pane
│  │  │  └─ Documents Dock Region          独立 DGUI Dock Host
│  │  └─ Utilities Dock Region             独立 DGUI Dock Host
│  └─ Panels Dock Region                   独立 DGUI Dock Host，全高
└─ Status Bar
```

核心结果：

1. Toolbox/Tool Rail 不再属于 dock tree，也不再是 `EditorPaneKind`。
2. Document、Panel、Utility 使用三个独立 dock host，互相不能 native docking。
3. 外层 Rail、右侧全高 Panels 宽度、左侧底部 Utilities 高度由产品 Workspace Shell 唯一拥有。
4. pane catalog 不再拥有 dock minimum/maximum。
5. DGUI 不再修改 Dear ImGui splitter 算法，也不再向 docked window 注入 size constraints。
6. 任意有限、非反转 rect 都是合法 UI 输入；空间不足只能降级、裁剪、滚动或留空，不能返回 `InvalidData`。
7. `editor_product_surface.cpp` 退回 composition root，不再内嵌 dock runtime、preset、restore 和几何求解。
8. 持久化升级到 schema v2；v1 有显式迁移，旧 native blob 因 host 边界改变而明确丢弃并记录 diagnostic。

---

## 2. 非目标

本计划不做：

- OS 级 multiple windows；
- Pane detach 后创建 Tool Host；
- Workspace tab detach；
- Editor 视觉重做；
- Materials/Animation/Profiler 真实业务接线；
- 新 Console service；
- Asset Browser 功能扩张；
- 自研完整 docking state machine；
- Dear ImGui 版本升级；
- 通用 UI widget 大扩张。

当前 built-in pane 在本批结束时 `canFloat = false`。未来 Tool Host 正式接通后，再通过独立计划开放浮动；不能让 raw floating 先于产品 host 生命周期进入默认路径。

---

## 3. 当前根因

### 3.1 Toolbox 被建模成普通 Pane

当前 `EditorPaneKind::Toolbox` 与 Viewport、Hierarchy、Inspector、Asset Browser、Console、Output Log 进入同一个 catalog、pane runtime 和 dock tree。

这会制造错误状态：

- Toolbox 变成 Hierarchy tab；
- Toolbox 被拖到 Viewport 上方；
- Bottom 变高时连带压缩 Toolbox 高度；
- Tool Rail 需要特殊 tab、特殊固定宽度、特殊 icon-only 行为；
- Context Deck 展开状态同时存在于 pane state 与 Scene UI state。

这不是一个 bug，而是类型模型错误。

### 3.2 空间不足被当成数据损坏

`DuctToolRail` 当前在 item 与辅助按钮重叠时返回 `InvalidData`，错误一路冒泡到整帧 UI recovery。

Dock 几何是用户和窗口尺寸共同决定的。用户可达的有限几何不能被定义为非法数据。

### 3.3 尺寸存在多重 owner

当前同一尺寸同时由以下位置决定：

- pane catalog minimum/preferred/maximum；
- pane topology constraints；
- semantic node axis override；
- leaf 聚合；
- split solver；
- orthogonal ancestor override；
- DGUI `SizeRef` clamp；
- Dear ImGui overlay patch。

最终必须只剩：

| 尺寸 | 唯一 owner |
|---|---|
| Tool Rail 宽度 | Workspace Shell |
| Panels Region 宽度 | Workspace Shell |
| Utilities Region 高度 | Workspace Shell |
| Region 内 tab/split 几何 | 对应 `DguiDockRuntime` host |
| Pane 内容内部降级 | pane-local surface/widget |
| OS 辅助窗口 minimum | 未来 Window Host / platform |

---

## 4. 最终硬不变量

### 4.1 类型与停靠

1. `Toolbox` 不得出现在：
   - `EditorPaneKind`
   - `EditorPaneCatalog`
   - `EditorPaneInstanceState`
   - `DguiDockTopologySnapshot`
   - workspace layout pane records
   - native dock tab
2. 每个 pane definition 恰好属于一个 `EditorDockRegion`：
   - `Documents`
   - `Panels`
   - `Utilities`
3. 一个 pane 在 primary workspace 中只能提交到其 region 对应的 dock host。
4. 跨 region native drag 不显示合法落点，也不能产生 topology commit。
5. primary workspace built-in pane 本批 `canFloat=false`：Documents/Panels 允许 native tab extraction
   作为同 host 重组的拖拽瞬态，但产品不得提交最终 raw-floating topology。
6. Documents host 永远存在；没有 document pane 时保留空的 persistent document leaf。
7. Utilities host 默认只允许 tab/reorder，不允许用户创建 split。
8. Panels host 禁止 native free split，只允许 native tab-bar regroup 与 `上方 / 下方` 两种 constrained
   delivery；不得产生左右、递归或额外 leaf 组合，也不能影响 Documents 或 Utilities 的外层 rect。
9. 同一个 native pane window 每帧只能提交一次，且 host identity 不能在 draw 中途改变。

### 4.2 几何

1. 任意有限、非反转 host rect 必须得到确定性布局结果。
2. 输出 rect：
   - 坐标有限；
   - 宽高非负；
   - 不越过 workspace rect；
   - region 之间不重叠，splitter rect 除外。
3. 外层先水平切分 `Left Work Area | Panels`；Panels 覆盖完整 workspace 高度。
4. `Left Work Area` 再垂直切分 `Main | Utilities`；Utilities 覆盖 Tool Rail 与 Documents 下方，但绝不进入 Panels 下方。
5. `Main` 最后水平切分 `Tool Rail | Documents`；Utilities 收起后二者向下补满。
6. 仅 NaN、Inf、反转 rect、非法 scale、非法枚举等程序错误返回 `Err`。
7. “空间不够”“低于软下限”“文本放不下”不得返回 `Err`。
8. 用户偏好 extent 使用 100% UI Scale 下的 logical units 持久化；解析时乘当前 user scale。
9. 窗口暂时变小不能改写持久偏好值。只有用户真正拖 splitter 或点击折叠时才提交状态。
10. `DguiDockPanePresentationState::Transitioning` 只表示 native window/viewport/DPI/topology 尚未 materialize；不得再表达“尺寸小于 minimum”。
11. 用户拖 Panels 外层 splitter 时实时停在 `120` logical px；窗口被动缩小仍允许欠尺寸。该 interaction
    floor 不是 pane catalog minimum，也不得触发 release 回弹或 `InvalidData`。

### 4.3 状态与事务

1. `contextDeckOpen` 只有一个 owner。
2. `utilityOpen` 只有一个 owner。
3. `panelWidthLogical`、`utilityHeightLogical` 只有一个 owner。
4. draw 只产生 intents；不得在 draw 中直接改 live pane/container ownership。
5. topology capture 失败时保留上一份稳定 snapshot；不得写半成品。
6. persistence migration、restore、preset fallback 必须有明确 diagnostic，禁止 silent fallback。

---

## 5. 目标数据模型

### 5.1 新增 `EditorDockRegion`

新文件：

```text
editor-app/app/workspace/editor_dock_region.h
```

定义：

```cpp
enum class EditorDockRegion : std::uint8_t {
    Documents,
    Panels,
    Utilities,
};
```

本批不要引入 `allowedRegions` mask。每个 pane 只有一个 region，刻意限制组合空间。未来需要跨 region 移动时，必须通过显式产品事务扩张合同，而不是提前塞一个无人约束的 bitmask。

### 5.2 `EditorPaneDefinition`

保留：

- `kind`
- `stableName`
- `title`
- `icon`
- `multiplicity`
- `canClose`
- `canFloat`
- `presetPlacements`
- `returnAnchorPolicy`

新增：

```cpp
EditorDockRegion region;
```

删除：

- `canDock`：有 region 就是可 dock；
- `minimumExtent`
- `preferredExtent`
- `maximumExtent`
- `EditorPaneExtent`
- `EditorPaneMaximumExtent`
- `kDefaultEditorPaneMinimumExtent`

当前 built-in 映射：

| Pane | Region | canFloat |
|---|---|---:|
| SceneViewport | Documents | false |
| Hierarchy | Panels | false |
| Inspector | Panels | false |
| AssetBrowser | Utilities | false |
| Console | Utilities | false |
| OutputLog | Utilities | false |
| MaterialGraph / MaterialPreview | Documents | false |
| MaterialParameters / NodeInspector | Panels | false |
| MaterialAssetPicker | Utilities | false |
| RigPreview / Timeline / CurveEditor | Documents | false |
| TrackList / KeyInspector | Panels | false |
| FrameGraph / ThreadTimeline | Documents | false |
| Hotspots / FrameInspector | Panels | false |

### 5.3 Workspace region records

将 `EditorWorkspaceRecord` 的单一：

```cpp
dockHost
dockHostStableId
presetId
```

替换为：

```cpp
struct EditorWorkspaceDockRegionRecord {
    EditorDockRegion region;
    dgui::DguiDockHostId dockHost;
    std::string dockHostStableId;
    std::string presetId;
};

std::vector<EditorWorkspaceDockRegionRecord> dockRegions;
```

验证规则：

- 每个 workspace 必须恰好有 Documents、Panels、Utilities 三条；
- region 不重复；
- host ID 和 stable ID 全局唯一；
- pane 的 `dockHost` 必须等于其 definition region 对应的 host；
- return anchor 必须处于同一 region。

### 5.4 Workspace Shell 状态

在 `editor_workspace_model.h` 定义：

```cpp
struct EditorWorkspaceShellState {
    bool contextDeckOpen = true;
    bool utilitiesOpen = true;
    float panelWidthLogical = 334.0F;
    float utilityHeightLogical = 420.0F;
};
```

需要区分持久状态与拖拽瞬态：

```cpp
enum class EditorWorkspaceShellSplitter : std::uint8_t {
    None,
    Panels,
    Utilities,
};

struct EditorWorkspaceShellInteractionState {
    EditorWorkspaceShellSplitter activeSplitter = EditorWorkspaceShellSplitter::None;
};
```

`EditorWorkspaceShellInteractionState` 不持久化。

删除：

- `EditorPaneInstanceState::toolboxContextDeckExpanded`
- `EditorPaneRuntime::SetToolboxContextDeckExpanded`
- `EditorSetPanePreferredExtentEffect`
- `ProductDockState::rememberedWorkTrayHeight`
- 任何第二份 `contextDeckOpen` / `workTrayOpen` 镜像状态

### 5.5 Return anchor

`EditorDockReturnAnchor` 新增：

```cpp
EditorDockRegion region;
```

所有 anchor capture/resolve 必须校验：

- anchor region == pane definition region；
- anchor node 属于该 region host topology；
- 不允许跨 host 恢复。

v1 migration 不猜旧 anchor 的新 region，统一清空并使用 deterministic preset，同时记录 diagnostic。

---

## 6. Workspace Shell 纯布局

新增：

```text
editor-app/app/workspace/editor_workspace_shell_layout.h
editor-app/app/workspace/editor_workspace_shell_layout.cpp
```

该模块只做纯几何，不绘制、不读 native UI、不操作 pane runtime。

建议合同：

```cpp
struct EditorWorkspaceShellPolicy {
    float compactRailWidthLogical = 40.0F;
    float expandedRailWidthLogical = 263.0F;
    float panelDefaultWidthLogical = 334.0F;
    float panelMaximumWidthLogical = 520.0F;
    float panelMaximumHostShare = 0.45F;
    float utilityDefaultHeightLogical = 420.0F;
    float utilityMaximumHeightLogical = 560.0F;
    float utilityMaximumHostShare = 0.45F;
    float splitterThicknessLogical = 4.0F;
};

struct EditorWorkspaceShellLayoutRequest {
    dgui::DguiRect rect;
    EditorWorkspaceShellPolicy policy;
    EditorWorkspaceShellState state;
    float uiScale = 1.0F;
    bool hasPanelPanes = true;
    bool hasUtilityPanes = true;
    float collapsedUtilityHeight = 0.0F;
};

struct EditorWorkspaceShellLayout {
    dgui::DguiRect toolRail;
    dgui::DguiRect documents;
    dgui::DguiRect panels;
    dgui::DguiRect utilities;
    dgui::DguiRect panelSplitter;
    dgui::DguiRect utilitySplitter;
};
```

算法要求：

1. 验证输入有限且 rect 非反转。
2. 将持久 logical extent 乘 `uiScale`。
3. Panels：
   - 没有 open panel pane 时宽度为 0；
   - maximum = `min(520 * scale, workspaceWidth * 0.45)`；
   - effective = clamp(requested, 0, maximum)；
   - 从完整 workspace 右侧占据全高，`Left Work Area` 获得剩余宽度。
4. Utilities：
   - 没有 open utility pane时高度为 0；
   - collapsed 时使用 `collapsedUtilityHeight`；
   - open 时 maximum = `min(560 * scale, bodyHeight * 0.45)`；
   - effective = clamp(requested, collapsedHeight, maximum)；
   - 只在 `Left Work Area` 底部占据高度，Main 获得剩余高度。
5. Rail：
   - requested width = compact/expanded；
   - effective width = `min(requested, leftWorkAreaWidth)`；
   - 只占 Main 高度，Documents 获得 Main 的剩余宽度；
   - 不改写 `contextDeckOpen`。
6. 所有减法都使用显式 non-negative clamp。
7. 极小 rect 可得到空 Documents/Panels/Utilities rect，但不得失败。
8. panel splitter 覆盖完整 workspace 高度；utility splitter 只覆盖 `Left Work Area` 宽度。
9. splitter 只在相邻两侧都有有效空间时 materialize。
10. 同一输入必须得到 bitwise-deterministic 输出。

不要在这里使用 pane minimum，也不要调用 DGUI dock constraint solver。

---

## 7. 代码目录与 owner

### 7.1 从 `editor_product_surface.cpp` 抽出真实 owner

新增：

```text
editor-app/app/workspace/editor_scene_workspace_docking.h
editor-app/app/workspace/editor_scene_workspace_docking.cpp
```

职责：

- built-in pane catalog；
- pane runtime；
- 三个 region 的 host identity、topology、revision、preset/restore；
- region pane enumeration；
- topology observe；
- pane close/reopen；
- layout capture/restore；
- region 与 pane policy validation。

不得负责：

- draw；
- palette/style；
- domain projection；
- OS window；
- file IO；
- menu/chrome。

内部用固定 `std::array<RegionState, 3>`，不要为三个固定 region 使用 `unordered_map`。

建议私有结构：

```cpp
struct RegionState {
    EditorDockRegion region;
    dgui::DguiDockHostId host;
    std::string stableId;
    std::optional<dgui::DguiDockTopologySnapshot> topology;
    std::uint64_t topologyRevision = 1;
    bool presetDirty = true;
};
```

### 7.2 Scene composition

新增目录与文件：

```text
editor-app/app/product/composition/editor_scene_workspace_composer.h
editor-app/app/product/composition/editor_scene_workspace_composer.cpp
```

职责：

- 解析 Workspace Shell layout；
- 绘制固定 Tool Rail；
- 顺序 Begin/End 三个 DGUI host；
- 根据 region 枚举 pane 并调用 pane-local surfaces；
- 收集 intents/topology；
- 绘制 Utilities tab-well accessory；
- 不保存长期状态。

`editor_product_surface.cpp` 最终只保留：

- 顶层 chrome/layout；
- projection/context 构造；
- 调用 composer；
- final frame intent/commit glue。

以下内容必须从 `editor_product_surface.cpp` 消失：

- `ProductDocking` nested class；
- preset construction；
- topology observe/capture/restore 算法；
- Work Tray topology resize；
- Toolbox dock width revision；
- region pane循环的详细实现。

### 7.3 Toolbox 命名清理

重命名：

```text
engine/ui/editor_surfaces/editor_toolbox_pane_surface.h
engine/ui/editor_surfaces/editor_toolbox_pane_surface.cpp
```

为：

```text
engine/ui/editor_surfaces/editor_toolbox_surface.h
engine/ui/editor_surfaces/editor_toolbox_surface.cpp
```

同步重命名：

- `EditorToolboxPaneDesc` -> `EditorToolboxSurfaceDesc`
- `EditorToolboxPaneResult` -> `EditorToolboxSurfaceResult`
- `DrawEditorToolboxPane` -> `DrawEditorToolbox`

不要保留旧别名或 forwarding wrapper。

---

## 8. DGUI 最终合同

### 8.1 Host compatibility domain

每个 `DguiDockHost` 是一个 native docking compatibility domain。

在 `NativeHostRecord` 保存 `ImGuiWindowClass`：

- `ClassId = nativeDockspace`；
- `DockingAllowUnclassed = false`。

`BeginHost`：

- `DockSpace(..., &windowClass)`。

`BeginPane`：

- 在 `ImGui::Begin()` 前调用 `SetNextWindowClass(&host.windowClass)`。

结果：

- Documents pane 不能落进 Panels/Utilities host；
- Panels pane 不能落进 Documents/Utilities host；
- Utilities pane 不能落进 Documents/Panels host；
- 跨 host 隔离不拦 payload，不修改 native drag state machine。Panels 的上/下受约束目标由 DGUI private
  adapter 读取同 host native window payload并返回 Duct-owned intent；Tab regroup 继续由 native tab bar
  交付，native 类型不得越过 DGUI public boundary。

### 8.2 Host capability

增加 Duct-owned typed host capability，不把 native flags暴露到 public header：

```cpp
enum class DguiDockHostCapability : std::uint8_t {
    None = 0,
    UserSplit = 1U << 0U,
    NativeTabExtraction = 1U << 1U,
};
```

使用项目既有 typed flags 工具；若仓库没有，再在同一头文件提供最小、类型安全 bit operator。不要使用两个互不约束的裸 bool。

映射：

| Region | UserSplit | NativeTabExtraction | 产品接受 raw floating |
|---|---:|---:|---:|
| Documents | 是 | 是 | 否 |
| Panels | 否 | 是 | 否 |
| Utilities | 否 | 否 | 否 |

DGUI private 实现映射到公开 Dear ImGui flags：

- 无 `UserSplit` -> `ImGuiDockNodeFlags_NoDockingSplit`
- 无 `NativeTabExtraction` -> `ImGuiDockNodeFlags_NoUndocking`

`NativeTabExtraction` 只授权 Dear ImGui 在 drag 中把 tab 暂时抽离原 node；它与 pane catalog 的
`canFloat` 无关。Documents 继续使用 native same-host split；Panels 关闭 native free split，由 DGUI private
adapter 将 native window payload 映射为 `DguiDockPaneId`，只投影 up/down 两个 native-style target，并返回
`SplitBefore / SplitAfter` typed preview/delivery；Tab regroup 保留 Dear ImGui 原生 tab-bar preview/delivery。
adapter 不写 native topology、不伪造 payload，也不向 public header
泄漏 `ImGui*` 类型。跨 host 由 `ImGuiWindowClass::ClassId` 拒绝。若用户最终 drop 在 host 外，DGUI 报告
raw floating，产品 owner 在 native release settlement 结束后重放最后一份 accepted topology。

native node ID 只可在原 semantic node 与当前 native node 的 split/leaf 形状一致时作为 binding hint。Tab
regroup drag 期间，DGUI private runtime 必须锁存 source/target pane 与 semantic leaf；merge/collapse 复用
parent native ID 时，合并 leaf 继承稳定 target pane 的 semantic identity，禁止把旧 split/root semantic ID
重解释为 leaf。constrained target 的 interaction ID 同样基于 typed target pane，不基于可回收的 native
dock-node ID。

settled native capture 必须经过 DGUI topology-domain canonicalization：删除非 persistent 空 leaf、递归收折
单 child split，只保留产品 topology 明确声明的 persistent Documents leaf。canonical snapshot 先交产品
owner 验证/提交；DGUI 同时裁剪失效 binding，并在下一次 `BeginHost` 从产品提交的 semantic topology 延迟
rematerialize native tree。active drag 与 `rawFloating` 期间不得 canonicalize 或 rematerialize。

必须通过 native test 证明：

- tab reorder 仍可用；
- Documents 可从独立 leaf 抽出后使用 native same-host split/tab regroup；
- Panels constrained seam 只返回 SplitBefore/SplitAfter delivery，且不排入 native split request；native tab-bar
  regroup 由 topology capture 收敛为单 leaf；
- Panels 不出现 left/right/outer/recursive target；
- Utilities 不可创建 split；
- detached native dock-node root 被 capture 为 raw floating；
- raw floating 在产品 settlement 后回到 last accepted topology；
- typed pane 拖向不同 host class 无落点。

若 DGUI private adapter 不能把 native window payload 唯一映射到当前 typed host pane，或必须直接写 native
topology 才能交付上/下目标，停止；报告 Dear ImGui 实际限制和可选产品收窄方案。

`DguiDockHostDesc::splitResize` 只允许表达 host 内部指定轴的实时用户 splitter floor，使用 logical px 并
按 UI Scale 投影；host 被外部窗口缩小时仍可欠尺寸。禁止把它扩展成 pane minimum/preferred/maximum、
outer shell constraint 或持久化尺寸真相源。

### 8.3 Presentation state

`CapturePaneResult` 改为：

- `Hidden`：native Begin 不可见、tab 未选中或 window hidden；
- `Transitioning`：window/viewport/DPI/native binding 尚未 materialize；
- `Ready`：可见，viewport/DPI 合法，content rect 有限。

删除：

- `meetsMinimums`
- `kGeometryEpsilon`
- outer window size 与 catalog minimum 比较
- “尺寸不足 -> Transitioning”

有限的 0×N、N×0、0×0 content rect 可为 `Ready`，surface 自己 totalize。

---

## 9. 持久化 schema v2

### 9.1 类型

将公开的 `EditorWorkspaceLayoutDocumentV1` 替换为：

```cpp
struct EditorWorkspaceLayoutDocument {
    static constexpr std::uint32_t kSchemaVersion = 2;
    ...
};
```

不要继续把已升级类型命名为 `V1`。

旧 v1 DTO 与解析迁移放到 private 文件：

```text
editor-app/app/workspace/editor_workspace_persistence_v1.h
editor-app/app/workspace/editor_workspace_persistence_v1.cpp
```

它只负责：

- v1 decode；
- v1 validation；
- v1 -> v2 migration。

不得被其他模块 include。

### 9.2 v1 -> v2 迁移

固定算法：

1. 完整验证 v1 文档。
2. 为每个 workspace 创建 Documents/Panels/Utilities 三个 deterministic region host record。
3. 找到 Toolbox pane：
   - 不迁移为 pane；
   - 将 `toolboxContextDeckExpanded` 写入 workspace shell `contextDeckOpen`；
   - 若缺失，默认 `true` 并记录 diagnostic。
4. 其余 pane：
   - region 来自新 catalog；
   - primary workspace pane 重新绑定到对应 region host；
   - 清空旧 return anchor；
   - 保留 pane ID、stable ID、kind、open、active 等可表达产品状态。
5. v1 auxiliary Workspace/Tool host：
   - 本批不迁移其 native host 布局；
   - 将所属 pane/workspace确定性返回 primary host 的对应 region；
   - 记录 diagnostic；
   - 不猜原 native topology。
6. 所有 v1 native dock blobs：
   - 因单 host -> 三 host 边界不兼容，全部弃用；
   - 为 v2 region hosts 选择 deterministic preset；
   - 每个被弃用 blob 生成 diagnostic。
7. active pane 若是 Toolbox：
   - 优先 SceneViewport；
   - 否则第一个 open pane；
   - 否则空。
8. v2 serialize 后再次 deserialize，结果必须与 migrated document 等价。

写盘只写 v2；不继续输出 v1。

### 9.3 v2 validator

新增硬检查：

- 三个 region record 完整且唯一；
- region host ID/stable ID 唯一；
- pane host 与 catalog region 一致；
- anchor region 与 pane region 一致；
- native blob host 集合与所有 workspace region host、tool host 精确匹配；
- Toolbox kind/record 不可出现；
- shell extent 有限、正值；
- `contextDeckOpen`、`utilitiesOpen` 合法；
- active pane 属于存在且 open 的 pane。

---

## 10. 分批执行

## B1 — 让所有 dock-owned UI 对尺寸 total

### 修改目标

- `engine/ui/editor_widgets/duct_tool_rail.*`
- `engine/ui/editor_widgets/duct_pane_surface.*`
- `engine/ui/dgui/dgui_canvas.*`
- `engine/ui/dgui/dgui_dock_runtime.*`
- `engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.*`
- `engine/ui/editor_surfaces/editor_workspace_empty_surface.*`
- `engine/ui/editor_surfaces/editor_profiler_workspace_surface.*`
- `engine/ui/editor_surfaces/editor_animation_workspace_surface.*`
- 其他通过 `rg` 找到的“有限 rect 太小即 InvalidData”位置

### 实现

1. 增加 UTF-8 安全的 text elide primitive：
   - End elide；
   - Middle elide；
   - 返回 owning `std::string` + `elided`；
   - 不切断 UTF-8 code point；
   - 使用真实 font measure；
   - max width <= 0 返回空字符串，不报错。
2. `DuctToolRail` 改为：
   - `Full`
   - `Scrollable`
   - `Empty`
3. 主工具区域使用 clip scope；
4. auxiliary 固定在底部；
5. 主工具装不下时使用 surface-owned scroll offset，widget 输入旧 offset、结果返回 next offset；
6. 不允许 item rect 与 auxiliary rect 重叠；
7. 不可见 item 不创建 hit target；
8. `CapturePaneResult` 不再因 minimum 判定 `Transitioning`；
9. 所有 dock-owned surface：
   - clip；
   - elide；
   - scroll；
   - 逐级省略；
   - 空 rect 直接 `Ok`。

### 删除

- `DuctToolRail items do not fit without overlapping actions` 错误路径；
- 所有仅因有限空间不足产生的 `InvalidData`。

### 测试

- `duct_test_dgui`
- `duct_test_editor_surfaces`
- 对 Tool Rail 增加 1 px、辅助按钮刚好、item 刚好、超长列表、滚动边界测试；
- 对 elide 增加 ASCII、CJK、emoji/non-BMP、0 width、中部路径测试；
- 测试断言必须使用可诊断的 `EXPECT_EQ/NEAR`，不得 `EXPECT_TRUE(a == b)`。

### B1 完成门

- 将 Work Tray 拖到极限不再出现 Editor UI recovery；
- 任何有限 rect 不因“放不下”返回 Err；
- draw/hit target 不越出所属 rect；
- 正式 Scene 路径可启动交互。

---

## B2 — 抽离 ownership，不改行为

### 实现

1. 把 nested `ProductDocking` 移到 `editor_scene_workspace_docking.*`；
2. 把 Scene pane draw 循环移到 `product/composition/editor_scene_workspace_composer.*`；
3. `editor_product_surface.cpp` 通过窄接口调用；
4. 更新 `editor-app/app/CMakeLists.txt`；
5. 不改变 pane catalog、topology、持久化和视觉。

### B2 完成门

- 行为与 B1 完全一致；
- 无新的 compatibility wrapper；
- `editor_product_surface.cpp` 不再定义 dock runtime class；
- 全部现有 editor_app/dgui tests 通过。

---

## B3 — 原子切换到 Workspace Shell + 三 Region Host + schema v2

B3 是本任务核心，以下内容必须一起落地：

### B3.1 数据模型

- 新增 `EditorDockRegion`；
- catalog 增加 region；
- 删除 Toolbox kind；
- 删除 pane extents；
- shell state 单一 owner；
- anchor 增加 region；
- workspace record 改为三个 region host。

### B3.2 Product Shell

- 新增纯布局 resolver；
- Tool Rail 固定绘制，不进入 dock；
- product-owned panel/utility splitter；
- split preference 用 logical units；
- 极小空间 total。

### B3.3 Region Preset

将原全局 Scene topology 拆成：

```text
Documents Host:
  Documents persistent leaf

Panels Host:
  Root vertical split
  ├─ Hierarchy
  └─ Inspector

Utilities Host:
  AssetBrowser / Console / OutputLog tabs
```

删除：

- `scene_preset_nodes::Root`
- `WorkArea`
- `Main`
- `Bottom` 作为跨 region 节点
- `Toolbox`
- 任何跨 region split

为其他 workspace 同步 region metadata/preset，不得保留第二套“Toolbox 是 pane”的模型。

### B3.4 DGUI host 隔离

- host-specific `ImGuiWindowClass`；
- `DockingAllowUnclassed = false`；
- typed host capabilities；
- Documents/Panels 允许 extraction，但不接受永久 raw floating；
- Panels 禁 native free split；上/下使用 typed delivery，Tab 使用 native tab-bar delivery；
- Utilities 禁 user split。

### B3.5 Persistence v2

- v2 DTO；
- v1 private codec/migrator；
- old blob diagnostics；
- deterministic preset；
- shell state 持久化。

### B3 完成门

逐项手测：

- Toolbox 没有 tab，也不能拖；
- Toolbar 不可能停到 Viewport/Hierarchy；
- Hierarchy/Inspector 只能在 Panels host；
- Asset/Console/Output 只能在 Utilities host；
- Viewport 只能在 Documents host；
- 跨 host 拖动没有落点；
- Utilities 不能 split；
- Hierarchy/Inspector 只能在 Panels 内成 tab、上下 stack；左右与递归 split 无目标；
- drop 到 host 外只产生瞬态 raw floating，settlement 后自动回到最后稳定 topology；
- context deck 开合不触发 topology revision；
- utility 开合不修改 dock topology；
- Panels outer splitter 拖到右端时按住即停在 120 logical px，不在 release 回弹；窗口被动缩小不报错；
- Utilities outer splitter 极限拖动不报错；
- 保存、重启、恢复 v2；
- 载入 v1 有明确 migration diagnostic；
- Scene 正式路径可用。

---

## B4 — 删除旧 constraint 系统与 Dear ImGui patch

### 删除 DGUI constraint 模型

删除文件：

```text
engine/ui/dgui/dgui_dock_constraints.h
engine/ui/dgui/dgui_dock_constraints.cpp
```

从 public model 删除：

- `DguiDockExtentLimits`
- `DguiDockPaneSizeConstraints`
- `DguiDockNodeSizeConstraints`
- pane/node `sizeConstraints`
- `ResolveDguiDockLeafSizeConstraints`
- `ResolveDguiDockTopologySplitConstraints`
- `ResolveDguiDockSplitExtents`
- `ValidateDguiDockPaneSizeConstraints`
- `ValidateDguiDockNodeSizeConstraints`

从 runtime 删除：

- `ResolveNativePaneSizeConstraints`
- `NativeDockSplitBounds`
- `ResolveNativeDockSplitBounds`
- `ClampNativeDockSplitSizeRefs`
- `ApplyEquivalentAncestorOverrides`
- `CombineLimits` 的 maximum 收敛
- docked `SetNextWindowSizeConstraints`
- minimum-based Ready 判定
- `HasCentralNodeChild` 尺寸启发式

### 删除产品 constraint 模型

删除：

```text
editor-app/app/workspace/editor_workspace_constraints.h
editor-app/app/workspace/editor_workspace_constraints.cpp
tests/unit/editor_app/test_editor_dock_constraints_fuzz.cpp
```

删除 catalog：

- minimum/preferred/maximum；
- `WithMaximumWidth`；
- `EditorSetPanePreferredExtentEffect`；
- Toolbox fixed width node override；
- Work Tray node height override。

用 `test_editor_workspace_shell_layout.cpp` 替代旧 fuzz 测试，直接测试生产 shell resolver。

### 删除 Dear ImGui patch

删除：

```text
cmake/vcpkg-overlays/imgui/docked-window-size-constraints.patch
```

修改：

```text
cmake/vcpkg-overlays/imgui/portfile.cmake
```

移除 `PATCHES docked-window-size-constraints.patch`。

修改：

```text
cmake/vcpkg-overlays/imgui/vcpkg.json
```

将 `port-version` 从 2 提升到 3，强制 vcpkg/cache 重建未打补丁的 ImGui。

不得把 patch 改成另一份更小 patch。

### B4 完成门

- `rg` 搜不到旧 constraint 类型和 patch 名；
- clean configure 会重新构建 overlay imgui；
- DGUI dock native tests 全绿；
- splitter 极限拖动、host resize、恢复布局无崩溃；
- 没有旧/新两套尺寸语义并存。

---

## B5 — 清理、测试、文档与最终审查

### 代码清理

必须执行：

```powershell
rg "EditorPaneKind::Toolbox|toolboxContextDeckExpanded|iconOnlyWhenDocked|RequestNativeDockTabFillWidth"
rg "DguiDockPaneSizeConstraints|DguiDockNodeSizeConstraints|ResolveDguiDockSplitExtents"
rg "docked-window-size-constraints"
rg "SetNextWindowSizeConstraints" engine/ui/dgui editor-app/app
```

预期：

- 前三组零生产命中；
- `SetNextWindowSizeConstraints` 不得再用于 docked pane；若其他合法非 dock window 使用，逐处说明。

检查：

- 没有 `legacy`/`compat` forwarding wrapper；
- 没有旧文件留空；
- 没有新增 `utils`、`helpers` 垃圾目录；
- 没有计划步骤式注释；
- comments 只解释不变量和原因；
- public headers 自包含；
- fixed region 使用 array，不使用 map；
- enum switch 穷尽；
- 无无效 optional state；
- 没有 silent fallback；
- 没有一处 finite undersize -> `InvalidData`。

### 测试文件整理

`tests/unit/dgui/test_dgui_dock_runtime.cpp` 已很大。触及相关区域时按行为拆分：

```text
test_dgui_dock_runtime_lifecycle.cpp
test_dgui_dock_runtime_topology.cpp
test_dgui_dock_runtime_host_isolation.cpp
test_dgui_dock_runtime_native_interaction.cpp
```

不做无关测试全仓重写，但本次新增/修改测试必须满足 OVR-006。

### 架构文档

更新：

- `docs/architecture/04-editor/dgui.md`
- `docs/architecture/04-editor/editor-workspace-runtime.md`
- `docs/architecture/04-editor/editor-widgets.md`
- `docs/architecture/CODEBASE_REALITY.md`
- 必要时 `docs/architecture/05-infrastructure/editor-app.md`

明确删除旧合同：

- pane min/max；
- semantic node size override；
- Toolbox pane；
- single global workspace dock tree；
- size-based Transitioning；
- patched native splitter。

明确新增合同：

- fixed Tool Rail；
- product-owned Workspace Shell；
- three region dock hosts；
- host compatibility class；
- schema v2 migration；
- total finite geometry。

---

## 11. 测试要求

### 11.1 Pure layout property test

新增：

```text
tests/unit/editor_app/test_editor_workspace_shell_layout.cpp
```

固定种子至少 4,096 组：

- width/height：0 到大窗口；
- scale：1.0、1.25、1.5；
- context deck open/closed；
- utilities open/closed；
- region empty/non-empty；
- 极端持久 preferred extent。

每组断言：

- 所有值 finite；
- rect 非反转；
- 不越界；
- region 不重叠；
- width/height 守恒；
- 同输入 bitwise deterministic；
- persisted requested extent 不被 resolver 修改。

### 11.2 Catalog/policy

覆盖：

- 每个 pane region 正确；
- Toolbox kind 不存在；
- region 不合法失败；
- pane host 与 region 不一致失败；
- anchor 跨 region 失败；
- canFloat=false built-in policy。

### 11.3 DGUI native

扩展 `duct_test_dgui_dock_contracts`：

- 两个不同 host class 的 pane不能互 dock；
- unclassed window 不能进入 typed host；
- same-host tab reorder；
- Documents native extraction 后的 same-host split/tab regroup；
- Panels constrained extraction 只交付 SplitBefore/SplitAfter，且 native request queue 不产生 split；native
  tab-bar 双向 regroup 后 semantic capture 为目标 pane 的单 leaf，下一帧 native tree 无空 split residue；
- Panels 横向/递归 topology 被产品 owner拒绝并重放 last accepted topology；
- 100/125/150% 下 Panels host 内 splitter floor 按 logical px 实时生效；
- Utilities split 被拒绝；
- typed pane cross-host drop 被拒绝；
- detached native dock-node root capture 为 raw floating；
- resize/merge/collapse 后 capture 稳定；
- transient frame保留 last stable snapshot。

### 11.4 Persistence

覆盖：

- v2 round trip；
- v1 Toolbox expanded/collapsed migration；
- v1 Toolbox active pane迁移；
- v1 old blob被弃用且有 diagnostic；
- v1 auxiliary host返回 primary且有 diagnostic；
- v2 缺 region；
- v2 重复 host；
- pane/region mismatch；
- anchor/region mismatch；
- corrupted native blob只影响对应 host restore decision；
- 保存原子性。

### 11.5 正式产品手动矩阵

每个 UI Scale 100% / 125% / 150%：

1. restored window；
2. maximized；
3. 平台允许的最小窗口；
4. Context Deck 开/关；
5. Utilities 开/关；
6. Panels splitter拖到两端，确认 120 logical px live stop 与窗口被动欠尺寸；
7. Utilities splitter拖到两端；
8. Viewport split/tab；
9. Hierarchy/Inspector Tab/上/下 docking，并确认无 left/right/recursive target；
10. Asset/Console/Output tab reorder；
11. 每个 pane 尝试拖到两个不兼容 region；
12. close/reopen pane；
13. reset layout；
14. save -> exit -> restart -> restore；
15. 导入 v1 layout；
16. 连续操作至少 10 分钟。

通过标准：

- 不崩；
- 不出现 recovery banner；
- 不留下永久 raw-floating built-in pane；
- 不出现 orphan/duplicate pane；
- 不出现跨 region topology；
- 不出现绘制越界/重叠；
- 状态重启后符合持久化合同。

---

## 12. 验证命令

每个批次至少运行 targeted tests；B5 运行全量。

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_dgui|duct_test_editor_surfaces|duct_test_editor_pane_runtime|duct_test_editor_workspace_presets|duct_test_editor_workspace_persistence"

python tools\check_ui_architecture_boundaries.py
python tools\check_include_boundaries.py
python -m pytest tools\tests tools\build_test\tests -q
git diff --check
```

最终：

```powershell
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

架构文档 front-matter 或生成图发生变化时：

```powershell
archmap check
archmap generate
archmap check --generated
python -m pytest tools\archmap\tests -q
```

B4 删除 ImGui patch 后必须从干净配置验证，不能只使用旧 build tree 证明成功。

---

## 13. 建议提交切片

1. `fix(editor-widgets): make dock-owned layouts total`
2. `refactor(editor): extract scene workspace docking ownership`
3. `refactor(editor): introduce typed workspace dock regions`
4. `refactor(editor): move toolbox into the fixed workspace rail`
5. `refactor(dgui): isolate dock hosts with native window classes`
6. `feat(editor): migrate workspace layout persistence to v2`
7. `refactor(dgui): remove dock size constraint patch`
8. `test(editor): close dock region and resize regression matrix`
9. `docs(editor): record workspace shell and dock region contracts`

提交名可以按实际 diff 合并，但禁止：

- 一个提交同时混入无关视觉调整；
- 用 `fix everything` 之类不可审计 subject；
- 最后另开“cleanup”提交才删除本批自己制造的临时代码。

---

## 14. 停止条件

出现以下任一情况，Agent 必须停止并报告，不得自行换方向：

1. `ImGuiWindowClass` 在真实 native test 中不能阻止跨 host docking；
2. DGUI 无法把 native payload 唯一映射为当前 typed host pane，或上/下 constrained delivery 必须直接写
   native topology；
3. 删除 ImGui patch 后出现可稳定复现的 native crash；
4. v1 auxiliary host 状态无法确定性迁移；
5. native payload 或 `ImGui*` 类型必须泄漏到 DGUI public header / editor product层才能满足产品规则；
6. 需要重新引入 pane hard minimum 才能让布局工作；
7. 需要保留 Toolbox pane作为过渡；
8. 需要把 multi-window rollout 混入才能完成当前路径；
9. 发现当前分支与本计划基线结构已显著不同。

报告必须包含：

- 最小复现步骤；
- 失败文件/函数；
- 当前 invariant；
- 为什么现有方向不能闭合；
- 两个可选方案及长期代价。

不得用 silent fallback、禁用测试、吞错误或重新打 patch绕过。

---

## 15. Definition of Done

只有同时满足以下条件才算完成：

- [ ] Toolbox 完全退出 pane/dock/persistence 模型；
- [ ] 正式 Scene 使用 Documents/Panels/Utilities 三个 host；
- [ ] 跨 region docking native 层无落点；
- [ ] Panels 只有 native tab-bar regroup 与上/下两个 constrained target，横向/递归 topology 不可提交；
- [ ] built-in pane 无永久 raw floating，drop outside 可确定性回滚；
- [ ] Workspace Shell 是外层尺寸唯一 owner；
- [ ] Panels 用户 drag 在 120 logical px live stop，窗口被动缩小允许欠尺寸；
- [ ] pane catalog 无 minimum/preferred/maximum；
- [ ] DGUI 无 pane/topology geometry constraint contract；窄 `splitResize` 只表达实时交互 floor；
- [ ] Dear ImGui dock size patch已删除且 port-version已提升；
- [ ] finite undersize不返回 InvalidData；
- [ ] product surface 不再内嵌 dock runtime；
- [ ] schema v2 round trip和v1 migration测试完整；
- [ ] targeted、全量、Linux portability tests通过；
- [ ] 100/125/150% 手动矩阵通过；
- [ ] 无旧字段、旧节点、旧文件、旧 wrapper残留；
- [ ] 架构文档与 CODEBASE_REALITY同步；
- [ ] 最终 diff 经过一次从产品行为、架构、目录、错误处理、持久化、测试六个维度的完整 review。

Agent 最终报告必须列出：

1. 实际提交范围；
2. 删除清单；
3. 新 owner 与状态流；
4. schema migration行为；
5. 执行过的命令及结果；
6. 未执行的门及原因；
7. 手动验证结果；
8. 仍存在但明确不属于本任务的风险。
