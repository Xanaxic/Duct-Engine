# DGUI Industrial Foundation Plan

## 0. Plan Status

This is the active execution plan for building DGUI as Duct Engine's industrial UI
foundation on top of Dear ImGui.

The plan intentionally includes the full foundation path, not only the first visible gallery.
Backend texture budget expansion, UI texture lifecycle policy, real font registration,
visual budget enforcement, effects-tier routing, DGUI primitives, certified base widgets, and
UI Lab validation are all part of this plan.

Product surfaces such as Project Launcher, Content Browser, Console, Profiler, and Settings are
explicitly out of scope for this plan. They should consume the DGUI foundation after the foundation
is certified.

## 1. Goal

DGUI exists to make Duct Editor UI industrial instead of locally styled ImGui.

The target is a Duct-owned UI design and rendering foundation with:

- real font roles and asset-backed font resolution
- data-driven design tokens extended into product-grade DGUI style roles
- strict layout metrics and alignment helpers
- reusable draw primitives over Dear ImGui draw lists
- certified base widgets
- explicit visual quality tiers
- frame stats and visual-budget-driven degradation
- UI texture policy for font, icon, noise, shadow, thumbnail, and future effect textures
- UI Lab validation before product surfaces consume any new UI surface

The strategic rule is:

```text
Dear ImGui remains the immediate-mode substrate.
DGUI becomes the Duct UI facade, design system, layout system, and visual-budget gate.
Product editor surfaces consume DGUI or certified editor_widgets, not ad hoc ImGui styling.
```

## 2. Non-Goals

This plan does not implement:

- Project Launcher product flow
- Content Browser data model or product integration
- Console / Profiler / Settings product panels
- editor theme editor UI
- user-custom theme persistence
- runtime UI for game/runtime surfaces
- full async asset streaming
- general engine texture manager
- arbitrary bindless UI rendering
- permanent blur-heavy editor workspace UI

This plan may add test/demo data inside `labs/ui_lab/`, but that data must not become a product
contract. Lab-only examples remain lab-only.

## 3. Current Repo Facts

The plan is grounded in the current repository state:

- `duct_imgui_backend` already owns Dear ImGui context, platform input, font atlas upload, icon atlas
  upload, texture registry, RHI renderer, and the fixed frame protocol:
  `BeginFrame -> UI calls -> EndFrame -> Render`.
- `ImGuiTextureRegistry` currently enforces the E7 fixed limit of 3 UI textures:
  font atlas, viewport texture, and icon atlas. Registering past budget returns
  `DescriptorPoolExhausted`; it must not silently grow.
- `duct_imgui_theme` already provides source/runtime token separation, `EditorThemeSourceTokens`,
  `EditorThemeRuntimeTokens`, `IEditorFontResolver`, `ResolveThemeTokens`, and
  `ApplyThemeToImGuiStyle`.
- `EditorFontRole` currently has only `Ui`, `Mono`, and `Small`. The theme still uses
  `ImGuiDefault/Regular/13px` until real fonts are loaded into the atlas.
- `duct_ui_runtime` owns the initialized editor UI runtime state: theme runtime store,
  icon registry, and borrowed `UiDrawContext`.
- `duct_editor_widgets` already owns certified v0 primitives such as `DuctTextButton`,
  `DuctIconButton`, `DuctToolButton`, `DuctToolbar`, and `DuctStatusPill`.
- `ui_lab` already exists as an opt-in lab executable with control, diagnostics, theme, button,
  toolbar, and icon gallery windows.
- `editor-app` product placeholders have already been removed from uncertified product paths.
  Future product surfaces must return only after UI Lab certification.

## 4. Architecture Target

The final dependency shape for this plan is:

```text
Dear ImGui
  |
  v
duct_imgui_backend
  - context owner
  - platform input bridge
  - font atlas upload
  - asset-backed font registry
  - icon/effects/thumbnail texture registration path
  - UI texture budget enforcement
  - RHI renderer

duct_imgui_theme
  - source tokens
  - runtime tokens
  - font role specs
  - ImGuiStyle application

duct_ui_runtime
  - theme runtime store
  - icon registry
  - UI texture policy view
  - UiDrawContext

duct_dgui
  - DguiContext
  - DguiStyle
  - layout metrics/helpers
  - draw primitives
  - visual budget and resolved quality
  - frame stats
  - foundation widgets

duct_editor_widgets
  - certified editor widgets
  - toolbar/status/gizmo/product chrome helpers
  - wraps or composes DGUI primitives where applicable

product surfaces
  - Editor Shell
  - Project Launcher
  - Content Browser
  - Console
  - Settings
```

The important boundary is ownership:

- `duct_imgui_backend` owns ImGui context and GPU-backed UI textures.
- `duct_imgui_theme` owns theme source/runtime token definitions.
- `duct_ui_runtime` owns initialized runtime services and borrowed draw context.
- `duct_dgui` owns product visual vocabulary, layout rules, draw primitives, and quality policy.
- `duct_editor_widgets` owns certified editor-specific widgets.
- product surfaces own product behavior only.

## 5. Layer and Dependency Rules

`duct_dgui` is a new engine UI foundation target under `engine/ui/dgui/`.

Planned CMake target:

```cmake
duct_dgui
```

Target dependencies:

```text
PUBLIC:
  duct_core
  duct_imgui_theme
  duct_ui_runtime

PRIVATE:
  imgui::imgui
```

`duct_dgui` must not depend on:

- `duct_imgui_backend`
- `duct_editor_framework`
- `duct_editor_panels`
- `duct_editor_tools`
- `duct_editor_app`
- `duct_application`
- `duct_ecs`
- `duct_scene`
- `duct_resource`
- `engine/rendering/vulkan/**`
- SDL headers
- Dear ImGui official SDL/Vulkan backend headers

`duct_editor_widgets` may depend on `duct_dgui` after DGUI exists.

Production code must not include `labs/**`.
Labs may depend downward on engine targets only.

## 6. Public API Boundary Decision

The first draft API used `ImRect` in several public signatures. That is not acceptable for the
final Duct public API because `ImRect` is an ImGui internal helper type, not part of the stable
public substrate DGUI should expose.

The DGUI public API should use Duct-owned geometry types:

```cpp
namespace duct::dgui {

struct DguiVec2 {
    float x = 0.0F;
    float y = 0.0F;
};

struct DguiRect {
    float minX = 0.0F;
    float minY = 0.0F;
    float maxX = 0.0F;
    float maxY = 0.0F;
};

} // namespace duct::dgui
```

Implementation files may convert to `ImVec2` / internal ImGui helper forms locally.
Public headers must not expose `ImRect`.

If an API must accept or return Dear ImGui public types, only stable public types such as `ImVec2`
may be considered, and only when the dependency is intentional. The default is Duct-owned geometry.

## 7. End-to-End Runtime Path

The target frame lifecycle is:

```text
App/Lab startup:
  Create RHI device/window/VFS
  Resolve /engine UI assets through VFS
  ImGuiBackend::Initialize(desc)
    Create ImGui context
    Initialize platform input
    Initialize texture registry with explicit UI texture budget
    Add asset-backed fonts if provided
    Build/upload font atlas
    Register font atlas texture
    Upload/register icon/effect atlas textures requested by product/lab path
    Initialize RHI renderer
  EditorUiRuntime::Initialize(desc)
    Resolve theme source tokens
    Resolve font role bindings
    Apply ImGuiStyle
    Initialize theme store
    Initialize icon registry
    Initialize UI texture policy view

Per frame:
  ImGuiBackend::BeginFrame(window, dt)
  EditorUiRuntime::CreateDrawContext()
  dgui::BeginDguiFrame(uiDrawContext, visualBudget, previousFrameStats)
  UI Lab / editor code issues DGUI or certified widget calls
  ImGuiBackend::EndFrame(window)
  dgui::CollectDguiFrameStats()
  ImGuiBackend::Render(commandList, frameSlot)

Next frame:
  ResolveDguiQuality(budget, previousFrameStats)
```

Hard invariants:

- No DGUI draw call may operate without a valid theme store.
- No icon draw may silently substitute text, blank space, or a fake default icon.
- No product path may use `BuiltInImGuiFontResolver` once real font assets are required.
- Missing required font files return `Err`.
- Missing required icon/effect atlas files return `Err`.
- Texture budget exhaustion returns `Err` or a visible downgraded quality reason, never a hidden
  fallback.
- DGUI effects may degrade only through the declared `DguiResolvedQuality`, not through local
  widget decisions.

## 8. DGUI Core Data Model

### 8.1 Context

`DguiContext` is a borrowed per-frame facade. It does not own backend, theme, icon, or texture
resources.

Planned files:

```text
engine/ui/dgui/dgui_context.h
engine/ui/dgui/dgui_context.cpp
```

Sketch:

```cpp
namespace duct::dgui {

struct DguiFrameDesc {
    const ui_runtime::UiDrawContext* ui = nullptr;
    DguiVisualBudget visualBudget{};
    DguiFrameStats previousFrame{};
};

struct DguiContext {
    const ui_runtime::UiDrawContext* ui = nullptr;
    const DguiStyle* style = nullptr;
    DguiResolvedQuality quality{};
};

[[nodiscard]] auto BeginDguiFrame(const DguiFrameDesc& desc) -> Result<DguiContext>;

} // namespace duct::dgui
```

Validation:

- null `UiDrawContext` -> `Err`
- null theme store -> `Err`
- empty theme store -> `Err`
- null icon registry when icon draw is requested -> `Err`

### 8.2 Style

`DguiStyle` is derived from `imgui_theme::EditorThemeRuntimeStore`. Product code reads DGUI style,
not scattered `EditorColorRole` choices.

Planned files:

```text
engine/ui/dgui/dgui_style.h
engine/ui/dgui/dgui_style.cpp
```

Sketch:

```cpp
namespace duct::dgui {

enum class DguiSurfaceRole : std::uint8_t {
    AppBg,
    Panel,
    PanelAlt,
    PanelRaised,
    Card,
    CardHover,
    CardSelected,
    Inset,
    Overlay,
};

enum class DguiStrokeRole : std::uint8_t {
    Subtle,
    Strong,
    Accent,
    Success,
    Warning,
    Error,
};

enum class DguiTextRole : std::uint8_t {
    Primary,
    Secondary,
    Muted,
    Disabled,
    Accent,
    Success,
    Warning,
    Error,
};

struct DguiMetrics {
    float grid = 8.0F;
    float radiusXs = 2.0F;
    float radiusSm = 4.0F;
    float radiusMd = 6.0F;
    float radiusLg = 8.0F;
    float border = 1.0F;
    float padXs = 4.0F;
    float padSm = 8.0F;
    float padMd = 16.0F;
    float padLg = 24.0F;
    float padXl = 32.0F;
    float controlHeight = 36.0F;
    float toolbarHeight = 44.0F;
    float rowHeight = 72.0F;
    float badgeHeight = 22.0F;
    float iconBox = 32.0F;
};

struct DguiStyle {
    std::array<math::float4, kDguiSurfaceRoleCount> surfaces{};
    std::array<math::float4, kDguiStrokeRoleCount> strokes{};
    std::array<math::float4, kDguiTextRoleCount> texts{};
    DguiMetrics metrics{};
};

[[nodiscard]] auto ResolveDguiStyle(const imgui_theme::EditorThemeRuntimeStore& theme)
    -> Result<DguiStyle>;

} // namespace duct::dgui
```

Rules:

- Every DGUI role must be derived from theme runtime tokens.
- Role indexing must be range-checked at public access boundaries.
- No local RGB constants in product widgets.
- Hover / pressed / selected / disabled states must be represented explicitly.

### 8.3 Frame Stats

Planned files:

```text
engine/ui/dgui/dgui_frame_stats.h
engine/ui/dgui/dgui_frame_stats.cpp
```

Sketch:

```cpp
namespace duct::dgui {

struct DguiFrameStats {
    int cmdLists = 0;
    int drawCommands = 0;
    int totalVertices = 0;
    int totalIndices = 0;
    int textureSwitches = 0;
    int offscreenPasses = 0;
};

[[nodiscard]] auto CollectDguiFrameStats() -> Result<DguiFrameStats>;

} // namespace duct::dgui
```

Collection rules:

- Read `ImGui::GetDrawData()` after `ImGui::Render()` has been called by `EndFrame`.
- Missing current context or missing draw data returns `Err`.
- `drawCommands` sums all `ImDrawList::CmdBuffer.Size`.
- `textureSwitches` counts changes in `ImDrawCmd::GetTexID()` per command stream.
- `offscreenPasses` starts at 0 and is later supplied by the DGUI effects/offscreen integration.

### 8.4 Visual Budget

Planned files:

```text
engine/ui/dgui/dgui_visual_budget.h
engine/ui/dgui/dgui_visual_budget.cpp
```

Sketch:

```cpp
namespace duct::dgui {

enum class DguiVisualTier : std::uint8_t {
    Basic,
    Refined,
    Product,
    Cinematic,
};

struct DguiVisualBudget {
    DguiVisualTier requestedTier = DguiVisualTier::Refined;
    int maxDrawCommands = 120;
    int maxVertices = 20000;
    int maxIndices = 40000;
    int maxUiTextures = 8;
    int maxOffscreenPasses = 0;
    bool adaptiveQuality = true;
};

struct DguiResolvedQuality {
    DguiVisualTier activeTier = DguiVisualTier::Refined;
    bool cheapShadow = true;
    bool textureShadow = false;
    bool gradient = true;
    bool noiseTexture = false;
    bool blur = false;
    bool animatedEffects = true;
    const char* downgradeReason = nullptr;
};

[[nodiscard]] auto ResolveDguiQuality(const DguiVisualBudget& budget,
                                      const DguiFrameStats& previousFrame)
    -> DguiResolvedQuality;

} // namespace duct::dgui
```

Default budgets:

```cpp
inline constexpr DguiVisualBudget kDguiFoundationGalleryBudget{
    .requestedTier = DguiVisualTier::Refined,
    .maxDrawCommands = 80,
    .maxVertices = 8000,
    .maxIndices = 15000,
    .maxUiTextures = 8,
    .maxOffscreenPasses = 0,
    .adaptiveQuality = true,
};

inline constexpr DguiVisualBudget kEditorDefaultBudget{
    .requestedTier = DguiVisualTier::Refined,
    .maxDrawCommands = 120,
    .maxVertices = 20000,
    .maxIndices = 40000,
    .maxUiTextures = 8,
    .maxOffscreenPasses = 0,
    .adaptiveQuality = true,
};

inline constexpr DguiVisualBudget kProductSurfaceBudget{
    .requestedTier = DguiVisualTier::Product,
    .maxDrawCommands = 180,
    .maxVertices = 50000,
    .maxIndices = 90000,
    .maxUiTextures = 16,
    .maxOffscreenPasses = 0,
    .adaptiveQuality = true,
};

inline constexpr DguiVisualBudget kCinematicBudget{
    .requestedTier = DguiVisualTier::Cinematic,
    .maxDrawCommands = 260,
    .maxVertices = 90000,
    .maxIndices = 160000,
    .maxUiTextures = 24,
    .maxOffscreenPasses = 1,
    .adaptiveQuality = true,
};
```

Quality rules:

- Basic: solid surfaces, borders, text, icons. No extra texture effects. No offscreen pass.
- Refined: cheap shadow, simple gradient, accent line, hover/selected states. No offscreen pass.
- Product: texture shadow, noise atlas, thumbnails, controlled texture use. No permanent blur.
- Cinematic: modal/splash-only blur request, animated accent, overlay dim, one offscreen pass max.

## 9. Backend Texture Budget and UI Texture Policy

This is not optional. Product and Cinematic DGUI effects require the backend texture budget to stop
being hard-coded to the E7 3-texture limit.

The target is not silent dynamic growth. The target is explicit budgets and explicit failure.

### 9.1 Backend Budget Descriptor

Planned files:

```text
engine/ui/imgui_backend/imgui_backend.h
engine/ui/imgui_backend/imgui_backend.cpp
engine/ui/imgui_backend/imgui_texture_registry.h
engine/ui/imgui_backend/imgui_texture_registry.cpp
```

Sketch:

```cpp
namespace duct::imgui_backend {

struct ImGuiTextureBudgetDesc {
    std::uint32_t maxTextures = ImGuiTextureRegistry::kMaxUiTexturesE7;
};

struct ImGuiBackendDesc {
    rhi::RHIDevice* device = nullptr;
    std::string shaderDir;
    std::string iconAtlasPath;
    rhi::Format colorFormat = rhi::Format::Undefined;
    std::uint32_t framesInFlight = 0;
    ImGuiTextureBudgetDesc textureBudget{};
    std::vector<ImGuiFontAssetDesc> fontAssets{};
};

} // namespace duct::imgui_backend
```

Rules:

- Default keeps current E7 behavior: 3 textures.
- UI Lab and editor product paths may request a larger explicit budget.
- The registry still returns `DescriptorPoolExhausted` when the explicit budget is exceeded.
- No hidden growth, no per-frame descriptor pool reset, no `WaitIdle()` fallback.
- Every texture id remains generation-checked.
- Updating a texture remains frame-slot safe.

### 9.2 UI Texture Classes

DGUI texture usage should be explicit by class:

```text
Permanent:
  font atlas
  icon atlas
  noise atlas
  shadow atlas

Session/cache:
  thumbnails
  preview images

Transient:
  offscreen blur input/output
  modal/splash-only effect intermediates
```

Planned policy data belongs above backend raw registry ownership:

```text
engine/ui/ui_runtime/ui_texture_policy.h
engine/ui/ui_runtime/ui_texture_policy.cpp
```

The first version may be a policy/diagnostic layer, not a full cache manager.

Required behavior:

- permanent textures are registered during startup or explicit runtime initialization
- missing permanent texture returns `Err`
- thumbnail textures are capped by explicit budget
- texture upload count per frame is bounded
- missing thumbnails show explicit diagnostic placeholder state through DGUI, not silent blank UI
- Product/Cinematic tier effects must check active quality before using extra textures

## 10. Font System

The font system is part of the foundation, not a visual polish afterthought.

### 10.1 Asset Layout

Use two paths:

```text
resources/source/ui/fonts/
  Inter/
    Inter-Regular.ttf
    Inter-Medium.ttf
    Inter-SemiBold.ttf
    LICENSE.txt
    provenance.md
  JetBrainsMono/
    JetBrainsMono-Regular.ttf
    LICENSE.txt
    provenance.md

resources/engine/ui/fonts/
  Inter-Regular.ttf
  Inter-Medium.ttf
  Inter-SemiBold.ttf
  JetBrainsMono-Regular.ttf
```

Rules:

- No font asset may be committed without license/provenance.
- Product/lab paths must resolve runtime font assets through VFS or a repo-root-derived path that
  is documented as a temporary bootstrap until a resource packaging pipeline exists.
- Missing required font files return `Err`.
- Backend-only tests may continue to use `BuiltInImGuiFontResolver`.

### 10.2 Font Roles

Expand `EditorFontRole`:

```cpp
enum class EditorFontRole {
    Title,
    Heading,
    Ui,
    Small,
    Mono,
};
```

Theme specs:

```text
Title    = Inter SemiBold 18
Heading  = Inter Medium   15
Ui       = Inter Regular  14
Small    = Inter Regular  12
Mono     = JetBrains Mono 13
```

### 10.3 Font Registry

Planned files:

```text
engine/ui/imgui_backend/imgui_font_registry.h
engine/ui/imgui_backend/imgui_font_registry.cpp
```

Sketch:

```cpp
namespace duct::imgui_backend {

struct ImGuiFontAssetDesc {
    std::string family;
    std::string style;
    std::filesystem::path path;
    float sizePx = 13.0F;
};

struct ImGuiFontRegistryEntry {
    std::string family;
    std::string style;
    float sizePx = 13.0F;
    ImFont* font = nullptr;
};

class ImGuiFontRegistry final : public imgui_theme::IEditorFontResolver {
  public:
    [[nodiscard]] auto AddFontAssets(ImGuiContext* ctx,
                                     std::span<const ImGuiFontAssetDesc> fonts)
        -> Result<void>;

    [[nodiscard]] auto ResolveFont(const imgui_theme::EditorFontSpec& spec)
        -> Result<imgui_theme::EditorFontBinding> override;

  private:
    std::vector<ImGuiFontRegistryEntry> entries_{};
};

} // namespace duct::imgui_backend
```

Rules:

- `AddFontAssets` validates context, file existence, family/style, positive size, and ImGui return
  pointer.
- Registry key is family + style + size.
- Duplicate exact keys return `Err`.
- Resolve failure returns `Err`; no default-font fallback.
- Font atlas build happens after fonts are added.

## 11. Draw Primitives

Planned files:

```text
engine/ui/dgui/dgui_draw.h
engine/ui/dgui/dgui_draw.cpp
```

Public API sketch:

```cpp
namespace duct::dgui {

struct DguiSurfaceDesc {
    DguiRect rect{};
    DguiSurfaceRole surface = DguiSurfaceRole::Panel;
    DguiStrokeRole stroke = DguiStrokeRole::Subtle;
    float radius = 0.0F;
    bool selected = false;
    bool elevated = false;
};

[[nodiscard]] auto DrawSurface(const DguiContext& ctx, const DguiSurfaceDesc& desc)
    -> Result<void>;

[[nodiscard]] auto DrawBorder(const DguiContext& ctx,
                              const DguiRect& rect,
                              DguiStrokeRole stroke,
                              float radius,
                              float thickness) -> Result<void>;

[[nodiscard]] auto DrawVerticalAccent(const DguiContext& ctx,
                                      const DguiRect& rect,
                                      DguiStrokeRole stroke,
                                      float width) -> Result<void>;

[[nodiscard]] auto DrawTextClipped(const DguiContext& ctx,
                                   const DguiRect& rect,
                                   DguiTextRole role,
                                   const char* text,
                                   DguiTextAlign align) -> Result<void>;

[[nodiscard]] auto DrawIcon(const DguiContext& ctx,
                            imgui_theme::EditorIconRole role,
                            const DguiRect& rect,
                            DguiTextRole tint) -> Result<void>;

[[nodiscard]] auto DrawCheapShadow(const DguiContext& ctx,
                                   const DguiRect& rect,
                                   float radius,
                                   int layers) -> Result<void>;

[[nodiscard]] auto DrawGradientSurface(const DguiContext& ctx,
                                       const DguiRect& rect,
                                       DguiSurfaceRole top,
                                       DguiSurfaceRole bottom,
                                       float radius) -> Result<void>;

} // namespace duct::dgui
```

Rules:

- All draw functions validate context/style before drawing.
- `DrawIcon` validates icon registry and role.
- Cheap shadow is disabled when quality disables it.
- Gradient is disabled when quality disables it.
- All primitives use DGUI style roles and metrics.
- No draw primitive should allocate per item in the hot path.

## 12. Layout System

Planned files:

```text
engine/ui/dgui/dgui_layout.h
engine/ui/dgui/dgui_layout.cpp
```

Public API sketch:

```cpp
namespace duct::dgui {

[[nodiscard]] auto PixelSnap(float value) noexcept -> float;
[[nodiscard]] auto SnapRect(DguiRect rect) noexcept -> DguiRect;

struct DguiSplit3Desc {
    DguiRect rect{};
    float leftWidth = 220.0F;
    float rightWidth = 360.0F;
    float gap = 16.0F;
};

struct DguiSplit3 {
    DguiRect left{};
    DguiRect center{};
    DguiRect right{};
};

[[nodiscard]] auto Split3(const DguiSplit3Desc& desc) -> Result<DguiSplit3>;

struct DguiRowColumnsDesc {
    DguiRect rect{};
    float iconWidth = 56.0F;
    float versionWidth = 110.0F;
    float statusWidth = 150.0F;
    float chevronWidth = 24.0F;
    float gap = 12.0F;
};

struct DguiRowColumns {
    DguiRect icon{};
    DguiRect main{};
    DguiRect version{};
    DguiRect status{};
    DguiRect chevron{};
};

[[nodiscard]] auto RowColumns(const DguiRowColumnsDesc& desc) -> Result<DguiRowColumns>;

} // namespace duct::dgui
```

Rules:

- All panel coordinates are pixel-snapped.
- All spacing uses DGUI metrics.
- Negative or impossible layout sizes return `Err`.
- Helpers must not silently produce inverted rectangles.
- Product surfaces should not hand-calculate repeated column layouts once helpers exist.

## 13. Virtual List

Planned file:

```text
engine/ui/dgui/dgui_virtual_list.h
```

Sketch:

```cpp
namespace duct::dgui {

struct DguiVirtualListDesc {
    int itemCount = 0;
    float rowHeight = 0.0F;
};

template <typename DrawRowFn>
auto VirtualList(const DguiContext& ctx,
                 const DguiVirtualListDesc& desc,
                 DrawRowFn&& drawRow) -> Result<void>;

} // namespace duct::dgui
```

The implementation may wrap `ImGuiListClipper` internally.

Rules:

- Negative item counts return `Err`.
- Non-positive row height returns `Err`.
- Large product lists must use virtual list:
  project list, content browser list, console log list, profiler rows, asset import queue.

## 14. Foundation Widgets

Planned files:

```text
engine/ui/dgui/dgui_widgets.h
engine/ui/dgui/dgui_widgets.cpp
```

First certified foundation widgets:

- `Button`
- `IconButton`
- `StatusBadge`
- `DenseRow`
- `Card`
- `SidebarItem`
- `SearchBox` shell

Sketch:

```cpp
namespace duct::dgui {

enum class DguiButtonVariant : std::uint8_t {
    Primary,
    Secondary,
    Danger,
    Ghost,
};

enum class DguiInteractionState : std::uint8_t {
    Idle,
    Hovered,
    Pressed,
    Disabled,
    Selected,
};

struct DguiButtonDesc {
    const char* label = nullptr;
    imgui_theme::EditorIconRole icon = imgui_theme::EditorIconRole::DuctLogo;
    DguiButtonVariant variant = DguiButtonVariant::Secondary;
    DguiVec2 size{};
    bool selected = false;
    bool disabled = false;
};

struct DguiButtonResult {
    bool clicked = false;
    DguiInteractionState state = DguiInteractionState::Idle;
};

[[nodiscard]] auto Button(const DguiContext& ctx,
                          const DguiButtonDesc& desc) -> Result<DguiButtonResult>;

enum class DguiStatusKind : std::uint8_t {
    Neutral,
    Success,
    Warning,
    Error,
};

struct DguiStatusBadgeDesc {
    const char* label = nullptr;
    DguiStatusKind kind = DguiStatusKind::Neutral;
};

[[nodiscard]] auto StatusBadge(const DguiContext& ctx,
                               const DguiStatusBadgeDesc& desc) -> Result<void>;

} // namespace duct::dgui
```

Rules:

- Empty labels return `Err` unless the control is explicitly icon-only.
- Disabled widgets cannot report clicked.
- All state colors come from DGUI style.
- Icons come from icon role registry.
- `editor_widgets` should migrate button/status primitives to compose these DGUI primitives rather
  than duplicating style decisions.

## 15. Effects Layer

Planned files:

```text
engine/ui/dgui/dgui_effects.h
engine/ui/dgui/dgui_effects.cpp
```

Effects are divided by tier:

```text
Basic:
  solid surface
  border
  text
  icon

Refined:
  cheap shadow
  gradient
  selected accent line
  hover and selected states

Product:
  texture shadow
  noise atlas
  thumbnail texture
  controlled texture usage

Cinematic:
  blur request
  animated accent
  overlay dim
  one offscreen pass max
```

Blur request sketch:

```cpp
namespace duct::dgui {

struct DguiBlurRequest {
    DguiRect screenRect{};
    float radius = 8.0F;
    float opacity = 0.35F;
};

[[nodiscard]] auto RequestBlur(const DguiContext& ctx, const DguiBlurRequest& request)
    -> Result<void>;

} // namespace duct::dgui
```

Rules:

- No permanent editor workspace blur.
- Blur is allowed only for modal/blocking overlay/splash-style surfaces.
- A frame may request at most one blur pass.
- Requesting blur when quality disables blur returns `Ok` with visible downgrade reason recorded,
  or returns a typed `Err` depending on the chosen implementation contract. The plan prefers
  visible downgrade for budget-driven quality reduction and `Err` for invalid caller state.
- Texture shadow and noise require Product or Cinematic active tier.

## 16. UI Lab Foundation Gallery

Planned files:

```text
labs/ui_lab/windows/dgui_foundation_window.h
labs/ui_lab/windows/dgui_foundation_window.cpp
labs/ui_lab/ui_lab_app_state.h
labs/ui_lab/ui_lab_render_path.cpp
labs/ui_lab/CMakeLists.txt
```

Window title:

```text
DGUI Foundation
```

Required sections:

- Typography
  - Title
  - Heading
  - Ui
  - Small
  - Mono
- Surfaces
  - AppBg
  - Panel
  - Raised
  - Card
  - Selected
  - Overlay
- Controls
  - Primary
  - Secondary
  - Danger
  - Ghost
  - Normal
  - Hover
  - Pressed
  - Disabled
  - Selected
- Badges
  - Neutral
  - Success
  - Warning
  - Error
- Rows
  - dense row
  - selected row
  - hover row
  - warning row
  - error row
- Effects
  - Basic preview
  - Refined preview
  - Product preview
  - Cinematic preview
- Performance
  - draw commands
  - vertices
  - indices
  - texture switches
  - offscreen passes
  - requested tier
  - active tier
  - downgrade reason

UI Lab requirements:

- Lab may use fake data.
- Lab must not consume `editor-app` or `runtime-app`.
- Lab diagnostics must show DGUI errors, not swallow them.
- The gallery must be useful before Project Launcher exists.

## 17. Implementation Batches

### Batch 0: DGUI Architecture Contract

Commit:

```text
docs(ui): add DGUI architecture contract
```

Files:

```text
docs/architecture/04-editor/dgui.md
docs/architecture/04-editor/imgui-backend.md
docs/architecture/04-editor/ui-runtime.md
docs/architecture/04-editor/editor-widgets.md
docs/architecture/CODEBASE_REALITY.md
```

Work:

- Add `dgui.md` with front matter for `duct_dgui`.
- Document DGUI as the Duct visual facade between `ui_runtime` and `editor_widgets`.
- Document that Product/Cinematic effects require explicit backend texture budget expansion.
- Update `imgui-backend.md` to replace the old "E7 fixed 3 forever" interpretation with:
  default 3 for existing paths, explicit larger budget for DGUI paths.
- Update `editor-widgets.md` to state that certified widgets may compose DGUI primitives.
- Update `CODEBASE_REALITY.md` after code batches land, not before.

Validation:

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
git diff --check
```

Stop conditions:

- If archmap does not recognize the new module shape, fix the front matter and generated outputs
  before coding.
- Do not hand-edit generated `MAP.md`, `architecture.json`, or `module-registry.md` as source.

### Batch 1: Backend UI Texture Budget Expansion

Commit:

```text
feat(ui): add explicit ImGui UI texture budget
```

Files:

```text
engine/ui/imgui_backend/imgui_backend.h
engine/ui/imgui_backend/imgui_backend.cpp
engine/ui/imgui_backend/imgui_texture_registry.h
engine/ui/imgui_backend/imgui_texture_registry.cpp
tests/unit/imgui_backend/test_imgui_texture_registry.cpp
tests/integration/rendering/test_imgui_backend_gpu.cpp
docs/architecture/04-editor/imgui-backend.md
```

Work:

- Add `ImGuiTextureBudgetDesc`.
- Keep default max texture count at 3.
- Allow UI Lab/editor paths to request a larger explicit budget.
- Preserve fixed-budget behavior and `DescriptorPoolExhausted` on overflow.
- Add tests for:
  - default budget still rejects the 4th texture
  - custom budget accepts expected extra textures
  - stale id/generation validation still works
  - frame-slot-safe update behavior is unchanged
- Do not add dynamic silent growth.
- Do not add normal-frame `WaitIdle()`.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_imgui_texture_registry
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_imgui_texture_registry
python tools/check_include_boundaries.py
git diff --check
```

### Batch 2: UI Texture Policy and Effect Texture Slots

Commit:

```text
feat(ui): add UI texture policy for DGUI effects
```

Files:

```text
engine/ui/ui_runtime/ui_texture_policy.h
engine/ui/ui_runtime/ui_texture_policy.cpp
engine/ui/ui_runtime/ui_runtime.h
engine/ui/ui_runtime/ui_runtime.cpp
engine/ui/ui_runtime/CMakeLists.txt
tests/unit/ui_runtime/test_ui_runtime.cpp
docs/architecture/04-editor/ui-runtime.md
```

Work:

- Add policy structs for permanent/session/transient UI texture classes.
- Surface the configured texture budget through `EditorUiRuntime` or a borrowed policy view.
- Add startup validation for required permanent texture roles when configured.
- Define roles for future:
  - icon atlas
  - noise atlas
  - shadow atlas
  - thumbnail cache slots
  - blur transient slots
- Do not implement full thumbnail loading yet unless required by tests.
- Expose diagnostics enough for UI Lab to display budget and missing-role errors.

Acceptance:

- Missing required permanent texture role returns `Err`.
- Unknown texture role returns `Err`.
- Optional Product/Cinematic textures can be absent when the active tier does not require them.
- No blank or fake texture fallback.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_ui_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_ui_runtime
python tools/check_include_boundaries.py
git diff --check
```

### Batch 3: Asset-Backed Font Registry

Commit:

```text
feat(ui): add asset-backed ImGui font registry
```

Files:

```text
engine/ui/imgui_backend/imgui_font_registry.h
engine/ui/imgui_backend/imgui_font_registry.cpp
engine/ui/imgui_backend/imgui_backend.h
engine/ui/imgui_backend/imgui_backend.cpp
engine/ui/imgui_backend/CMakeLists.txt
engine/ui/imgui_theme/imgui_theme_tokens.h
engine/ui/imgui_theme/imgui_theme.cpp
engine/ui/ui_runtime/builtin_imgui_font_resolver.cpp
tests/unit/imgui_backend/test_imgui_font_atlas.cpp
tests/unit/imgui_theme/test_imgui_theme.cpp
tests/unit/ui_runtime/test_ui_runtime.cpp
resources/source/ui/fonts/**
resources/engine/ui/fonts/**
docs/architecture/04-editor/imgui-theme.md
docs/architecture/04-editor/imgui-backend.md
```

Work:

- Add `ImGuiFontRegistry`.
- Add `ImGuiBackendDesc::fontAssets`.
- Load asset-backed fonts before building the atlas.
- Expand `EditorFontRole` to `Title`, `Heading`, `Ui`, `Small`, `Mono`.
- Change `DuctIndustrialGraphite` font specs to Inter / JetBrains Mono.
- Keep `BuiltInImGuiFontResolver` for backend-only tests.
- Add font asset license/provenance files.

Acceptance:

- Missing font file returns `Err`.
- Duplicate family/style/size registration returns `Err`.
- Unknown family/style returns `Err`.
- Empty font atlas returns `Err`.
- Product/UI Lab path can resolve all five font roles.
- Backend-only tests still pass with default ImGui font resolver where intended.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_imgui_font_atlas
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_imgui_theme
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_ui_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_imgui_font_atlas|duct_test_imgui_theme|duct_test_ui_runtime"
python tools/check_include_boundaries.py
git diff --check
```

### Batch 4: DGUI Module Skeleton, Context, Style, Layout, and Stats

Commit:

```text
feat(ui): add DGUI foundation module
```

Files:

```text
engine/ui/CMakeLists.txt
engine/ui/dgui/CMakeLists.txt
engine/ui/dgui/dgui_context.h
engine/ui/dgui/dgui_context.cpp
engine/ui/dgui/dgui_style.h
engine/ui/dgui/dgui_style.cpp
engine/ui/dgui/dgui_layout.h
engine/ui/dgui/dgui_layout.cpp
engine/ui/dgui/dgui_frame_stats.h
engine/ui/dgui/dgui_frame_stats.cpp
tests/unit/CMakeLists.txt
tests/unit/dgui/CMakeLists.txt
tests/unit/dgui/test_dgui_style.cpp
tests/unit/dgui/test_dgui_layout.cpp
tests/unit/dgui/test_dgui_frame_stats.cpp
docs/architecture/04-editor/dgui.md
```

Work:

- Add `duct_dgui` target.
- Add Duct-owned public geometry types.
- Add `DguiContext` and `BeginDguiFrame`.
- Add `ResolveDguiStyle`.
- Add layout helpers and pixel snapping.
- Add frame stats collection.
- Add tests for:
  - null draw context
  - missing theme store
  - style role resolution
  - invalid layout dimensions
  - frame stats without draw data returns `Err`

Acceptance:

- `duct_dgui` builds independently.
- Public headers are self-contained.
- Public headers do not expose `ImRect`.
- `duct_dgui` does not depend on `duct_imgui_backend`.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_dgui
python tools/check_include_boundaries.py
git diff --check
```

### Batch 5: Visual Budget and Effects Policy

Commit:

```text
feat(ui): add DGUI visual budget and quality tiers
```

Files:

```text
engine/ui/dgui/dgui_visual_budget.h
engine/ui/dgui/dgui_visual_budget.cpp
engine/ui/dgui/dgui_effects.h
engine/ui/dgui/dgui_effects.cpp
tests/unit/dgui/test_dgui_visual_budget.cpp
docs/architecture/04-editor/dgui.md
```

Work:

- Add `DguiVisualTier`.
- Add `DguiVisualBudget`.
- Add `DguiResolvedQuality`.
- Add default budgets.
- Add `ResolveDguiQuality`.
- Add downgrade reasons.
- Add blur request data model, but do not implement offscreen render pass yet.

Acceptance:

- Basic / Refined / Product / Cinematic tiers resolve deterministically.
- Exceeding draw/vertex/index/offscreen budget degrades through explicit reason.
- Adaptive quality can be disabled.
- Invalid budget values are handled deterministically.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_dgui
git diff --check
```

### Batch 6: DGUI Draw Primitives and Cheap Effects

Commit:

```text
feat(ui): add DGUI draw primitives
```

Files:

```text
engine/ui/dgui/dgui_draw.h
engine/ui/dgui/dgui_draw.cpp
engine/ui/dgui/dgui_effects.h
engine/ui/dgui/dgui_effects.cpp
tests/unit/dgui/test_dgui_draw_contracts.cpp
docs/architecture/04-editor/dgui.md
```

Work:

- Add `DrawSurface`.
- Add `DrawBorder`.
- Add `DrawVerticalAccent`.
- Add `DrawTextClipped`.
- Add `DrawIcon`.
- Add `DrawCheapShadow`.
- Add `DrawGradientSurface`.
- Ensure draw APIs validate required context and roles.
- Keep ImGui-specific conversion private to `.cpp`.

Acceptance:

- All primitives derive color/metrics from DGUI style.
- Missing icon registry returns `Err`.
- Invalid style roles return `Err`.
- Cheap shadow respects active quality.
- Gradient respects active quality.
- No local product color constants.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_dgui
python tools/check_include_boundaries.py
git diff --check
```

### Batch 7: DGUI Foundation Widgets and editor_widgets Migration

Commit:

```text
feat(ui): add certified DGUI base widgets
```

Files:

```text
engine/ui/dgui/dgui_widgets.h
engine/ui/dgui/dgui_widgets.cpp
engine/ui/dgui/dgui_virtual_list.h
engine/ui/editor_widgets/CMakeLists.txt
engine/ui/editor_widgets/duct_button.h
engine/ui/editor_widgets/duct_button.cpp
engine/ui/editor_widgets/duct_status_pill.h
engine/ui/editor_widgets/duct_status_pill.cpp
tests/unit/dgui/test_dgui_widgets.cpp
tests/unit/editor_widgets/test_duct_button_compile.cpp
docs/architecture/04-editor/dgui.md
docs/architecture/04-editor/editor-widgets.md
```

Work:

- Add DGUI `Button`, `IconButton`, `StatusBadge`, `DenseRow`, `Card`, `SidebarItem`, and
  `SearchBox` shell.
- Add virtual list helper.
- Migrate `DuctTextButton`, `DuctIconButton`, and `DuctStatusPill` to compose DGUI primitives where
  possible.
- Preserve current public editor_widgets contracts unless a contract change is explicitly justified.
- Keep toolbar state behavior unchanged.

Acceptance:

- Normal / hover / pressed / disabled / selected states are visible and testable.
- Disabled widgets cannot click.
- `editor_widgets` tests still pass.
- Product shell does not need local styling changes for migrated widgets.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_widgets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_dgui|duct_test_editor_widgets"
python tools/check_include_boundaries.py
git diff --check
```

### Batch 8: UI Lab DGUI Foundation Gallery

Commit:

```text
feat(lab): add DGUI foundation gallery
```

Files:

```text
labs/ui_lab/CMakeLists.txt
labs/ui_lab/ui_lab_app_state.h
labs/ui_lab/ui_lab_app_state.cpp
labs/ui_lab/ui_lab_render_path.cpp
labs/ui_lab/windows/dgui_foundation_window.h
labs/ui_lab/windows/dgui_foundation_window.cpp
labs/ui_lab/windows/diagnostics_window.cpp
docs/plans/editor-ui-lab-roadmap-plan.md
```

Work:

- Link `ui_lab` to `duct_dgui`.
- Initialize UI Lab with expanded texture budget and real font assets.
- Add the `DGUI Foundation` window.
- Display typography, surfaces, controls, badges, rows, effects, and performance.
- Display active tier and downgrade reason.
- Route DGUI errors into existing diagnostics.

Acceptance:

- `DUCT_BUILD_LABS=ON` builds `ui_lab`.
- Gallery opens without product data.
- Missing DGUI dependency shows a diagnostic.
- Foundation draw stats display after frame collection.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target ui_lab
python tools/check_include_boundaries.py
git diff --check
```

Manual gate:

- Launch `ui_lab`.
- Confirm `DGUI Foundation` is visible.
- Confirm typography uses real font roles.
- Confirm Basic / Refined / Product / Cinematic previews can be inspected.
- Confirm performance metrics are visible.

### Batch 9: Product-Tier Effect Textures

Commit:

```text
feat(ui): add DGUI product-tier effect textures
```

Files:

```text
engine/ui/dgui/dgui_effects.h
engine/ui/dgui/dgui_effects.cpp
engine/ui/ui_runtime/ui_texture_policy.h
engine/ui/ui_runtime/ui_texture_policy.cpp
engine/ui/imgui_backend/imgui_backend.h
engine/ui/imgui_backend/imgui_backend.cpp
resources/source/ui/effects/**
resources/engine/ui/effects/**
labs/ui_lab/windows/dgui_foundation_window.cpp
tests/unit/dgui/test_dgui_visual_budget.cpp
tests/unit/ui_runtime/test_ui_runtime.cpp
docs/architecture/04-editor/dgui.md
docs/architecture/04-editor/ui-runtime.md
```

Work:

- Add shadow atlas and noise atlas asset paths.
- Add effect texture descriptors to UI runtime policy.
- Add DGUI helpers for texture shadow and noise overlay.
- Ensure Product tier checks active quality before using effect textures.
- Add lab previews for texture shadow and noise.
- Add diagnostic display for missing effect textures.

Acceptance:

- Missing required Product-tier effect texture is visible in diagnostics.
- Refined tier does not require Product textures.
- Product tier uses texture effects only when budget permits.
- Texture switch count is visible in UI Lab.
- No per-frame effect texture upload.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_ui_runtime
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target ui_lab
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_dgui|duct_test_ui_runtime"
python tools/check_include_boundaries.py
git diff --check
```

### Batch 10: Cinematic Blur Request and Final Foundation Gate

Commit:

```text
feat(ui): add DGUI cinematic effect gate
```

Files:

```text
engine/ui/dgui/dgui_effects.h
engine/ui/dgui/dgui_effects.cpp
engine/ui/dgui/dgui_visual_budget.h
engine/ui/dgui/dgui_visual_budget.cpp
engine/ui/dgui/dgui_frame_stats.h
engine/ui/dgui/dgui_frame_stats.cpp
labs/ui_lab/windows/dgui_foundation_window.cpp
tests/unit/dgui/test_dgui_visual_budget.cpp
docs/architecture/04-editor/dgui.md
docs/architecture/CODEBASE_REALITY.md
```

Work:

- Add explicit blur request collection.
- Enforce one blur request per frame.
- Enforce `maxOffscreenPasses`.
- Add Cinematic preview in UI Lab.
- If no real offscreen blur pass exists yet, the batch must still implement the request/validation
  contract and show "blur unavailable / downgraded" as a visible quality reason. It must not fake
  a blur visually.
- Update `CODEBASE_REALITY.md` to reflect completed DGUI foundation state.

Acceptance:

- Basic and Refined tiers never request blur.
- Product tier does not use permanent blur.
- Cinematic tier can request blur when budget allows.
- Over-budget blur downgrades visibly.
- UI Lab displays final stats and quality reason.
- This completes the DGUI foundation plan without connecting product surfaces.

Validation:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_dgui
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target ui_lab
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_dgui
python tools/check_include_boundaries.py
git diff --check
```

Final manual gate:

- Launch `ui_lab`.
- Inspect DGUI Foundation gallery.
- Confirm real typography.
- Confirm cheap and texture effects show at expected tiers.
- Confirm downgrade reasons are visible.
- Confirm draw commands / vertices / indices / texture switches / offscreen passes are visible.
- Confirm no product surface was connected by this plan.

## 18. Documentation Updates

Architecture docs to update across the plan:

```text
docs/architecture/04-editor/dgui.md
docs/architecture/04-editor/imgui-backend.md
docs/architecture/04-editor/imgui-theme.md
docs/architecture/04-editor/ui-runtime.md
docs/architecture/04-editor/editor-widgets.md
docs/architecture/CODEBASE_REALITY.md
```

Generated architecture outputs must be regenerated only through archmap:

```text
docs/architecture/MAP.md
docs/architecture/architecture.json
docs/architecture/05-infrastructure/module-registry.md
```

The active UI Lab roadmap may be updated to reference DGUI as the new certification foundation:

```text
docs/plans/editor-ui-lab-roadmap-plan.md
```

## 19. Test Matrix

Required unit test targets:

```text
duct_test_imgui_texture_registry
duct_test_imgui_font_atlas
duct_test_imgui_theme
duct_test_ui_runtime
duct_test_dgui
duct_test_editor_widgets
```

Required non-test build target for lab work:

```text
ui_lab
```

Recommended full local gate after major batches:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
python tools/check_include_boundaries.py
git diff --check
```

Optional lab gate:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake -DDUCT_BUILD_LABS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target ui_lab
```

## 20. Stop Conditions

Stop and ask before implementation if any of the following occur:

- `duct_dgui` needs to depend on `editor-app`, `editor-framework`, ECS, Scene, or Resource.
- A product surface needs behavior that is not represented in current engine/editor contracts.
- A public DGUI header needs to expose ImGui internal types such as `ImRect`.
- Font assets cannot be added with clear license/provenance.
- Product/Cinematic effects require more backend texture/offscreen support than Batch 1/2/10
  explicitly provide.
- A missing font/icon/effect texture is being hidden behind a blank/default fallback.
- Backend texture expansion starts relying on silent pool growth or normal-frame `WaitIdle()`.
- UI Lab code starts becoming the implementation that product code consumes directly.
- A batch cannot define a concrete test or manual validation gate.

## 21. Commit Slicing

Use one commit per batch unless a batch is split for review.

Recommended commit sequence:

```text
docs(ui): add DGUI architecture contract
feat(ui): add explicit ImGui UI texture budget
feat(ui): add UI texture policy for DGUI effects
feat(ui): add asset-backed ImGui font registry
feat(ui): add DGUI foundation module
feat(ui): add DGUI visual budget and quality tiers
feat(ui): add DGUI draw primitives
feat(ui): add certified DGUI base widgets
feat(lab): add DGUI foundation gallery
feat(ui): add DGUI product-tier effect textures
feat(ui): add DGUI cinematic effect gate
```

Do not combine product surface integration into these commits.

## 22. Final Acceptance for This Plan

The plan is complete when:

- backend UI texture budget is explicit and tested
- asset-backed fonts are resolved through a real registry
- DGUI target exists and builds independently
- DGUI style/layout/draw/budget/stats APIs exist
- DGUI base widgets exist
- existing certified editor widgets can compose DGUI primitives
- UI Lab shows DGUI Foundation gallery
- Product and Cinematic effect paths have real budget/policy contracts
- downgrade reason is visible
- no missing asset is silently hidden
- no product surface has been connected ahead of certification

After this plan, the next plan may connect Project Launcher / Content Browser / Console to certified
DGUI widgets. That future product integration is intentionally not part of this document.
