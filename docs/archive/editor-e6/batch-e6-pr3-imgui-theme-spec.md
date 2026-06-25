<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# batch-e6-pr3 — E6.1 Duct ImGui Theme（可执行 spec）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-23
> 上游：`docs/plans/batch-e6-editor-platform-foundation-plan.md` §6（E6.1 全文）、§25 PR 3。
> 本 PR 在 §25 序列里是 **PR 3**，不依赖任何其它 PR（与 PR 1/PR 2 并行）。
> 它新增 `duct_imgui_theme` 模块，把 Editor 视觉系统正式模块化为 data-driven design token 系统。
> **本 PR 只做 theme 模块 + token 数据模型 + 内置主题工厂，不做用户自定义主题、不做 icon font 运行时加载（font atlas 接线在 imgui_backend）。**

---

## 0. 范围

### 0.1 范围内

- 新增 CMake target `duct_imgui_theme`，依赖 `duct_core` + `imgui`。
- 实现 token 数据模型：源 token（可序列化）+ 运行时 token（含 font 句柄，不可持久化）两层分离。
- 实现 Color / Spacing / Font / Icon role 枚举 + 对应 `kEditor<Role>Count` 哨兵。
- 实现 `MakeDuctIndustrialGraphiteSource()`（内置主题源 token 工厂，纯数据）。
- 实现 `IEditorFontResolver` 接口（由 imgui_backend / font atlas owner 实现）。
- 实现 `ResolveThemeTokens(src, fonts, dpiScale) -> Result<RuntimeTokens>`。
- 实现 `ApplyThemeToImGuiStyle(const EditorThemeRuntimeTokens&) -> Result<void>`（写 `ImGuiStyle` + 注册 theme runtime 供 grid/gizmo 读）。
- **公共 API 是三段式**（见 §4）：`MakeSource → ResolveTokens → ApplyToStyle`。
  不提供单参 `ApplyEditorTheme(desc)` 便捷函数——它无法 honor"必须显式传 resolver"
  （source + dpiScale 单独造不出 ImFont*），会逼出隐藏全局或静默 fallback。
- 查表访问器 `Color(t, role)` / `Spacing(t, role)`。
- 新增测试 `duct_test_imgui_theme`。

### 0.2 范围外

- ❌ 不实现用户自定义主题（反序列化源 token）——后续批次。
- ❌ 不实现 icon font 的运行时加载 / atlas 构建——那是 `imgui_backend` / font atlas owner 的职责。
  本 PR 只定义 `EditorFontSpec`（源层名称）和 `EditorFontBinding`（运行时句柄）+ `IEditorFontResolver` 接口。
- ❌ 不把 theme apply 接入 EditorRenderPath / EditorHost 启动流程——那是 PR 4 的事。本 PR 只提供 API + 测试。
- ❌ 不实现 grid / gizmo 颜色读取——它们在 PR 8 / PR 9 通过运行时 token 查表访问器读取，本 PR 只提供访问器。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` —— Non-Negotiable Rules、Code Conventions（namespace `duct::imgui_theme`）。
2. `docs/architecture/CODEBASE_REALITY.md` —— 确认 imgui_backend 当前 font atlas / texture registry 形态。
3. `docs/plans/batch-e6-editor-platform-foundation-plan.md` §6（theme 全文 + §6.5.1 token 数据模型修订）、
   §4（分层：imgui_theme 在 L2）、§20.3（`duct_imgui_theme` 依赖建议）。
4. 现状核对（只读）：
   - `engine/ui/imgui_backend/`（ImGuiFontAtlas / ImGuiContextOwner 当前形态——font resolver 实现者）。
   - `engine/ui/editor_framework/`（确认无现成 theme 代码）。

### 1.2 完成后报告

- 被改文件清单（新增模块 + CMake + 测试）。
- 声明：theme 是 data-driven token 表，不是 hardcode switch；源 token 与运行时 token 两层分离。
- §5 验收清单逐条勾选。
- `ResolveThemeTokens` 在 resolver Err 时返回 `Err` 确认；`ApplyThemeToImGuiStyle` 成功路径确认。

---

## 2. 新模块结构（P0 修订：三段式 API 统一到 public header，无旧 API 残留）

```text
engine/ui/imgui_theme/
  CMakeLists.txt
  imgui_theme.h              （公共 API：MakeThemeSource, ResolveThemeTokens, ApplyThemeToImGuiStyle,
                              EditorThemeId, EditorThemeSourceTokens, EditorThemeRuntimeTokens,
                              IEditorFontResolver, EditorFontSpec, EditorFontBinding,
                              EditorThemeRuntimeStore, Color/Spacing 访问器）
  imgui_theme.cpp
  imgui_theme_tokens.h       （EditorColorRole / EditorSpacingRole / EditorFontRole / EditorIconRole 枚举
                              + kEditor<Role>Count 哨兵 + EditorThemeSourceTokens / EditorThemeRuntimeTokens 定义）
  imgui_theme_colors.h       （EditorColorRole 枚举 + kEditorColorRoleCount —— 若 tokens.h 已含可合并）
  imgui_theme_internal.h     （MakeDuctIndustrialGraphiteSource 内部工厂实现细节，若需）
```

命名空间：`duct::imgui_theme`

CMake：`duct_imgui_theme` depends `duct_core`, `imgui`。

---

## 3. Token 数据模型（plan §6.5.1，data-driven，非 hardcode switch）

> 工业 theming 是数据驱动的 token 集（可序列化、可换肤、未来可加用户主题），不是 `.cpp` 里写死的 `switch(role)`。
> 三段式 API 职责：`MakeThemeSource`（取源 token）→ `ResolveThemeTokens`（解析运行时 token）→
> `ApplyThemeToImGuiStyle`（写 `ImGuiStyle` + 存入 `EditorThemeRuntimeStore` 供 grid/gizmo 读取）。
> 内置主题只是填一张源 token 表的工厂函数。

### 3.1 两层 token（必须分开）

```cpp
// 源 token：纯数据，可序列化，未来用户主题 = 反序列化这一层。
struct EditorFontSpec {
    std::string family;     // 如 "Inter" / "Roboto Mono"（字体族名，atlas owner 据此匹配）
    std::string style;      // 如 "Regular" / "Bold"
    float      sizePx = 14.0F;
};
// 运行时绑定：由 IEditorFontResolver 解析 EditorFontSpec 得到，含 ImFont* 句柄。
// 只在 ImGui context / font atlas 生命周期内有效，禁止持久化。
struct EditorFontBinding {
    ImFont* font = nullptr;   // 由 imgui_backend font atlas owner 解析填充
    // 后续若 icon font 需独立 atlas range，可扩展；E6 仅 ImFont*
};

struct EditorThemeSourceTokens {
    std::array<math::float4, kEditorColorRoleCount>   colors{};   // EditorColorRole -> RGBA
    std::array<float,        kEditorSpacingRoleCount> spacing{};  // EditorSpacingRole -> px
    std::array<char32_t,     kEditorIconRoleCount>    icons{};    // EditorIconRole -> 码点
    std::array<EditorFontSpec, kEditorFontRoleCount>  fonts{};    // family/style/size 名称，不含运行时句柄
    float rounding = 0.0F;
    float borderSize = 1.0F;
    float disabledAlpha = 0.5F;
};

// 运行时 token：apply 时由源 token + 已构建 font atlas 解析得到，含 ImFont* / 图标字体绑定。
// 只在 ImGui context / font atlas 生命周期内有效，禁止持久化。
struct EditorThemeRuntimeTokens {
    std::array<math::float4, kEditorColorRoleCount>   colors{};
    std::array<float,        kEditorSpacingRoleCount> spacing{};
    std::array<EditorFontBinding, kEditorFontRoleCount> fonts{};  // 已解析的 ImFont* / atlas 句柄
    std::array<char32_t,     kEditorIconRoleCount>    icons{};
    float rounding = 0.0F;
    float borderSize = 1.0F;
    float disabledAlpha = 0.5F;
};
```

> M4 修订原因：把两者混成一个结构又声称"POD 可序列化"，与持有 font 句柄自相矛盾。源 token 可序列化；
> 运行时 token 含 ImFont* 绑定 ImGui context 生命周期，不可持久化。

### 3.2 查表访问器

```cpp
[[nodiscard]] auto Color(const EditorThemeRuntimeTokens& t, EditorColorRole role) -> math::float4;
[[nodiscard]] auto Spacing(const EditorThemeRuntimeTokens& t, EditorSpacingRole role) -> float;
```

grid / gizmo / widget 统一走运行时 token，**禁止 panel 自己写常量**。

### 3.3 内置主题工厂

```cpp
[[nodiscard]] auto MakeDuctIndustrialGraphiteSource() -> EditorThemeSourceTokens;
```

纯数据，不碰 atlas。

### 3.4 Font 解析器接口

```cpp
class IEditorFontResolver {
public:
    virtual ~IEditorFontResolver() = default;
    [[nodiscard]] virtual auto ResolveFont(const EditorFontSpec& spec)
        -> Result<EditorFontBinding> = 0;
};
```

由 `imgui_backend` / font atlas owner 实现并在边界传入。

### 3.5 解析

```cpp
[[nodiscard]] auto ResolveThemeTokens(const EditorThemeSourceTokens& src,
                                       IEditorFontResolver& fonts,
                                       float dpiScale)
    -> Result<EditorThemeRuntimeTokens>;
```

必须显式传 resolver —— `src + dpiScale` 单独造不出 `ImFont*` / atlas 句柄。`dpiScale` 在此乘进 spacing/font。

---

## 4. 公共 API（三段式，显式 resolver）

> P1 修订：原 `ApplyEditorTheme(const EditorThemeDesc&)` 单参便捷 API 删除。
> 它无法显式传 `IEditorFontResolver`，与 §3.5"必须显式传 resolver"自相矛盾，
> 会逼执行者发明全局 font resolver 或静默 fallback（违反 no-silent-fallback）。
> 公共契约改为三段式，每段职责单一、可独立测试、无隐藏状态：

```cpp
namespace duct::imgui_theme {

enum class EditorThemeId {
    DuctIndustrialGraphite,
};

// (1) 取源 token：纯数据工厂，不碰 atlas / ImGui context。可离线序列化/换肤。
[[nodiscard]] auto MakeThemeSource(EditorThemeId id) -> Result<EditorThemeSourceTokens>;
//   E6 内置实现：MakeThemeSource(DuctIndustrialGraphite) == MakeDuctIndustrialGraphiteSource()。

// (2) 解析运行时 token：源 token + font resolver + dpiScale -> 含 ImFont* 的运行时 token。
//     必须显式传 resolver —— src + dpiScale 单独造不出 ImFont* / atlas 句柄。
//     resolver 返回 Err 时本函数返回 Err（不静默 fallback 到默认字体）。
[[nodiscard]] auto ResolveThemeTokens(const EditorThemeSourceTokens& src,
                                       IEditorFontResolver& fonts,
                                       float dpiScale)
    -> Result<EditorThemeRuntimeTokens>;

// (3) 写 ImGuiStyle：吃已解析的运行时 token，写 ImGuiStyle colors/spacing。
//     **只写 ImGuiStyle，不碰 store**（store 由调用方显式管理，见下方初始化顺序）。
//     需当前线程有 live ImGui context（调 ImGui::GetStyle()）。runtime token 不持久化。
[[nodiscard]] auto ApplyThemeToImGuiStyle(const EditorThemeRuntimeTokens& tokens) -> Result<void>;

// Theme runtime store：owning 当前运行时 token。PR 4 EditorHost owns 一个实例；
// PR 8 grid / PR 9 gizmo 通过 borrowed service 读取当前 token（Color/Spacing 访问器）。
// store.Apply 与 ApplyThemeToImGuiStyle 是分离的两步（见初始化顺序），无隐藏全局。
class EditorThemeRuntimeStore {
public:
    // 写入运行时 token（调用方在 ApplyThemeToImGuiStyle 后显式调，或测试直接调）。
    [[nodiscard]] auto Apply(const EditorThemeRuntimeTokens& tokens) -> Result<void>;
    // 读取当前 token（nullptr = 尚未 apply）。borrowed，不 transfer ownership。
    [[nodiscard]] auto Current() const noexcept -> const EditorThemeRuntimeTokens*;
};

// ---- 查表访问器（两套入口，分层明确） ----

// pure accessor：直接吃 token，unit test / 底层使用（不需 store）。
[[nodiscard]] auto Color(const EditorThemeRuntimeTokens& tokens, EditorColorRole role) -> math::float4;
[[nodiscard]] auto Spacing(const EditorThemeRuntimeTokens& tokens, EditorSpacingRole role) -> float;

// service accessor：从 store 读当前 token 后查 role。editor runtime（grid/gizmo）走此版本。
// store 为空（Current()==nullptr）时返回默认值 + diagnostic（不崩）。
[[nodiscard]] auto Color(const EditorThemeRuntimeStore& store, EditorColorRole role) -> math::float4;
[[nodiscard]] auto Spacing(const EditorThemeRuntimeStore& store, EditorSpacingRole role) -> float;

} // namespace duct::imgui_theme
```

> **Theme runtime owner**（P0 修订）：`EditorThemeRuntimeStore` 是运行时 token 的唯一 owner。
> PR 4 `EditorHost` owns 一个 `EditorThemeRuntimeStore` 实例（`EditorServices.theme` 指向它）。
> `ApplyThemeToImGuiStyle` **只写 ImGuiStyle**；`store.Apply(tokens)` **只写 store**。两步分离，无隐藏全局。
> PR 8 grid / PR 9 gizmo 通过 `EditorServices.theme` borrowed 指针 + service accessor `Color(store, role)` 读取颜色，**不自己存 token 副本**。
> store 生命周期 = EditorHost 生命周期；EditorHost shutdown 时 store 析构（runtime token 含 ImFont* 随 context 失效）。
>
> 访问器分层：runtime code（grid/gizmo/panel）只走 `Color(store, role)` service 版本；
> unit test 可直接测 `Color(tokens, role)` pure 版本（不需构造 store）。

> 调用顺序由 PR 4 EditorHost 初始化钉死（见 PR 4 §6 生命周期）：
> `Create ImGui context → Configure fonts/icon ranges → Build font atlas（resolver 可用）→
>  MakeThemeSource → ResolveThemeTokens → store.Apply(runtimeTokens) → ApplyThemeToImGuiStyle(runtimeTokens) → ... → first NewFrame`。
> **不**在 atlas build 之前 apply theme——那样 resolver 不可用，font binding 造不出。

---

## 5. Role 枚举（plan §6.6 / §6.7）

### 5.1 EditorColorRole

```cpp
enum class EditorColorRole {
    WindowBg, PanelBg, PanelBgAlt, PopupBg,
    Header, HeaderHovered, HeaderActive,
    Tab, TabHovered, TabActive,
    Border, BorderStrong,
    TextPrimary, TextSecondary, TextDisabled,
    Accent, AccentHovered, AccentActive,
    Warning, Error, Success,
    ViewportBg, GridMinor, GridMajor,
    GizmoX, GizmoY, GizmoZ,
    SelectionOutline,
};
// 必须有 kEditorColorRoleCount 末尾哨兵，保证表长与枚举同步。
```

### 5.2 EditorSpacingRole / EditorFontRole / EditorIconRole

```cpp
enum class EditorSpacingRole {
    PanelPadding, ItemSpacing, ToolbarPadding, InspectorRowHeight, DockTabPadding,
};
enum class EditorFontRole { Ui, Mono, Small, Icon };
enum class EditorIconRole {
    Save, Open, Search, Settings, Play, Pause, Stop,
    Translate, Rotate, Scale, Asset, Scene, Warning, Error,
};
// 每个都需对应 kEditor<Role>Count 哨兵。
```

> **EditorIconRole runtime wiring**（P2 修订）：本 PR 定义 `EditorIconRole` 枚举 + 源 token 的 `icons` 码点表（seam），
> 但 **不集成 icon font runtime**（不加载 FontAwesome/Lucide atlas、不把码点映射到 ImFont*）。
> 原因：icon font 选型 + atlas 构建是 imgui_backend font atlas owner 的职责，且选型应在该集成那一刻做
> （PR 0 §2.2 已降为未来边界登记，不提前 pin）。E6 内 `EditorFontRole::Icon` 的 `EditorFontBinding` 可为 nullptr
> （runtime token 的 icon font binding 留空），`ApplyThemeToImGuiStyle` 不因 icon binding 为空而失败。
> post-E6 集成 icon font atlas 时，`IEditorFontResolver` 实现填充 `EditorFontBinding::font`，
> 源 token 的 `icons` 码点表在此刻生效。E6 内 toolbar/panel 暂用文字标签代替图标。

---

## 6. 美学方向：Duct Industrial Graphite（plan §6.3）

```text
Graphite black；Dark gray panels；Muted industrial contrast；Orange / amber accent；
Low-glare editor surface；Precise technical borders；Source 2-like tool seriousness；
Readable hierarchy；Compact professional layout。
```

`MakeDuctIndustrialGraphiteSource()` 按此方向填源 token 表。

---

## 7. Theme 控制范围（plan §6.8）

```text
ImGuiStyle colors / Window padding / Frame padding / Item spacing / Scrollbar size / Grab size /
Docking tab style / Rounding / Border size / Disabled alpha / Toolbar height / Status bar height /
Font scale / Icon font mapping / Grid color / Gizmo color / Selection outline color.
```

---

## 8. 验收清单（plan §25 PR 3 gate）

- [ ] `duct_imgui_theme` target 已建，依赖 `duct_core` + `imgui`。
- [ ] 源 token 与运行时 token 两层分离（源可序列化、运行时含 font 句柄不可持久化）。
- [ ] 每个 role 枚举有对应 `kEditor<Role>Count` 哨兵。
- [ ] `MakeThemeSource(DuctIndustrialGraphite)` 已实现（纯数据工厂，等价 `MakeDuctIndustrialGraphiteSource()`）。
- [ ] `ResolveThemeTokens(src, fonts, dpiScale)` 已实现，必须显式传 resolver；resolver 返回 Err 时本函数返回 Err。
- [ ] `ApplyThemeToImGuiStyle(tokens)` 已实现（写 ImGuiStyle + 注册 theme runtime）。
- [ ] **无单参 `ApplyEditorTheme(desc)` 便捷 API**（已删除，见 §4 P1 修订理由）。
- [ ] `Color(t, role)` / `Spacing(t, role)` 查表访问器已实现。
- [ ] 新增 `duct_test_imgui_theme` 覆盖：token 查表 + ResolveThemeTokens 在 resolver Err 时返回 Err + ApplyThemeToImGuiStyle 成功路径。
- [ ] watchdog 包裹的 `ctest --preset debug-nmake-no-benchmark` 全绿。
- [ ] archmap check 同步（新增模块 front-matter）。

---

## 9. 测试要求（plan §19.1）

```text
duct_test_imgui_theme（新增）：
  EditorThemeSourceTokens 默认构造 -> 全字段 zero/null
  MakeThemeSource(DuctIndustrialGraphite) -> 每个 role 有非零值（无未填 role）
  Color(t, role) / Spacing(t, role) 查表 -> 返回运行时 token 对应值
  ResolveThemeTokens 无 resolver -> 编译期阻止（接口要求必传 IEditorFontResolver&）
  ResolveThemeTokens + resolver 返回 Err -> 本函数返回 Err，不静默 fallback 到默认字体
  ApplyThemeToImGuiStyle(tokens) 成功路径 -> ImGuiStyle colors/spacing 被写入
  ApplyThemeToImGuiStyle 无 live ImGui context -> 返回 Err（不静默跳过）
```

---

## 10. 反捷径护栏（本 PR 专属）

1. **不许用 hardcode switch(role) 代替 token 表。** §6.5.1 明确：工业 theming 是数据驱动 token 集。
   `MakeDuctIndustrialGraphiteSource` 是填一张表，不是散落的 `case EditorColorRole::WindowBg: return {0.1f,...};`。
2. **不许把源 token 和运行时 token 混成一个结构。** 源 token 可序列化（纯数据），运行时 token 含 `ImFont*`
   （绑定 ImGui context 生命周期）。混并后声称"POD 可序列化"自相矛盾。
3. **不许让 `ApplyThemeToImGuiStyle` / `ResolveThemeTokens` 静默 fallback。** font 解析失败 / resolver 缺失必须返回 `Err`，
   不能偷偷用 ImGui 默认 style 继续。
4. **不许让 panel 自己写颜色常量。** 所有颜色 / spacing 走 `Color(t, role)` / `Spacing(t, role)` 查表。
   panel 散写独立调色板是 §22.3 风险。
5. **不许在本 PR 接入 EditorRenderPath 启动流程。** apply 调用点是 PR 4 EditorHost 生命周期。本 PR 只提供 API。
6. **不许省略 `kEditor<Role>Count` 哨兵。** 它保证 `std::array` 表长与枚举同步，缺了会越界或漏填。

---

## 11. 完成定义（DoD）

1. `duct_imgui_theme` 模块落地，token 数据模型两层分离。
2. 内置 `DuctIndustrialGraphite` 源 token 工厂 + 解析 + apply 已实现。
3. 查表访问器可用，grid/gizmo 后续可读。
4. apply 失败返回 `Err`。
5. §8 验收清单全绿。
6. 后续提示：PR 4 在 EditorHost 初始化顺序里调三段式 theme API（plan §6.9）；PR 8 grid / PR 9 gizmo 通过 `EditorThemeRuntimeStore` borrowed service 读颜色。
