<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr5b — Editor Layout Manager + Dock 状态归属（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §9（Editor Layout Manager 全文 + §9.7 dock 状态归属）、§25 PR 序列。
> 本 PR 是 §25 序列的补充项 **PR 5b**，依赖 **PR 5**（`EditorPanelRegistry` —— `ApplyDockBuilderLayout` 吃 panel registry）。
> 它落地 plan §9 的 EditorLayoutManager，**钉死 dock 状态的唯一所有者**（§9.7），提供稳定、可持久化、可恢复的 editor layout。
> **本 PR 做 LayoutManager + dock 状态接管 + 默认布局 + reset，不做 multi-viewport / per-workspace 布局隔离 / 布局编辑 UI。**
>
> 补开原因：原 §25 序列未给 §9 EditorLayoutManager 安排 owning PR（PR 5 排除它，PR 4 不提，PR 10 只记为潜在差距）。
> §9.7 的 `io.IniFilename = nullptr` + dock 状态单一所有者是防"reset layout 与持久化用户布局互相打架"的硬契约，
> 不落地会让 dock 持久化落进 PR1–PR10 的裂缝。本 PR 补这个缺口。

---

## 0. 范围

### 0.1 范围内

- `EditorLayoutManager` 类：`Load` / `Save` / `ResetToBuiltInDefault` / `ApplyDockBuilderLayout`。
- **§9.7 dock 状态唯一所有者**：关闭 ImGui 自动 `.ini`（`io.IniFilename = nullptr`），由 `EditorLayoutManager` 全权控制 dock 状态加载/保存时机。
- Layout 路径（§9.2）：built-in / project-recommended / user project / global user。
- 优先级加载（§9.3）+ 失败时显式 diagnostic + 允许降级尝试低优先级。
- 默认布局（§9.5）经 ImGui DockBuilder 程序化构建。
- `duct.view.reset_layout` command（PR 5 已注册稳定名）接入 reset：丢弃当前 dock 状态 → 重跑 DockBuilder 默认布局。
- 保存：退出 / 显式 Save 时用 `ImGui::SaveIniSettingsToMemory` 取出，原子写到 §9.2 对应路径。
- Layout 错误显示到 Console / Status Bar。
- 新增测试 `duct_test_editor_layout`。

### 0.2 范围外

- ❌ 不启用 ImGui Multi-Viewport（§22.8，E6 继续关闭 `ViewportsEnable`）。
- ❌ 不做 per-workspace 布局隔离——post-E6（PR4 §3.1 已声明 EditorWorkspace 是 EditorHost 内部状态分组）。
- ❌ 不做布局编辑 UI / 拖拽保存提示——后续。
- ❌ 不动 PR 5 的 panel/menu/command registry 数据结构——本 PR 只消费 `EditorPanelRegistry` 做 DockBuilder 布局。
- ❌ 不做 project-recommended layout 的编辑器（`.duct/editor/default_layout.ini` 由 PR 6b 模板服务生成，本 PR 只负责读它）。
- ❌ 不实现 detached OS window——E7。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules、Code Conventions、第 8 条（不加无谓 wrapper）。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 editor 当前 dock 布局 / imgui.ini 形态。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §9（LayoutManager 全文 + §9.7 dock 状态归属一致性注记）、
   §8.3（稳定 ImGui Label —— DockBuilder 用稳定 ID）、§21.1/§21.2（layout.ini 路径）、§22.8（multi-viewport 风险）、§25 PR 序列。
4. 现状核对（只读，确认当前 dock 状态归属）：
   - `editor-app/` 当前 ImGui 初始化（`io.IniFilename` 是否设置 / imgui.ini 落点）。
   - 现有 DockSpace + DockBuilder 调用位置（若有程序化默认布局）。
   - PR 5 的 `EditorPanelRegistry`（`ApplyDockBuilderLayout(const EditorPanelRegistry& panels)` 吃它）。
   - PR 5 的 `duct.view.reset_layout` command handler（本 PR 接入 reset 实现）。
   - PR 6b 的 `.duct/editor/default_layout.ini`（project-recommended layout 来源，本 PR 只读）。
   - ImGui `LoadIniSettingsFromMemory` / `SaveIniSettingsToMemory` API（dock 状态注入/取出）。

### 1.2 完成后报告

- 被改文件清单（LayoutManager 新增 + ImGui 初始化改 `io.IniFilename=nullptr` + reset command 接入 + 测试）。
- 声明：dock 状态唯一所有者是 `EditorLayoutManager`；ImGui 不自行读写磁盘；`io.IniFilename = nullptr`。
- 加载/保存/reset 时机已钉死（§4）。
- §6 验收清单逐条勾选。

---

## 2. Layout 路径与优先级（plan §9.2 / §9.3）

### 2.1 路径

```text
Built-in layout:
  compiled default layout（DockBuilder 程序化构建，§5）

Project-recommended layout:
  <ProjectRoot>/.duct/editor/default_layout.ini        （PR 6b 模板服务生成）

User project layout:
  <UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini

Global user layout:
  <UserConfig>/Duct/Editor/layout.ini
```

### 2.2 优先级（高 → 低）

```text
User project layout
Project-recommended layout
Global user layout
Built-in default layout
```

失败时要显式 diagnostic。允许继续尝试低优先级 layout，但必须记录恢复动作（§18 Recovery Report）。

---

## 3. API（plan §9.4）

```cpp
namespace duct::editor_framework {

// Session-independent project scope（P0 修订：不依赖 EditorProjectSession* 前向声明）。
// LayoutManager 需要的字段全部在此 value struct 里，实现可直接访问，无需 PR 6c 真实类型。
// PR 6c 合入后由 EditorProjectSession 适配成此 desc（见 §4.1 接线）。
struct EditorLayoutProjectScope {
    core::ProjectId projectId = core::ProjectId::Null();
    std::filesystem::path projectRoot;
    std::filesystem::path projectRecommendedLayoutPath;  // <ProjectRoot>/.duct/editor/default_layout.ini
    std::filesystem::path userProjectLayoutPath;         // <UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini
};

struct EditorLayoutLoadDesc {
    std::optional<EditorLayoutProjectScope> projectScope;  // 有项目时填；无项目用 nullopt
    std::filesystem::path globalUserLayoutPath;            // <UserConfig>/Duct/Editor/layout.ini
    bool forceBuiltInDefault = false;                      // reset 时 true
};

struct EditorLayoutLoadReport {
    bool loaded = false;
    enum class Source { BuiltInDefault, ProjectRecommended, UserProject, GlobalUser } source;
    std::string message;                            // 失败/降级时显式 diagnostic
    bool recovered = false;                         // 若尝试了降级恢复
};

// Save 的目标路径由 scope + target 决定。
struct EditorLayoutSaveDesc {
    std::optional<EditorLayoutProjectScope> projectScope;
    std::filesystem::path globalUserLayoutPath;
    enum class Target { UserProject, GlobalUser } target = Target::UserProject;
};

class EditorLayoutManager {
public:
    [[nodiscard]] auto Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport>;
    [[nodiscard]] auto Save(EditorLayoutSaveDesc desc) -> Result<void>;
    [[nodiscard]] auto ResetToBuiltInDefault() -> Result<void>;
    [[nodiscard]] auto ApplyDockBuilderLayout(const EditorPanelRegistry& panels) -> Result<void>;

    // 生成 project-recommended default layout .ini 内容（供 PR 6b 模板服务写出）。
    // 内容 == DockBuilder 默认布局（§5）经 SaveIniSettingsToMemory 序列化的 blob。
    // 这是 default_layout.ini 的唯一内容源 —— PR 6b 调本函数写文件，不自己生成内容（P2 修订：单一 owner）。
    [[nodiscard]] auto BuildDefaultLayoutIni() const -> Result<std::string>;

    // 便捷：直接写到 <ProjectRoot>/.duct/editor/default_layout.ini（原子写）。
    // PR 6b CreateProjectFromTemplate 调本函数。
    [[nodiscard]] auto WriteProjectRecommendedDefaultLayout(const std::filesystem::path& projectRoot)
        -> Result<void>;
};

} // namespace duct::editor_framework
```

> 归属：`duct_editor_framework`（与 registry / command stack 同层）。
>
> **P0 修订**：`EditorLayoutLoadDesc` / `EditorLayoutSaveDesc` 用 session-independent `EditorLayoutProjectScope`
> value struct（不依赖 `EditorProjectSession*` 前向声明）。LayoutManager 实现可直接访问 scope 字段，
> 无需 PR 6c 真实类型。PR 6c 未合入时 `projectScope = nullopt`，LayoutManager 退化为只走 global user / built-in default
> （独立可用，不阻塞本 PR build/test）。PR 6c 合入后由 `EditorProjectSession` 适配成 `EditorLayoutProjectScope`
> 传给 LayoutManager（editor_app 接线，见 §4.1）。
>
> **default_layout.ini 内容所有权**（P2 修订）：`BuildDefaultLayoutIni()` 是唯一内容源。
> PR 6b `CreateProjectFromTemplate` **依赖 PR 5b** 并调 `WriteProjectRecommendedDefaultLayout(projectRoot)`，
> 不自己生成 .ini 内容 —— 否则 PR 5b 与 PR 6b 各写一份 default layout 会 drift。

---

## 4. Dock 状态归属（plan §9.7，本 PR 最关键契约）

> 一致性注记：§9.2 用 ImGui `.ini` blob 持久化布局，§9.4/§9.5 又用程序化 DockBuilder 构建默认布局。
> ImGui 默认会自动读写 `imgui.ini` 并在加载时**覆盖** DockBuilder 的结果，除非显式接管。
> 不写清归属，"reset layout"和"持久化用户布局"会互相打架。本 PR 钉死单一所有者：

```text
关闭 ImGui 自动 .ini：io.IniFilename = nullptr。
  ImGui 不再自行读写磁盘；dock 状态的加载/保存时机由 EditorLayoutManager 全权控制。

加载顺序（EditorLayoutManager 拥有，对应 §2.2 优先级）：
  若存在用户布局 .ini -> 用 ImGui::LoadIniSettingsFromMemory 注入。
  否则 -> 跑 DockBuilder 程序化默认布局（§5）。
  DockBuilder 只在"无已存用户布局"或"显式 reset"时运行，绝不每帧重建。

保存：
  EditorLayoutManager 在退出 / 显式 Save 时用 ImGui::SaveIniSettingsToMemory 取出，
  写到 §2.1 对应路径（原子写）。

reset：
  duct.view.reset_layout -> 丢弃当前 dock 状态 -> 重跑 DockBuilder 默认布局。
```

这样 dock 状态的唯一所有者是 `EditorLayoutManager`，ImGui 只当渲染/序列化引擎用，不私自落盘。

### 4.1 接入点

- **`io.IniFilename = nullptr` 由 `EditorLayoutManager` 自己负责设置**（在 `Load` 首次调用前，
  即 ImGui context 创建后、首次 `NewFrame` 前）。不依赖 PR 4 EditorHost 存在——若 PR 4 尚未合入，
  LayoutManager 仍可独立设置它并工作（测试时直接构造 LayoutManager + ImGui context 即可）。
  PR 4 EditorHost 合入后，`Load` 在 EditorHost `Initialize` 阶段被调（PR 4 预留 slot，本 PR 填 + 接线）。
- `EditorLayoutManager::Load` 在 EditorHost `Initialize` 阶段调（PR 4 EditorHost 生命周期；PR 4 预留
  `EditorLayoutManager*` slot，本 PR 填并接线）。PR 4 未合入时，Load 可由 editor_app 直接调（独立可用）。
- `EditorLayoutManager::Save` 在 EditorHost `Shutdown` 阶段调 + 显式 Save command。同上独立可用。
- `duct.view.reset_layout`（PR 5 注册的 command handler）调 `ResetToBuiltInDefault()`。本 PR 填该 handler 实现。

---

## 5. 默认布局（plan §9.5）

```text
┌──────────────────────────────────────────────────────────────────────────┐
│ Main Menu                                                                │
├───────────────┬──────────────────────────────────────────┬───────────────┤
│ Hierarchy     │ Viewport                                 │ Inspector     │
│ Project       │                                          │               │
├───────────────┴──────────────────────────────────────────┴───────────────┤
│ Content Browser / Console / Profiler / Graph / Sequencer                 │
└──────────────────────────────────────────────────────────┘
```

DockBuilder 用 PR 5 / PR 8.3 的稳定 ImGui Label（`###stable_id`）split into dock nodes：
`Viewport###duct.viewport` → center；`Hierarchy###duct.hierarchy` → left；`Inspector###duct.inspector` → right；
底部 tab 槽放 Content Browser / Console / Profiler / Graph / Sequencer stubs。

> DockBuilder 只在"无已存用户布局"或"显式 reset"时运行，绝不每帧重建（否则用户拖拽的布局会被覆盖）。

---

## 6. 验收清单

- [ ] `EditorLayoutManager` 已实现（Load/Save/ResetToBuiltInDefault/ApplyDockBuilderLayout）。
- [ ] `io.IniFilename = nullptr` 已设置，ImGui 不自行读写磁盘。
- [ ] dock 状态唯一所有者是 `EditorLayoutManager`（加载/保存/reset 时机由它控制）。
- [ ] Load 按 §2.2 优先级：user project → project-recommended → global user → built-in default。
- [ ] 失败时显式 diagnostic；降级尝试低优先级时记录恢复动作（`EditorLayoutLoadReport.recovered`）。
- [ ] DockBuilder 只在"无已存用户布局"或"显式 reset"时运行，不每帧重建。
- [ ] Save 用 `SaveIniSettingsToMemory` 取出 + 原子写到 §2.1 路径。
- [ ] `duct.view.reset_layout` 接入 `ResetToBuiltInDefault()`（PR 5 注册的 command handler 填实现）。
- [ ] 默认布局（§5）经 DockBuilder 程序化构建，用稳定 ImGui Label（`###stable_id`）。
- [ ] Layout 错误显示到 Console / Status Bar。
- [ ] 新增 `duct_test_editor_layout` 覆盖：优先级加载 / 降级恢复 / reset / save→load round-trip。
- [ ] editor 行为等价：DockSpace 正常 + 用户拖拽布局持久化 + 重启恢复 + reset 回默认。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。
- [ ] archmap check 同步（若 `EditorLayoutManager` 是 framework 新增符号）。

---

## 7. 测试要求（plan §19.1 / §19.2）

> 测试 target：新增 `duct_test_editor_layout`。
> **EditorProjectSession 在 PR 6c 定义**，本 PR 测试不依赖 PR 6c。project-priority 测试直接构造
> `EditorLayoutProjectScope` value（含 `ProjectId` + `projectRoot` + layout paths），不引入 PR 6c 真实类型。
> 无项目测试用 `projectScope = nullopt`。

```text
duct_test_editor_layout（新增）：
  Load 优先级（直接构造 EditorLayoutProjectScope value，不依赖 PR 6c）
    存在 user project layout -> 加载它（Source=UserProject）
    无 user project、存在 project-recommended -> 加载它（Source=ProjectRecommended）
    无 project-recommended、存在 global user -> 加载它（Source=GlobalUser）
    全无 -> 跑 DockBuilder 默认（Source=BuiltInDefault）

  降级恢复
    user project layout 损坏 -> 报 diagnostic + 降级尝试 project-recommended -> recovered=true
    全部失败 -> BuiltInDefault + recovered=true + message

  reset
    ResetToBuiltInDefault -> 丢弃当前 dock 状态 -> DockBuilder 默认布局

  save→load round-trip
    Save -> 文件写入 §2.1 路径 -> Load -> 恢复 dock 状态

  io.IniFilename
    ImGui context 初始化后 io.IniFilename == nullptr（ImGui 不自行落盘）

  BuildDefaultLayoutIni / WriteProjectRecommendedDefaultLayout
    BuildDefaultLayoutIni() -> 非空 .ini blob，内容 == DockBuilder 默认布局序列化
    WriteProjectRecommendedDefaultLayout(projectRoot) -> <ProjectRoot>/.duct/editor/default_layout.ini 存在且内容正确

集成测试（plan §19.2）：
  Dock layout reset（duct.view.reset_layout 触发）
  Restart editor and layout persists（save→重启→load）
```

---

## 8. E6 策略（plan §9.6）

```text
启用 Docking。
继续关闭 ImGui Multi-Viewport。
允许主窗口内 floating dock panel。
Detached OS window 进入后续 Platform Multi-Window 批次（E7）。
Layout reset 放入 View 菜单（PR 5 menu registry 已注册 duct.view.reset_layout）。
Layout 错误显示到 Console / Status Bar。
```

---

## 9. 持久化路径归属（plan §21）

```text
§21.1 User State:
  UserConfig/Duct/Editor/layout.ini              （global user，本 PR 读写）
  UserConfig/Duct/Editor/projects/<ProjectId>/layout.ini  （per-project user，本 PR 读写）

§21.3 Project-recommended Editor State:
  <ProjectRoot>/.duct/editor/default_layout.ini  （PR 6b 生成，本 PR 只读）
```

> Layout 损坏不影响项目数据（§21.4）；Recovery 必须可见。

---

## 10. 反捷径护栏（本 PR 专属）

1. **不许让 ImGui 自行读写 `.ini`。** §9.7 核心契约：`io.IniFilename = nullptr`。不设它，ImGui 会在加载时
   覆盖 DockBuilder 结果，"reset layout"和"持久化用户布局"互相打架。
2. **不许每帧跑 DockBuilder。** §9.7：DockBuilder 只在"无已存用户布局"或"显式 reset"时运行。
   每帧重建会覆盖用户拖拽的布局。
3. **不许让 dock 状态有第二个所有者。** 唯一所有者是 `EditorLayoutManager`。任何其它代码不得直接调
   `LoadIniSettingsFromMemory` / `SaveIniSettingsToMemory` 或写 layout 文件。
4. **不许静默吞掉 layout 加载失败。** §9.3：失败要显式 diagnostic；降级尝试要记录恢复动作
   （`EditorLayoutLoadReport.recovered=true + message`）。静默降级会让用户不知道布局被重置了。
5. **不许用 panel 显示名做 DockBuilder split。** 用稳定 ImGui Label（`###stable_id`，PR 5 §4），
   显示名可随语言/版本变化，`###` 后的 stable ID 不变。用显示名会在改名后 DockBuilder 失效。
6. **不许启用 Multi-Viewport。** §22.8：平台层/RHI 多窗口能力不足，E6 继续关闭 `ViewportsEnable`。
7. **不许在本 PR 做 per-workspace 布局隔离 / 布局编辑 UI。** post-E6。本 PR 只交付单 workspace 的
   layout 加载/保存/reset + dock 状态单一所有者。

---

## 11. 完成定义（DoD）

1. `EditorLayoutManager` 落地，Load/Save/Reset/ApplyDockBuilderLayout 工作。
2. `io.IniFilename = nullptr`，dock 状态唯一所有者是 LayoutManager。
3. 优先级加载 + 降级恢复 + diagnostic 工作。
4. DockBuilder 默认布局（§5）用稳定 Label 构建，只在无用户布局/reset 时运行。
5. `duct.view.reset_layout` 接入 reset。
6. 用户布局持久化 + 重启恢复 + reset 回默认。
7. §6 验收清单全绿。
8. 后续提示：PR 4 EditorHost 在 Initialize/Shutdown 调 LayoutManager Load/Save；
   E7 接 multi-viewport 时 dock 状态归属规则需扩展（per-viewport layout）；
   post-E6 per-workspace 布局隔离在此LayoutManager 上扩展。
