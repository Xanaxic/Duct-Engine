<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr4 — E6.2 EditorHost 抽离（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §7（E6.2 全文）、§1.3（当前问题）、§25 PR 4。
> 本 PR 在 §25 序列里是 **PR 4**，建议在 PR 3（theme）之后做（EditorHost 初始化时 apply theme）。
> 与 PR 5b（LayoutManager）的关系：本 PR 的 EditorHost 预留 `EditorLayoutManager*` slot（nullptr 占位，
> 同其它"后续 PR"服务）；`Load`/`Save` 在 `Initialize`/`Shutdown` 的调用由 **PR 5b 接入**（PR 5b 落地时填 slot + 接线）。
> 本 PR 不依赖 PR 5b 合入即可 build/test（slot 为 nullptr 时 layout 走旧行为或 BuiltInDefault）。
> 它把 `EditorRenderPath` 里聚集的 editor 内部状态抽到 `EditorHost` 服务容器，让 RenderPath 回归 RenderPath 边界。
> **本 PR 是纯 harden / 拆 god-class，editor 行为必须等价，不改功能、不加新能力。**

---

## 0. 范围

### 0.1 范围内

- 新增 `EditorHost` 类：editor 内部服务容器。
- 把 `EditorRenderPath` 当前聚集的职责拆给 `EditorHost`：panel 状态、menu 绘制、save/undo/redo 编排、
  viewport camera、event 路由的 editor 侧、edit context bridge、reflection context。
- `EditorRenderPath` 保留：`ScenePreviewRenderPath`、`ImGuiBackend`、viewport texture registration、`EditorHost` ownership。
- 实现 `EditorServices` borrowed-services 模式（每帧传入，避免全局单例）。
- 实现 `EditorHost` 生命周期：`Initialize` / `BeginEditorFrame` / `Draw` / `EndEditorFrame` / `HandleEvent` / `Shutdown`。
- 在初始化顺序里调 PR 3 三段式 theme API（`MakeThemeSource → ResolveThemeTokens → ApplyThemeToImGuiStyle`，依赖 PR 3）。
- editor 行为等价：DockSpace、Viewport、Hierarchy、Inspector 写回、Undo/Redo、project 默认场景加载/保存全部不回归。

### 0.2 范围外

- ❌ 不引入 Panel/Menu/Command registry（那是 PR 5）——本 PR 只搬现有 panel/menu 逻辑进 EditorHost，不注册化。
- ❌ 不引入 ProjectSession / SceneDocument（那是 PR 6c）——本 PR 保持现有 project/scene binding 形态。
- ❌ 不引入 EditorInputSystem / action map（那是 PR 7b）——event 路由保持现有 ImGui→Viewport→global 优先级。
- ❌ 不改渲染路径（frame graph / scene passes 不动）。
- ❌ 不启用 ImGui Multi-Viewport（§22.8 风险，E6 继续关闭）。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules 第 2 条（层级纪律）、Code Conventions、第 7 条（验证）。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 EditorRenderPath 当前真实职责。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §1.3（当前问题：EditorRenderPath 职责清单）、
   §7（EditorHost 全文）、§22.1（god-class 膨胀风险）、§25 PR 4 gate。
4. 现状核对（只读，逐一确认 RenderPath 当前承载的职责）：
   - `editor-app/` EditorRenderPath 实现（ScenePreviewRenderPath / ImGuiBackend / ViewportPanel /
     EditorReflectionContext / HierarchyPanel / InspectorPanel / EditContext / SceneSerializer /
     EditorSceneBinding / ViewportCamera / Main menu / Save / Undo / Redo / Event routing）。
   - `engine/ui/editor_framework/edit_context.h`（EditContext 当前形态）。
   - `engine/ui/editor_framework/editor_reflection_context.h`（reflection 当前形态）。

### 1.2 完成后报告

- 被改文件清单（EditorHost 新增 / RenderPath 瘦身 / 调用点改）。
- 声明：EditorRenderPath 明显瘦身；EditorHost owns editor services；无缓存失效 EngineContext pointer。
- editor 行为等价性确认（手测清单：§6 全部通过）。
- §5 验收清单逐条勾选。

---

## 2. 当前问题（plan §1.3）

`EditorRenderPath` 当前聚集太多职责：

```text
ScenePreviewRenderPath / ImGuiBackend / ViewportPanel / Viewport sampler/UiTextureId /
EditorReflectionContext / HierarchyPanel / InspectorPanel / EditContext / SceneSerializer /
EditorSceneBinding / ViewportCamera / Main menu drawing / Save/Undo/Redo / Event routing.
```

继续加 Theme / Project Launcher / Panel Registry / Input System / Grid / Gizmo / Asset Browser 会变成上帝类。

---

## 3. 目标 ownership（plan §7.2）

```text
EditorRenderPath
  owns:
    ScenePreviewRenderPath
    ImGuiBackend
    EditorHost
    viewport texture registration resources

EditorHost
  owns:
    EditorWorkspace          （E6 内 EditorHost 内部概念，非独立 PR 交付；见 §3.1 注）
    EditorProjectSession     （后续 PR 6c）
    EditorDocumentRegistry   （后续 PR 6c）
    EditorPanelRegistry      （后续 PR 5）
    EditorMenuRegistry       （后续 PR 5）
    EditorCommandRegistry    （后续 PR 5）
    EditorInputSystem        （后续 PR 7b）
    EditorToolManager        （后续 PR 8/9）
    EditorThemeRuntimeStore   （PR 3 theme runtime store；EditorHost owns 实例，slot 指向它）
    EditorReflectionContext  （从 RenderPath 搬入）
    EditContext bridge       （从 RenderPath 搬入）
```

> 本 PR 只搬已存在的职责（reflection / edit context / panel 状态 / menu / save 编排 / viewport camera /
> event 路由 editor 侧）。标注"后续 PR"的 registry / session / tool manager 留空占位（前向声明 / nullptr），
> 不在本 PR 实现——它们各自的 PR 接入时填充。

### 3.1 EditorWorkspace 在 E6 的处理（A3 决策）

> plan §7.2 列了 `EditorWorkspace` 但全文未定义它，也无 spec 实现它。为避免悬空引用，钉死 E6 处理方式：

```text
E6 范围内 EditorWorkspace 不是独立交付物，而是 EditorHost 内部对"当前布局 + 已打开 panel 集合"的分组状态。
本 PR 不建单独的 EditorWorkspace 类/target；其状态由 EditorHost 直接持有（panel open 状态由 PR5 registry +
PR5b layout manager 管理）。若未来 Workspace 演化成多 workspace 切换 / per-workspace 布局隔离等独立概念，
再开 spec 单独实现——那是 post-E6。
```

本 PR 不为 EditorWorkspace 建类；上述 ownership 列表里的条目是状态分组，不是要实现的类型。

---

## 4. API（plan §7.3）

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

> 实现定义的 context/desc bag（签名出现但不展开字段，由本 PR 接线时设计内容）：
> `EditorHostDesc`（Initialize 时的配置：project 路径 / engine resource root 等）、
> `EditorFrameDesc`（BeginFrame 时的帧级输入：dt / viewport size 等）、
> `EditorDrawContext`（Draw 时的绘制输入：含 EditorServices borrowed 指针 + ImGui draw data 位置）。
> 这些是运行时数据包，非持久契约；本 PR 按实际需要填字段。

---

## 5. EditorServices（plan §7.4，避免全局单例）

```cpp
struct EditorServices {
    EditorProjectSession* projectSession = nullptr;       // PR 6c 填充
    EditorDocumentRegistry* documents = nullptr;          // PR 6c 填充
    EditorPanelRegistry* panels = nullptr;                // PR 5 填充
    EditorMenuRegistry* menus = nullptr;                  // PR 5 填充
    EditorCommandRegistry* commands = nullptr;            // PR 5 填充
    editor_framework::EditorLayoutManager* layout = nullptr;  // PR 5b 填充
    EditorInputSystem* input = nullptr;                   // PR 7b 填充
    EditorToolManager* tools = nullptr;                   // PR 8/9 填充
    imgui_theme::EditorThemeRuntimeStore* theme = nullptr;  // PR 3 填充（EditorHost owns store 实例，slot 指向它）
    editor_framework::EditorReflectionContext* reflection = nullptr;
    editor_framework::EditContext* editContext = nullptr;
};
```

每帧传入 borrowed services。本 PR 只填 `theme / reflection / editContext`，其余 nullptr（后续 PR 填）。

### 5.1 服务分类与 nullptr 规则（P1 修订：细化"nullptr 调用报错"避免 PR4 在后续 PR 前无法通过）

```text
Required in PR 4（本 PR 必须填，nullptr = 初始化失败）：
  theme / reflection / editContext

Optional future slot（本 PR 为 nullptr，后续 PR 填）：
  layout（PR 5b）/ panels（PR 5）/ menus（PR 5）/ commands（PR 5）/
  input（PR 7b）/ tools（PR 8/9）/ documents（PR 6c）/ projectSession（PR 6c）

Unavailable service access（optional slot 为 nullptr 时被调用）：
  返回 Result Err + service name（显式报错，不静默跳过）。

Feature draw path（panel/tool 需要某 service 时）：
  先检查 capability（slot != nullptr）再调；nullptr 时走降级路径（如 stub panel 不依赖 documents）。
  这让 PR 4 在 PR 5/5b/6c/7b 合入前独立 build/test：optional slot nullptr 时 feature 降级，不崩。
```

---

## 6. 生命周期（plan §7.5）

```text
EditorRenderPath::Create
  create ScenePreviewRenderPath
  create ImGuiBackend object
  create EditorHost object
  initialize EditorHost non-GPU services

First Tick
  initialize ImGuiBackend
  apply theme（PR 3 三段式：MakeThemeSource → ResolveThemeTokens → ApplyThemeToImGuiStyle）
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

初始化顺序（plan §6.9 + PR 3 §4 三段式 theme API）：

> P1 修订：原顺序"Create context → Apply theme → Configure fonts → Build atlas"把 apply theme 放在 atlas 之前，
> 与 PR 3 三段式契约冲突——`ResolveThemeTokens` 需要 `IEditorFontResolver`，而 resolver 只有在 atlas build 后才可用。
> 当前真实 backend `Initialize` 是 context → platform input → texture registry → font atlas build/upload →
> font texture id 注册 → renderer，没有给"context 已有但 atlas/resolver 可用"的阶段留 hook。
> 修正后的顺序（apply theme 必须在 atlas build 之后、首次 NewFrame 之前）：

```text
Create ImGui context
  -> Configure fonts and icon ranges
  -> Build font atlas（font texture upload + id 注册；此时 IEditorFontResolver 可用）
  -> Initialize platform input
  -> Initialize texture registry
  -> Initialize renderer
  -> MakeThemeSource(DuctIndustrialGraphite) -> EditorThemeSourceTokens
  -> ResolveThemeTokens(source, fontResolver, dpiScale) -> EditorThemeRuntimeTokens
  -> themeStore.Apply(runtimeTokens)              // 写 store（runtime token owner）
  -> ApplyThemeToImGuiStyle(runtimeTokens)        // 写 ImGuiStyle（只写 style，不碰 store）
  -> first NewFrame()
```

> 关键：`ApplyThemeToImGuiStyle` 在 **atlas build 之后、first NewFrame 之前**。
> 若 ImGuiBackend 的现有 `Initialize` 没有暴露"atlas built 但尚未 NewFrame"的 hook，
> 本 PR 须在该 hook 处插入 theme apply 调用点（不重排 backend 内部步骤，只在 atlas-done 后加 theme apply 阶段）。

> LayoutManager Load/Save 在 Initialize/Shutdown 的调用由 **PR 5b 接入**（PR 5b 填 EditorHost 的
> `EditorLayoutManager*` slot 并接线）。本 PR 的 EditorHost 生命周期六阶段已定义，
> 但 LayoutManager slot 在 PR 5b 合入前为 nullptr——此时 layout 走旧行为或 BuiltInDefault，不阻塞本 PR build/test。
> `io.IniFilename = nullptr` 也由 PR 5b 落地（PR 5b 钉死它为 dock 状态单一所有者契约）。

---

## 7. 规则（plan §7.6）

```text
EditorHost 不拥有 EngineContext。
EditorHost 不缓存短生命周期 borrowed pointer。
EditorHost deterministic shutdown。
初始化失败返回 Result Err。
EditorHost 不吞掉缺失服务（nullptr service 调用时显式报错，不静默跳过）。
EditorRenderPath 不继续扩展成 feature container。
```

---

## 8. 验收清单（plan §25 PR 4 gate）

- [ ] `EditorHost` 类已落地，owns editor services（reflection / edit context / theme runtime / panel 状态 / menu / save 编排 / viewport camera / event 路由 editor 侧）。
- [ ] `EditorRenderPath` 明显瘦身，不再直接持有上述 editor 服务。
- [ ] `EditorServices` borrowed 模式已实现，每帧传入，无全局单例。
- [ ] `EditorHost` 生命周期六阶段已实现（Initialize / BeginFrame / Draw / EndFrame / HandleEvent / Shutdown）。
- [ ] 初始化顺序里调 PR 3 三段式 theme API（`MakeThemeSource → ResolveThemeTokens → ApplyThemeToImGuiStyle`）。
- [ ] 无缓存失效 `EngineContext` pointer（不存 borrowed pointer 跨帧）。
- [ ] editor 行为等价：DockSpace / Viewport / Hierarchy / Inspector 写回 / Undo/Redo / project 默认场景加载+保存 / 无项目 Save 显式失败。
- [ ] 初始化失败返回 `Err`，不静默继续。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。
- [ ] archmap check 同步。

---

## 9. 行为等价手测清单（plan §19.5 子集）

```text
Launch editor without project -> 空场景，Save 不可用
Launch editor with project -> 默认场景加载
Modify Transform in Inspector -> 写回生效
Undo/redo Inspector edit -> Ctrl+Z / Ctrl+Y 等价
Viewport 显示正常
DockSpace 布局正常
```

---

## 10. 反捷径护栏（本 PR 专属）

1. **不许在本 PR 引入 registry / session / document / input system。** 本 PR 是纯 harden——把现有逻辑搬进
   EditorHost，不加新能力。registry 在 PR 5、session/document 在 PR 6c、input 在 PR 7b。提前引入会越界扩大重构。
2. **不许缓存 `EngineContext` borrowed pointer 跨帧。** §7.6 明确：EngineContext 由 app 拥有，
   EditorHost 每帧通过参数收到，不存成员。存了就是 use-after-free 风险。
3. **不许让 EditorHost 吞掉缺失服务。** `EditorServices` 里 nullptr 的 service 被调用时显式报错，
   不静默跳过——否则后续 PR 接入时问题被掩盖。
4. **不许让 EditorRenderPath 继续膨胀。** 本 PR 的核心目标就是拆 god-class。新功能要进 EditorHost 或其 owns 的服务，
   不是塞回 RenderPath。
5. **不许改 editor 行为。** 本 PR 是等价重构。任何"顺手改个 bug / 优化个流程"都应单独 PR，不混进 harden。
6. **不许启用 ImGui Multi-Viewport。** §22.8：平台层/RHI 多窗口能力不足，E6 继续关闭 `ViewportsEnable`。

---

## 11. 完成定义（DoD）

1. `EditorHost` 已落地，editor 服务已从 RenderPath 搬入。
2. `EditorRenderPath` 瘦身，只保留 RenderPath 边界 + ImGuiBackend + ScenePreview + EditorHost ownership。
3. editor 行为等价，手测清单全过。
4. 无缓存失效指针，初始化失败返回 Err。
5. §8 验收清单全绿。
6. 后续提示：PR 5 把 panel/menu/command 注册化接入 EditorHost；PR 6c 接入 ProjectSession/DocumentRegistry；
   PR 7b 接入 EditorInputSystem；PR 8/9 接入 ToolManager。
