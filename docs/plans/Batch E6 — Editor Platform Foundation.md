# Batch E6 — Editor Platform Foundation 计划

> 建议文件路径：`docs/plans/batch-e6-editor-platform-foundation-spec.md`
> 状态：Draft
> 范围：Duct Editor 长期平台化基础建设
> 主要涉及模块：`duct_editor_app`、`duct_editor_framework`、`duct_editor_widgets`、`duct_imgui_backend`、新增 `duct_imgui_theme`、新增 editor tools / document / project session 层
> 核心原则：把 Editor 当成长期平台来建设，先搭稳定服务边界、扩展点、数据模型和生命周期，再逐步挂功能。

---

# 0. 总结

Batch E6 的目标，是把 Duct Editor 从当前可运行的 v0 编辑器，升级成未来长期承重的 Editor Platform。

当前 Editor 已经证明了核心闭环：ImGui 渲染、DockSpace、Viewport 显示、Hierarchy、可写 Inspector、命令栈、Undo/Redo、项目默认场景加载、项目默认场景保存。E6 要把这些能力收敛成稳定平台，让后续 Asset Browser、Material Editor、Blueprint Editor、Animation/Sequencer、Profiler、Graph Editor、Prefab 编辑、多场景 tab、Play Mode、Debug Overlay、资源导入/烘焙 UI、热重载、多窗口等能力都可以按模块接入。

本批次的架构转向：

```text
当前状态：
EditorRenderPath 同时承载渲染路径、UI 绘制、面板状态、菜单、保存、Undo/Redo、Viewport 相机、事件路由。

目标状态：
EditorRenderPath 只做 RenderPath 边界；
EditorHost 作为编辑器服务容器；
EditorFramework 承载 selection / command / document / panel registry 等公共契约；
EditorWidgets 封装 ImGui 第三方控件和 Duct 自定义控件；
EditorTools 管理 viewport 工具和交互；
EditorDocuments 管理保存、dirty、undo、redo、文档身份；
EditorProjectSession 管理项目身份、项目路径、用户 editor session。
```

E6 的可见功能目标比较克制：主题、Docking、项目会话、Viewport 飞行相机、grid floor、transform gizmo。
E6 的架构目标很大：文档模型、工具管理器、输入 action map、panel/menu/command registry、第三方 UI 套件隔离、theme token、EditorHost 生命周期。

---

# 1. 当前代码基础

## 1.1 已经真实存在的 Editor 能力

当前 Editor v0 已经具备：

```text
Dear ImGui 已接入 Duct 自研 RHI backend
DockSpace 已可运行
ViewportPanel 用 ImGui::Image 显示 ViewportColor
ViewportPanel 已记录 content size 和 mouse-inside 状态
ScenePreviewRenderPath 已能生成离屏 viewport texture
HierarchyPanel 已能显示 live SceneWorld hierarchy
InspectorPanel 已能编辑反射属性
EditorCommandStack 已支持 Undo/Redo
Scene 保存后能 MarkSavePoint
项目模式已支持 --project <path>
项目启动时能加载或创建 defaultScene
File -> Save 能写回项目 defaultScene
无 project 时进入空场景，Save 不可用
Editor camera 是 app-owned runtime state，不进入 SceneWorld，不序列化
```

这些基础非常适合作为 E6 的承重地基。

## 1.2 已经接入的 ImGui 基础

当前依赖层已经有：

```text
Dear ImGui
  features:
    freetype
    docking-experimental
```

当前 backend 层已经有：

```text
duct_imgui_backend
  ImGuiContextOwner
  ImGuiPlatformInput
  ImGuiTextureRegistry
  ImGuiFontAtlas
  ImGuiRhiRenderer
  ImGuiBackend
```

这意味着 E6 应该继续使用仓库内已有的 ImGui backend，继续走 Duct RHI 渲染路径。

## 1.3 当前主要问题

当前 `EditorRenderPath` 已经开始聚集太多职责：

```text
ScenePreviewRenderPath
ImGuiBackend
ViewportPanel
Viewport sampler / UiTextureId
EditorReflectionContext
HierarchyPanel
InspectorPanel
EditContext
SceneSerializer
EditorSceneBinding
ViewportCamera
Main menu drawing
Save / Undo / Redo
Event routing
```

继续往里面加 Theme、Project Launcher、Panel Registry、Input System、Grid、Gizmo、Asset Browser 后，它会快速变成上帝类。E6 的第一目标，就是把这些职责拆进长期服务层。

---

# 2. E6 目标

## 2.1 产品目标

E6 完成后，Editor 应该具备：

```text
Duct 工业风深色主题
稳定默认 Docking 布局
Panel 注册系统
Menu / Command 注册系统
Project Session 面板
Project Launcher 雏形
Recent Projects 数据模型
SceneDocument v0
右键 Viewport 旋转视角
WASD/QE/Shift 视口移动
滚轮调整 FOV
Grid floor / 坐标轴
ImGuizmo 平移 / 旋转 / 缩放工具
W/E/R 工具切换
Gizmo 操作进入 Undo/Redo
未来 Content Browser / Profiler / Graph / Sequencer 的稳定占位面板
```

## 2.2 架构目标

E6 需要确立：

```text
EditorHost 服务容器
EditorDocument 文档模型
EditorPanelRegistry 面板注册
EditorMenuRegistry 菜单注册
EditorCommandRegistry 命令注册
EditorInputSystem 输入 action map
EditorInputContextStack 输入上下文栈
EditorToolManager 工具管理器
EditorTransaction 交互式编辑事务
EditorProjectSession 项目会话
duct_imgui_theme 主题模块
duct_editor_widgets 第三方 UI adapter 层
UI Vendor Matrix 第三方 UI 套件治理表
```

## 2.3 工程目标

E6 必须符合 Duct 的长期工程标准：

```text
显式 ownership
清晰生命周期
Result<T> / Result<void> 错误返回
禁止 silent fallback
稳定持久身份
禁止 runtime handle 当持久身份
禁止 path hash 当项目/资产身份
第三方 UI 头文件只进入 adapter 层
Editor-only 可视化对象不进 SceneSerializer
Scene 修改必须走 command / transaction / dirty 协议
Panel / Menu / Tool / Document 都注册化
```

---

# 3. 范围

## 3.1 E6 范围内

```text
E6.0 UI Vendor Stack Audit
E6.1 Duct ImGui Theme
E6.2 EditorHost + Editor Service Container
E6.3 Workspace / Panel / Menu / Command Registry
E6.4 ProjectSession + SceneDocument v0
E6.5 EditorInputSystem + Action Map
E6.6 ViewportNavigationTool
E6.7 ViewportOverlay Grid
E6.8 ImGuizmo Adapter + Transform Tools
E6.9 Future UI Panel Stubs
E6.10 Docs + Tests + Verification
```

## 3.2 E6 后续批次范围

```text
ImGui Multi-Viewport / Detached OS Window
Platform multi-window foundation
完整 Asset Browser
Asset Thumbnail Cache
Material Editor
Blueprint Editor
Animation Editor
Sequencer
Profiler UI
Render Graph Viewer
Prefab 编辑
多 Scene tabs
Play Mode / Edit Mode 双世界切换
Mouse Picking
Selection Outline
Drag & Drop Asset Reference
Hot Reload
Project-level import/cook UI
```

E6 只做这些系统的接口和稳定挂点。

---

# 4. 总体分层设计

目标 Editor 栈：

```text
L0 platform
  Window / input / cursor / DPI / future multi-window

L1 imgui_backend
  ImGui context / platform input / font atlas / texture registry / RHI renderer

L2 imgui_theme
  设计 token / colors / spacing / typography / icons / theme presets

L3 editor_framework
  Selection / command stack / document interfaces / panel registry / menu registry /
  command registry / layout manager / input action map / editor context

L4 editor_widgets
  ImGuizmo adapter / ImViewGizmo adapter / property widgets / toolbar widgets /
  plot adapter / graph adapter / sequencer adapter / search bar / asset field

L5 editor_tools
  Select / Translate / Rotate / Scale / Viewport Navigation / Placement / Paint tools

L6 editor_app
  Application wiring / render path composition / project bootstrap / service ownership
```

依赖方向：

```text
editor_app
  -> editor_tools
  -> editor_widgets
  -> editor_framework
  -> editor_ui
  -> imgui_theme
  -> imgui_backend
  -> lower engine layers
```

第三方 UI 库只允许进入 adapter：

```text
ImGuizmo       -> duct_editor_widgets
ImViewGizmo    -> duct_editor_widgets
ImPlot         -> duct_editor_widgets 或 future duct_debugging_ui
imnodes        -> future duct_editor_graph
ImSequencer    -> future duct_editor_timeline
ImThemes       -> duct_imgui_theme 的参考 / 生成来源
Icon fonts     -> duct_imgui_theme / imgui font atlas
```

---

# 5. E6.0 — UI Vendor Stack Audit

## 5.1 目的

在写功能前，先把所有 ImGui 生态套件做一次正式盘点，形成 UI Vendor Matrix。这样后续不会出现第三方头文件乱飞、license 漏管、CMake target 混乱、第三方库决定 Duct 数据模型的问题。

## 5.2 需要盘点的套件

```text
Dear ImGui Docking
FreeType
ImGuizmo
ImViewGizmo
ImPlot
imnodes
ImSequencer
GraphEditor
ImThemes
FontAwesome / Lucide Icons
File dialog library 候选
Custom Duct Widgets
```

## 5.3 Vendor Matrix 字段

每个套件需要记录：

```text
Name
Purpose
Source
Pinned version / commit
License
Integration mode
CMake target
Public include boundary
Owning Duct module
Runtime dependency allowed
Persistent data ownership
Replacement strategy
Known limitations
Verification test
```

## 5.4 初版矩阵

```text
Dear ImGui
  Purpose: immediate-mode editor UI
  Owner: duct_imgui_backend
  Integration: vcpkg
  Used by: all editor UI

FreeType
  Purpose: font rasterization
  Owner: duct_imgui_backend
  Integration: vcpkg feature
  Used by: font atlas

ImGuizmo
  Purpose: transform gizmo
  Owner: duct_editor_widgets
  Integration: vendor/package audit
  Used by: Translate/Rotate/Scale tools

ImViewGizmo
  Purpose: viewport orientation widget
  Owner: duct_editor_widgets
  Integration: vendor audit
  Used by: viewport overlay

ImPlot
  Purpose: plotting/debug/profiler graphs
  Owner: duct_editor_widgets or future duct_debugging_ui
  Integration: vendor audit
  Used by: profiler/debug panels

imnodes
  Purpose: node graph UI
  Owner: future duct_editor_graph
  Integration: vendor audit
  Used by: material/blueprint/behavior graph

ImSequencer
  Purpose: timeline/sequencer
  Owner: future duct_editor_timeline
  Integration: vendor audit
  Used by: animation/cinematic/timeline tools

GraphEditor
  Purpose: graph editor reference or alternate graph canvas
  Owner: future duct_editor_graph
  Integration: audit/reference
  Used by: graph editor planning

ImThemes
  Purpose: theme authoring/reference
  Owner: duct_imgui_theme
  Integration: external generator/reference
  Used by: generated Duct theme code

FontAwesome / Lucide
  Purpose: icon font
  Owner: duct_imgui_theme / font atlas
  Integration: vendor/package audit
  Used by: toolbar/panels/asset browser
```

## 5.5 强制规则

```text
第三方 UI 头文件只出现在 owner adapter 模块。
第三方 UI 库只负责绘制和交互。
Duct 自己负责 identity / document / command / undo / serialization / project ownership。
第三方 UI 库不得决定持久化格式。
第三方 UI 库不得决定 AssetId / SceneEntityId / GraphNodeId / DocumentId。
每个 vendor adapter 至少有编译测试或 smoke test。
vendor 更新必须独立 review。
```

## 5.6 验收标准

```text
所有候选 UI 套件都有 owner module。
所有第三方头文件都有 include boundary。
ImGuizmo 集成方式明确。
Theme 来源策略明确。
Icon font 策略明确。
ImPlot / imnodes / Sequencer 的未来边界已预留。
```

---

# 6. E6.1 — Duct ImGui Theme

## 6.1 目的

新增 `duct_imgui_theme`，把 Editor 视觉系统正式模块化。主题不散落在各个 panel 里，而是变成 Duct 的 design token 系统。

## 6.2 主题名称

```text
Duct Industrial Graphite
```

## 6.3 美学方向

```text
Graphite black
Dark gray panels
Muted industrial contrast
Orange / amber accent
Low-glare editor surface
Precise technical borders
Source 2-like tool seriousness
Readable hierarchy
Compact professional layout
```

## 6.4 新模块

```text
engine/ui/imgui_theme/
  CMakeLists.txt
  imgui_theme.h
  imgui_theme.cpp
  imgui_theme_tokens.h
  imgui_theme_colors.h
```

命名空间：

```cpp
duct::imgui_theme
```

## 6.5 API 草案

```cpp
namespace duct::imgui_theme {

enum class EditorThemeId {
    DuctIndustrialGraphite,
};

struct EditorThemeDesc {
    EditorThemeId id = EditorThemeId::DuctIndustrialGraphite;
    float dpiScale = 1.0f;
    bool enableCompactSpacing = true;
};

[[nodiscard]] auto ApplyEditorTheme(const EditorThemeDesc& desc) -> Result<void>;

} // namespace duct::imgui_theme
```

## 6.6 Color Role

```cpp
enum class EditorColorRole {
    WindowBg,
    PanelBg,
    PanelBgAlt,
    PopupBg,

    Header,
    HeaderHovered,
    HeaderActive,

    Tab,
    TabHovered,
    TabActive,

    Border,
    BorderStrong,

    TextPrimary,
    TextSecondary,
    TextDisabled,

    Accent,
    AccentHovered,
    AccentActive,

    Warning,
    Error,
    Success,

    ViewportBg,
    GridMinor,
    GridMajor,

    GizmoX,
    GizmoY,
    GizmoZ,

    SelectionOutline,
};
```

## 6.7 Spacing / Font / Icon Role

```cpp
enum class EditorSpacingRole {
    PanelPadding,
    ItemSpacing,
    ToolbarPadding,
    InspectorRowHeight,
    DockTabPadding,
};

enum class EditorFontRole {
    Ui,
    Mono,
    Small,
    Icon,
};

enum class EditorIconRole {
    Save,
    Open,
    Search,
    Settings,
    Play,
    Pause,
    Stop,
    Translate,
    Rotate,
    Scale,
    Asset,
    Scene,
    Warning,
    Error,
};
```

## 6.8 Theme 控制范围

```text
ImGuiStyle colors
Window padding
Frame padding
Item spacing
Scrollbar size
Grab size
Docking tab style
Rounding
Border size
Disabled alpha
Toolbar height
Status bar height
Font scale
Icon font mapping
Grid color
Gizmo color
Selection outline color
```

## 6.9 初始化位置

目标初始化顺序：

```text
Create ImGui context
Apply Duct editor theme
Configure fonts and icon ranges
Initialize platform input
Build font atlas
Initialize texture registry
Initialize renderer
```

## 6.10 规则

```text
Panel 不散写独立配色。
Widget 使用 theme role。
Viewport grid / gizmo 使用 theme role。
主题加载失败返回 Err。
恢复默认主题必须产生可见 diagnostic。
E6 只内置 DuctIndustrialGraphite。
后续可支持用户主题配置。
```

## 6.11 验收标准

```text
Editor 启动后呈现统一 Duct 主题。
Dock tab / window / header / button / slider / popup 风格统一。
Viewport grid 和 gizmo 能读取 theme role。
Theme apply 失败显式返回 Err。
```

---

# 7. E6.2 — EditorHost + Editor Service Container

## 7.1 目的

把 Editor 内部状态从 `EditorRenderPath` 中抽离出来。`EditorRenderPath` 继续作为 Application RenderPath 边界，`EditorHost` 成为 Editor 服务容器。

## 7.2 目标 ownership

```text
EditorRenderPath
  owns:
    ScenePreviewRenderPath
    ImGuiBackend
    EditorHost
    viewport texture registration resources

EditorHost
  owns:
    EditorWorkspace
    EditorProjectSession
    EditorDocumentRegistry
    EditorPanelRegistry
    EditorMenuRegistry
    EditorCommandRegistry
    EditorInputSystem
    EditorToolManager
    EditorThemeRuntime
    EditorReflectionContext
    EditContext bridge
```

## 7.3 API 草案

```cpp
class EditorHost {
public:
    EditorHost() noexcept;
    ~EditorHost();

    EditorHost(const EditorHost&) = delete;
    auto operator=(const EditorHost&) -> EditorHost& = delete;

    [[nodiscard]] auto Initialize(app::EngineContext& engine,
                                  const EditorHostDesc& desc) -> Result<void>;

    [[nodiscard]] auto BeginEditorFrame(app::EngineContext& engine,
                                        const EditorFrameDesc& frame) -> Result<void>;

    [[nodiscard]] auto Draw(app::EngineContext& engine,
                            EditorDrawContext& drawContext) -> Result<void>;

    [[nodiscard]] auto EndEditorFrame(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto HandleEvent(app::EngineContext& engine,
                                   const platform::Event& event)
        -> Result<app::EventRouteResult>;

    void Shutdown(app::EngineContext& engine) noexcept;
};
```

## 7.4 EditorServices

避免全局单例。每帧传入 borrowed services：

```cpp
struct EditorServices {
    EditorProjectSession* projectSession = nullptr;
    EditorDocumentRegistry* documents = nullptr;
    EditorPanelRegistry* panels = nullptr;
    EditorMenuRegistry* menus = nullptr;
    EditorCommandRegistry* commands = nullptr;
    EditorInputSystem* input = nullptr;
    EditorToolManager* tools = nullptr;
    EditorThemeRuntime* theme = nullptr;
    editor_framework::EditorReflectionContext* reflection = nullptr;
    editor_framework::EditContext* editContext = nullptr;
};
```

## 7.5 生命周期

```text
EditorRenderPath::Create
  create ScenePreviewRenderPath
  create ImGuiBackend object
  create EditorHost object
  initialize EditorHost non-GPU services

First Tick
  initialize ImGuiBackend
  apply theme
  begin ImGui frame
  EditorHost BeginFrame
  EditorHost Draw
  end ImGui frame

BuildFrameGraph
  scene passes
  editor swapchain pass
  ImGui render

Shutdown
  EditorHost shutdown
  ImGui shutdown
  viewport sampler destroy
  scene preview shutdown
```

## 7.6 规则

```text
EditorHost 不拥有 EngineContext。
EditorHost 不缓存短生命周期 borrowed pointer。
EditorHost deterministic shutdown。
初始化失败返回 Result Err。
EditorHost 不吞掉缺失服务。
EditorRenderPath 不继续扩展成 feature container。
```

## 7.7 验收标准

```text
Editor 行为保持现有等价。
EditorRenderPath 明显瘦身。
EditorHost owns editor services。
没有缓存失效 EngineContext pointer。
Shutdown 顺序明确。
```

---

# 8. E6.3 — Workspace / Panel / Menu / Command Registry

## 8.1 目的

把 panel、菜单、命令注册化。未来任何 editor 模块都通过 registry 扩展 editor，而不是修改主循环。

## 8.2 Panel Registry

```cpp
using EditorPanelId = core::StableId64;

enum class EditorDockSlot {
    Center,
    Left,
    Right,
    Bottom,
    Floating,
};

struct EditorPanelDesc {
    EditorPanelId id;
    std::string_view stableName;     // "duct.viewport"
    std::string_view displayTitle;   // "Viewport"
    EditorDockSlot defaultDockSlot;
    bool openByDefault = true;
};

class IEditorPanel {
public:
    virtual ~IEditorPanel() = default;
    virtual auto Desc() const noexcept -> const EditorPanelDesc& = 0;
    virtual auto Draw(EditorPanelContext& ctx) -> Result<void> = 0;
};
```

## 8.3 稳定 ImGui Label

```text
Viewport###duct.viewport
Hierarchy###duct.hierarchy
Inspector###duct.inspector
Project###duct.project
Console###duct.console
Content Browser###duct.content_browser
Profiler###duct.profiler
Graph###duct.graph
Sequencer###duct.sequencer
```

显示名可以变化，`###` 后的 stable ID 不变。

## 8.4 Menu Registry

```cpp
struct EditorMenuItemDesc {
    EditorCommandId command;
    std::string_view path;       // "File/Save"
    std::string_view label;      // "Save"
    std::string_view shortcut;   // "Ctrl+S"
    std::uint32_t order = 0;
};

class EditorMenuRegistry {
public:
    [[nodiscard]] auto RegisterMenuItem(EditorMenuItemDesc desc) -> Result<void>;
    [[nodiscard]] auto DrawMainMenu(EditorMenuContext& ctx) -> Result<void>;
};
```

## 8.5 Command Registry

```cpp
using EditorCommandId = core::StableId64;

struct EditorCommandDesc {
    EditorCommandId id;
    std::string_view stableName;   // "duct.file.save"
    std::string_view displayName;  // "Save"
    EditorActionId defaultAction;
};

class EditorCommandRegistry {
public:
    [[nodiscard]] auto Register(EditorCommandDesc desc,
                                std::unique_ptr<IEditorCommandHandler> handler)
        -> Result<void>;

    [[nodiscard]] auto Execute(EditorCommandId id,
                               EditorCommandContext& ctx) -> Result<void>;
};
```

## 8.6 E6 内置 Panel

```text
duct.viewport
duct.hierarchy
duct.inspector
duct.project
duct.console
duct.status_bar
duct.content_browser_stub
duct.profiler_stub
duct.graph_stub
duct.sequencer_stub
```

## 8.7 E6 内置 Command

```text
duct.file.save
duct.file.open_project
duct.file.new_project
duct.edit.undo
duct.edit.redo
duct.view.reset_layout
duct.view.focus_viewport
duct.tool.select
duct.tool.translate
duct.tool.rotate
duct.tool.scale
duct.viewport.focus_selection
```

## 8.8 验收标准

```text
Viewport / Hierarchy / Inspector 通过 registry 绘制。
Project / Console / Stub panels 可注册。
File Save / Edit Undo / Edit Redo 通过 command registry 执行。
Layout reset 可用。
所有 panel 使用稳定 ID。
```

---

# 9. Editor Layout Manager

## 9.1 目的

提供稳定、可持久化、可恢复的 Editor layout 行为。

## 9.2 Layout 路径

```text
Built-in layout:
  compiled default layout

Project-recommended layout:
  <ProjectRoot>/.duct/editor/default_layout.ini

User project layout:
  <UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini

Global user layout:
  <UserConfig>/Duct/Editor/layout.ini
```

## 9.3 优先级

```text
User project layout
Project-recommended layout
Global user layout
Built-in default layout
```

失败时要显式 diagnostic。允许继续尝试低优先级 layout，但必须记录恢复动作。

## 9.4 API

```cpp
class EditorLayoutManager {
public:
    [[nodiscard]] auto Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport>;
    [[nodiscard]] auto Save(EditorLayoutSaveDesc desc) -> Result<void>;
    [[nodiscard]] auto ResetToBuiltInDefault() -> Result<void>;
    [[nodiscard]] auto ApplyDockBuilderLayout(const EditorPanelRegistry& panels) -> Result<void>;
};
```

## 9.5 默认布局

```text
┌──────────────────────────────────────────────────────────────────────────┐
│ Main Menu                                                                │
├───────────────┬──────────────────────────────────────────┬───────────────┤
│ Hierarchy     │ Viewport                                 │ Inspector     │
│ Project       │                                          │               │
├───────────────┴──────────────────────────────────────────┴───────────────┤
│ Content Browser / Console / Profiler / Graph / Sequencer                 │
└──────────────────────────────────────────────────────────────────────────┘
```

## 9.6 E6 策略

```text
启用 Docking。
继续关闭 ImGui Multi-Viewport。
允许主窗口内 floating dock panel。
Detached OS window 进入后续 Platform Multi-Window 批次。
Layout reset 放入 View 菜单。
Layout 错误显示到 Console / Status Bar。
```

---

# 10. E6.4 — ProjectSession + SceneDocument v0

## 10.1 目的

把项目会话和当前 defaultScene 保存流程升级为可扩展模型，为多场景、多资源文档做准备。

## 10.2 EditorProjectSession

```cpp
struct EditorProjectSession {
    core::ProjectId projectId;
    std::string projectName;

    std::filesystem::path projectFile;
    std::filesystem::path projectRoot;
    std::filesystem::path contentRoot;
    std::filesystem::path defaultScenePath;
    std::filesystem::path engineConfigPath;

    std::filesystem::path userProjectConfigDir;
    std::filesystem::path userLayoutPath;
    std::filesystem::path userKeymapPath;
    std::filesystem::path recentProjectsPath;

    bool hasProject = false;
};
```

## 10.3 Project Launcher

E6 支持：

```text
Open Existing Project
Create New Project
Recent Projects
Open Last Project seam
```

## 10.4 Create Project Template

创建项目时生成：

```text
<ProjectName>/
  <ProjectName>.ductproj
  Content/
    Scenes/
      Main.ductscene
  Config/
    engine.toml
  .duct/
    editor/
      default_layout.ini
```

## 10.5 Project Panel

显示：

```text
Project name
ProjectId
Project file
Project root
Content root
Default scene
Engine config
Scene save state
Layout path
Keymap path
```

## 10.6 Document Model

```cpp
using EditorDocumentId = core::Guid;

enum class EditorDocumentType {
    Scene,
    Material,
    Blueprint,
    Prefab,
    Animation,
    Graph,
    Timeline,
};

class IEditorDocument {
public:
    virtual ~IEditorDocument() = default;

    virtual auto Id() const noexcept -> EditorDocumentId = 0;
    virtual auto Type() const noexcept -> EditorDocumentType = 0;
    virtual auto DisplayName() const -> std::string_view = 0;
    virtual auto SourcePath() const -> std::optional<std::filesystem::path> = 0;

    virtual auto Save() -> Result<void> = 0;
    virtual auto IsDirty() const noexcept -> bool = 0;
    virtual auto CommandStack() noexcept -> EditorCommandStack& = 0;
};
```

## 10.7 SceneDocument v0

```text
SceneDocument
  wraps current project default scene
  owns source save path
  owns or references SceneSerializer
  owns command stack or exposes current EditContext command stack
  exposes dirty/save status
  handles Save
```

## 10.8 Future Document Types

```text
MaterialDocument
BlueprintDocument
PrefabDocument
AnimationDocument
GraphDocument
TimelineDocument
```

## 10.9 规则

```text
Save / Undo / Redo 针对 active document。
Scene entity identity 使用 SceneEntityId。
Command 不存 runtime EntityHandle。
每种 document 类型有自己的 command boundary。
E6 只有一个 SceneDocument，但必须走 DocumentRegistry。
```

---

# 11. Editor Command + Transaction Model

## 11.1 目的

给 Gizmo、Inspector 拖动、未来曲线编辑器、Sequencer keyframe 编辑提供统一事务模型。

## 11.2 EditorTransaction

```cpp
class EditorTransaction {
public:
    [[nodiscard]] auto Begin(EditorTransactionDesc desc) -> Result<void>;
    [[nodiscard]] auto Preview(IEditorPreviewMutation& mutation) -> Result<void>;
    [[nodiscard]] auto Commit(std::unique_ptr<IEditorCommand> command) -> Result<void>;
    [[nodiscard]] auto Cancel() -> Result<void>;
    [[nodiscard]] bool IsActive() const noexcept;
};
```

## 11.3 SetTransformCommand

```cpp
class SetTransformCommand final : public IEditorCommand {
public:
    SetTransformCommand(core::SceneEntityId entityId,
                        scene::Transform before,
                        scene::Transform after);

    [[nodiscard]] auto Apply(scene::SceneWorld& sceneWorld) -> Result<void> override;
    [[nodiscard]] auto Revert(scene::SceneWorld& sceneWorld) -> Result<void> override;
};
```

## 11.4 Gizmo Transaction 流程

```text
Gizmo begin
  resolve primary selected SceneEntityId
  snapshot Transform before
  BeginTransaction("Transform Entity")

Gizmo drag
  preview Transform write
  mark Transform dirty
  viewport redraw

Gizmo end
  snapshot Transform after
  Commit(SetTransformCommand(before, after))

Gizmo cancel
  restore Transform before
  mark Transform dirty
  Cancel transaction
```

## 11.5 规则

```text
Preview mutation 必须可回滚。
Commit 产生真实 command。
Command 用 SceneEntityId 寻址。
Transform dirty 协议在 preview / apply / revert 都执行。
Dirty preflight 失败时不得修改 ECS 值。
Document close 时必须结束或取消 active transaction。
```

---

# 12. E6.5 — EditorInputSystem + Action Map

## 12.1 目的

用 action map 和 context stack 替代零散快捷键逻辑。WASD、Shift、FOV、Gizmo W/E/R、Ctrl+S、Ctrl+Z、Ctrl+Y 统一归入 EditorInputSystem。

## 12.2 核心概念

```cpp
enum class EditorInputContext {
    Global,
    Workspace,
    Viewport,
    Gizmo,
    Modal,
    TextEditing,
};

enum class EditorActionKind {
    Trigger,
    Continuous,
    Axis,
};

enum class EditorActionId {
    Save,
    Undo,
    Redo,

    ViewportNavigate,
    ViewportMoveForward,
    ViewportMoveBackward,
    ViewportMoveLeft,
    ViewportMoveRight,
    ViewportMoveUp,
    ViewportMoveDown,
    ViewportSpeedBoost,
    ViewportAdjustFov,
    ViewportFocusSelection,

    ToolSelect,
    ToolTranslate,
    ToolRotate,
    ToolScale,
};
```

## 12.3 InputChord

```cpp
struct InputChord {
    platform::KeyCode key = platform::KeyCode::Unknown;
    platform::MouseButton mouseButton = {};
    EditorModifierMask modifiers = {};
    bool requiresMouseInsideViewport = false;
};
```

## 12.4 默认绑定

```text
Global
  Ctrl+S      Save
  Ctrl+Z      Undo
  Ctrl+Y      Redo

Viewport
  RMB         ViewportNavigate
  RMB+W       ViewportMoveForward
  RMB+S       ViewportMoveBackward
  RMB+A       ViewportMoveLeft
  RMB+D       ViewportMoveRight
  RMB+Q       ViewportMoveDown
  RMB+E       ViewportMoveUp
  RMB+Shift   ViewportSpeedBoost
  MouseWheel  ViewportAdjustFov
  F           ViewportFocusSelection

Tools
  Q           Select
  W           Translate
  E           Rotate
  R           Scale
```

## 12.5 Context 优先级

```text
Modal
TextEditing
Gizmo
Viewport
Workspace
Global
```

## 12.6 规则

```text
Trigger action 触发一次。
Continuous action 维持状态。
Repeat keydown 不连续触发 Undo/Redo。
文本输入捕获时不触发全局快捷键。
Viewport navigation 只在 viewport 内激活。
SDL modifier bit 包装成 editor modifier abstraction。
```

---

# 13. E6.6 — ViewportNavigationTool

## 13.1 目的

实现标准 editor fly camera。

## 13.2 扩展 Camera State

```cpp
struct EditorViewportCameraState {
    math::float3 position{0.0F, 2.0F, -6.0F};
    float yawRadians = 0.0F;
    float pitchRadians = 0.0F;
    float verticalFovRadians = math::DegreesToRadians(60.0F);
    float nearPlane = 0.1F;
    float farPlane = 1000.0F;

    float moveSpeed = 5.0F;
    float boostMultiplier = 4.0F;
    float mouseSensitivity = 0.0025F;
    float fovStepRadians = math::DegreesToRadians(2.0F);
};
```

## 13.3 行为

```text
RMB down inside Viewport
  enter navigation mode

RMB drag
  mouse dx -> yaw
  mouse dy -> pitch

RMB + W/S/A/D
  move forward/back/left/right

RMB + Q/E
  move down/up

RMB + Shift
  speed boost

Mouse wheel in Viewport
  adjust FOV

RMB up
  exit navigation mode
```

## 13.4 Clamp

```text
pitch: [-89°, +89°]
FOV: [20°, 90°]
nearPlane: > 0
farPlane: > nearPlane
moveSpeed: finite positive
```

## 13.5 规则

```text
Camera 是 editor runtime state。
Camera 不进入 SceneWorld。
Camera 不序列化。
Navigation 激活时消费对应事件。
ImGui text input 捕获时阻止 navigation。
ViewportPanel rect 是唯一激活区域。
```

---

# 14. E6.7 — ViewportOverlay Grid

## 14.1 目的

添加正式 editor overlay 路径，用于 grid floor 和未来 debug visualization。

## 14.2 Debug Draw 数据模型

```cpp
struct EditorDebugLineVertex {
    math::float3 position;
    math::float4 color;
};

class EditorDebugDrawList {
public:
    void AddLine(math::float3 a, math::float3 b, math::float4 color);
    void AddGridXZ(float spacing, std::int32_t halfLineCount);
    void Clear();
};
```

## 14.3 推荐渲染路径

E6 推荐做真实 3D overlay pass：

```text
Scene geometry pass
Editor overlay grid pass
Tonemap pass
ViewportColor -> ImGui::Image
```

## 14.4 Grid 内容

```text
XZ floor grid
Major / minor lines
World origin highlight
X axis line
Z axis line
Optional small axis marker
```

## 14.5 规则

```text
Grid 是 editor-only visualization。
Grid 不创建 SceneWorld entity。
Grid 不进 SceneSerializer。
Grid 颜色来自 theme role。
Overlay path 未来服务 physics collider / light icon / camera frustum / navmesh / selection outline。
```

---

# 15. E6.8 — ImGuizmo Adapter + Transform Tools

## 15.1 目的

通过 Duct adapter 接入 ImGuizmo，让 Transform Gizmo 成为 ToolManager 的一部分，而不是散落在 app/render path 层。

## 15.2 新 adapter

```text
engine/ui/editor_widgets/
  editor_gizmo.h
  editor_gizmo.cpp
  editor_view_gizmo.h
  editor_view_gizmo.cpp
```

## 15.3 EditorGizmo API

```cpp
enum class EditorGizmoOperation {
    Translate,
    Rotate,
    Scale,
};

enum class EditorGizmoMode {
    Local,
    World,
};

struct EditorGizmoDrawDesc {
    math::float4x4 view;
    math::float4x4 projection;
    math::float4x4 objectMatrix;
    EditorGizmoOperation operation;
    EditorGizmoMode mode;
    EditorViewportRect viewportRect;
    bool snapEnabled = false;
    math::float3 snapValue{};
};

struct EditorGizmoResult {
    bool hovered = false;
    bool active = false;
    bool started = false;
    bool changed = false;
    bool ended = false;
    math::float4x4 objectMatrix{};
};

class EditorGizmo {
public:
    [[nodiscard]] auto Draw(const EditorGizmoDrawDesc& desc)
        -> Result<EditorGizmoResult>;
};
```

## 15.4 Tool 对接

```text
TranslateTool
  uses EditorGizmo Translate

RotateTool
  uses EditorGizmo Rotate

ScaleTool
  uses EditorGizmo Scale
```

## 15.5 Transform Matrix Helper

```cpp
[[nodiscard]] auto ComposeTransformMatrix(const scene::Transform& transform)
    -> Result<math::float4x4>;

[[nodiscard]] auto DecomposeTransformMatrix(const math::float4x4& matrix)
    -> Result<scene::Transform>;
```

## 15.6 ViewGizmo

E6 可先做 draw-only seam：

```text
Viewport 右上角 orientation gizmo
后续支持点击切换 Front / Back / Left / Right / Top / Bottom
```

## 15.7 规则

```text
ImGuizmo header 只出现在 editor_widgets implementation。
Tool code 只使用 EditorGizmo。
Scene mutation 走 transaction / command。
Selection 来自 editor framework。
Entity identity 使用 SceneEntityId。
Matrix decomposition failure 返回 Err。
Transform dirty 协议必须执行。
```

---

# 16. E6.9 — Future UI Panel Stubs

## 16.1 目的

提前占住长期模块边界，验证 panel registry、layout、menu visibility、theme 是否可扩展。

## 16.2 Stub panels

```text
Content Browser
Profiler
Graph Editor
Sequencer
```

## 16.3 Stub 内容

每个 stub panel 显示：

```text
Panel name
Module status
Future owner target
Required future dependencies
```

## 16.4 Future module targets

```text
duct_editor_content
duct_editor_profiler
duct_editor_graph
duct_editor_timeline
duct_editor_material
duct_editor_blueprint
```

## 16.5 规则

```text
Stub panel 明确标识 planned。
Stub panel 不宣称功能完成。
Stub panel 有稳定 panel id。
Stub panel 可通过 menu 显示/隐藏。
```

---

# 17. Asset Browser / Content Layer 预留

E6 不做完整 Asset Browser，但要留接口。

## 17.1 未来概念

```text
AssetBrowserPanel
AssetThumbnailCache
AssetFieldWidget
AssetDragPayload
ContentTree
SearchFilter
AssetImportAction
ProjectContentRootBoundary
```

## 17.2 规则

```text
Asset Browser 必须尊重 project content root。
Asset reference 使用稳定 asset identity。
File dialog 不绕过 project path policy。
Thumbnail cache 是 editor-side cache，不是 runtime resource identity。
Drag/drop payload 使用 Duct typed payload。
```

---

# 18. 错误处理和 Diagnostics

## 18.1 原则

所有 fallible editor platform 操作返回 `Result<T>` 或 `Result<void>`。

## 18.2 可见 Diagnostics

```text
Status bar message
Console panel log
Blocking modal error
Non-blocking warning list
```

## 18.3 错误类型

```text
Theme apply failed
Layout load failed
Layout save failed
Project open failed
Project path validation failed
Document save failed
Command apply failed
Transaction cancel failed
Gizmo matrix decomposition failed
Viewport overlay render failed
Vendor adapter unavailable
```

## 18.4 Recovery Report

```cpp
struct EditorRecoveryReport {
    bool recovered = false;
    std::string message;
    ErrorCode originalError;
    EditorRecoveryAction action;
};
```

示例：

```text
User layout corrupted
  report error
  load built-in default
  status bar shows recovery

Recent project missing
  mark entry invalid
  keep list editable

Optional stub panel unavailable
  show disabled panel diagnostic
```

---

# 19. 测试策略

## 19.1 Unit Tests

```text
EditorPanelRegistry
EditorMenuRegistry
EditorCommandRegistry
EditorLayoutManager
EditorInputSystem action resolution
EditorInputContextStack priority
EditorProjectSession path derivation
SceneDocument dirty/save state
SetTransformCommand apply/revert
EditorTransaction commit/cancel
Theme token lookup
Vendor adapter compile boundary
```

## 19.2 Integration Tests

```text
Editor startup with project
Editor startup without project
Project default scene document creation
Save active scene document
Undo/redo through document command stack
Viewport panel registration
Menu command execution
Dock layout reset
```

## 19.3 GPU / Editor Smoke Tests

```text
Editor render path creates viewport texture
ImGui swapchain pass renders
Viewport resize updates render size
Grid overlay produces visible draw path
```

## 19.4 Compile-boundary Tests

```text
ImGuizmo include limited to editor_widgets implementation
imnodes include limited to future graph adapter
ImPlot include limited to allowed adapter
editor_framework does not depend on editor_app
editor_ui does not depend on ECS/Scene
```

## 19.5 Manual Verification

```text
Launch editor without project
Launch editor with project
Open project launcher
Create new project
Save scene
Modify Transform in Inspector
Undo/redo Inspector edit
Move viewport camera with RMB + WASD
Adjust FOV with wheel
Show grid
Select entity in Hierarchy
Use Translate/Rotate/Scale gizmo
Undo/redo gizmo transform
Reset layout
Restart editor and layout persists
```

---

# 20. CMake Target 建议

## 20.1 当前目标

```text
duct_imgui_backend
duct_editor_ui
duct_editor_framework
duct_editor_panels
duct_editor_widgets
duct_editor_app
```

## 20.2 新增或扩展目标

```text
duct_imgui_theme
duct_editor_tools
duct_editor_project
duct_editor_documents
```

## 20.3 依赖建议

```text
duct_imgui_theme
  depends: duct_core, imgui

duct_editor_widgets
  depends: duct_core, duct_imgui_theme, duct_editor_framework, imgui
  private optional: ImGuizmo, ImViewGizmo, ImPlot

duct_editor_tools
  depends: duct_core, duct_scene, duct_editor_framework, duct_editor_widgets

duct_editor_documents
  depends: duct_core, duct_scene, duct_serialization, duct_editor_framework

duct_editor_project
  depends: duct_core, duct_editor_documents

duct_editor_app
  depends: duct_application, duct_imgui_backend, duct_imgui_theme,
           duct_editor_framework, duct_editor_panels, duct_editor_widgets,
           duct_editor_tools, duct_editor_project, duct_editor_documents
```

## 20.4 边界规则

```text
duct_editor_app 可以依赖 application 层。
editor_framework / editor_widgets / editor_tools 尽量避免 application 依赖。
editor_ui 保持不依赖 ECS / Scene。
third-party UI headers 只在对应 private implementation。
```

---

# 21. 持久化状态规划

## 21.1 User State

```text
UserConfig/Duct/Editor/
  layout.ini
  keymap.json
  recent_projects.json
  editor_settings.json
```

## 21.2 Per-project User State

```text
UserConfig/Duct/Editor/projects/<ProjectId>/
  layout.ini
  keymap.json
  session.json
```

## 21.3 Project-recommended Editor State

```text
<ProjectRoot>/.duct/editor/
  default_layout.ini
  project_editor_settings.json
```

## 21.4 规则

```text
User state 是本地偏好。
Project-recommended settings 可以提交仓库。
Scene/resource identity 不依赖 user state。
Layout 损坏不影响项目数据。
Keymap 损坏不阻断项目加载。
Recovery 必须可见。
```

---

# 22. 风险清单

## 22.1 EditorRenderPath 继续膨胀

风险：继续往 render path 堆功能，后续难以维护。
措施：先引入 EditorHost 和 service container。

## 22.2 第三方 UI 泄漏

风险：ImGuizmo / ImPlot / imnodes 头文件散落到 app、framework、panels。
措施：Vendor matrix + adapter-only include boundary。

## 22.3 主题割裂

风险：每个 panel 自己写颜色和 spacing。
措施：duct_imgui_theme + design tokens。

## 22.4 Undo/Redo 分裂

风险：Inspector、Gizmo、Graph、Sequencer 各自实现 undo。
措施：Document-owned command stack + transaction model。

## 22.5 Project path 越界

风险：Editor file UI 写出 project boundary。
措施：ProjectSession + project path resolver。

## 22.6 Runtime handle 持久化

风险：Command 或 Document 存 EntityHandle。
措施：SceneEntityId / DocumentId 作为 identity。

## 22.7 输入冲突

风险：文本输入、Viewport navigation、快捷键、Gizmo 争抢事件。
措施：Action map + context stack + ImGui capture priority。

## 22.8 过早启用 Multi-Viewport

风险：平台层/RHI 层多窗口能力不足。
措施：E6 继续关闭 ViewportsEnable，多窗口进入后续平台批次。

## 22.9 Stub 被误认成功能

风险：Content Browser / Graph / Sequencer stub 被当成完成。
措施：Stub panel 明确显示 planned status 和 future owner target。

---

# 23. 不可违反规则

```text
禁止 silent fallback。
禁止第三方 UI 头文件越过 adapter 边界。
禁止 editor-only entity 进入 scene serialization。
禁止 runtime EntityHandle 进入 undo command。
禁止 path hash 作为 project / asset identity。
禁止绕过 project path validation 直接写文件。
禁止 panel 自己维护独立调色板。
禁止 scene 持久修改绕过 command / transaction。
禁止无效 camera state 触发隐藏默认 camera。
禁止在 E6 启用 ImGui Multi-Viewport。
禁止 editor_framework 依赖 editor_app。
禁止 editor_ui 依赖 ECS / Scene。
禁止用快捷键临时代替 continuous input system。
禁止文档宣称未实现功能已完成。
```

---

# 24. E6 完成标准

E6 完成时必须满足：

```text
Editor 启动后使用 Duct Industrial Graphite theme。
EditorHost 成为 editor 内部服务 owner。
Panel 通过 registry 注册和绘制。
Main menu 通过 command registry 执行命令。
Dock layout 有 deterministic default 和 reset。
Project session panel 能显示当前项目。
SceneDocument 包住当前 defaultScene。
Save / dirty / undo / redo 通过 document boundary 工作。
Input actions 支持 global / viewport contexts。
RMB + mouse 控制 editor camera。
WASD / QE / Shift 控制 editor camera movement。
Mouse wheel 调整 viewport FOV。
Grid floor 在 viewport 中显示。
ImGuizmo transform tool 能操作选中实体。
Gizmo 拖拽生成一次 undo command。
Undo/redo 能恢复 gizmo transform。
第三方 UI headers 保持 adapter-contained。
Content Browser / Profiler / Graph / Sequencer stubs 存在。
测试覆盖 registry / input / document / transaction / transform command。
架构文档更新。
实现完成后更新 CODEBASE_REALITY。
```

---

# 25. 推荐实现顺序

```text
PR 1: E6.0 Vendor audit + spec skeleton
PR 2: E6.1 duct_imgui_theme
PR 3: E6.2 EditorHost extraction
PR 4: E6.3 Panel/Menu/Command registries
PR 5: E6.4 ProjectSession + SceneDocument
PR 6: E6.5 EditorInputSystem
PR 7: E6.6 ViewportNavigationTool
PR 8: E6.7 ViewportOverlay grid
PR 9: E6.8 ImGuizmo adapter + transform tools
PR 10: E6.9 stubs + docs + CODEBASE_REALITY update
```

每个 PR 都要能独立 build / test / review。

---

# 26. E6 后路线

```text
E7 Platform Multi-Window + ImGui Viewports
E8 Asset Browser + Thumbnail Cache
E9 Mouse Picking + Selection Outline
E10 Material Editor
E11 Graph Editor Foundation
E12 Blueprint Editor Foundation
E13 Timeline / Sequencer Foundation
E14 Profiler / Debugging UI
E15 Play Mode / Edit Mode World Split
E16 Prefab Editing
```

E6 负责搭 spine。后续系统通过 module / panel / tool / command / document / menu 注册进 editor platform。

---

# 27. 最终建议

E6 要按 Editor 永久主干来做。

可见功能是：theme、Docking、project session、viewport navigation、grid、gizmo。
真正价值是：document model、tool manager、action map、panel registry、command registry、vendor isolation、theme tokens、EditorHost lifecycle。

这能避免第一版 editor 变成 prototype trap，让 Duct Engine 从一开始就拥有长期扩展的工业级 Editor Platform。
