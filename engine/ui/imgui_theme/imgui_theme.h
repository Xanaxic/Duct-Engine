#pragma once

// Duct ImGui Theme — public API.
//
// Three-stage pipeline (no single-arg convenience shortcut):
//   (1) MakeThemeSource(id)         -> EditorThemeSourceTokens   (pure data factory)
//   (2) ResolveThemeTokens(src,     -> EditorThemeRuntimeTokens  (binds ImFont* via resolver)
//                         fonts, dpi)
//   (3) ApplyThemeToImGuiStyle(rt)  -> writes ImGuiStyle          (needs live ImGui context)
//
// Why three stages and no ApplyEditorTheme(desc) shortcut:
//   src + dpiScale alone cannot produce ImFont* bindings — a font resolver is
//   required. A single-arg shortcut would force a hidden global resolver or a
//   silent fallback to ImGui's default font, both violating the no-silent-
//   fallback rule. Each stage has one responsibility and is independently
//   testable.
//
// Theme runtime ownership:
//   EditorThemeRuntimeStore owns the current runtime tokens. EditorWorkbench owns
//   one instance; editor runtime code reads it through borrowed pointers.
//   ApplyThemeToImGuiStyle only writes ImGuiStyle; store.Apply only writes the
//   store. The two steps are deliberately separate so callers control ordering.

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <cstdint>

struct ImFont;
struct ImGuiContext;

namespace duct::imgui_theme {

// ---- Runtime-layer font binding (holds ImFont*, NOT serializable) ----

/// Resolved font binding produced by IEditorFontResolver. Only valid within the
/// live ImGui context / font atlas lifetime. Must not be persisted.
struct EditorFontBinding {
    ImFont* font = nullptr; // Filled by the font atlas owner.
    float sizePx = 0.0F;    // Scaled runtime size used when pushing this font.
};

// ---- Runtime tokens (resolved, hold ImFont*, NOT serializable) ----

struct EditorThemeRuntimeTokens {
    std::array<duct::math::float4, kEditorColorRoleCount> colors{};
    std::array<float, kEditorSpacingRoleCount> spacing{};
    std::array<EditorFontBinding, kEditorFontRoleCount> fonts{};
    float rounding = 0.0F;
    float borderSize = 1.0F;
    float disabledAlpha = 0.5F;
};

// ---- Theme id ----

enum class EditorThemeId {
    DuctIndustrialGraphite,
};

// ---- Font resolver interface (implemented by the font atlas owner) ----

/// Implemented by the imgui_backend / font atlas owner. ResolveFont must return
/// Err (not a silent default) when a requested font cannot be matched, so that
/// ResolveThemeTokens propagates the failure rather than_BINDING to a wrong
/// font.
class IEditorFontResolver {
  public:
    virtual ~IEditorFontResolver() = default;
    [[nodiscard]] virtual auto ResolveFont(const EditorFontSpec& spec)
        -> Result<EditorFontBinding> = 0;
};

// ---- Color space contract ----
//
// Authoring face: sRGB 8-bit / hex (Figma, screenshots, design tokens).
// Runtime face: linear float4 in [0,1] (TryColor / DguiStyle / ImGuiStyle colors).
//
// MakeDuctIndustrialGraphiteSource() converts sRGB8 -> linear once at source
// construction. Callers must not convert again in DGUI or widgets. When sampling
// a live color for authoring, convert linear runtime values back with
// LinearColorToSrgb8() / LinearChannelToSrgb8() before comparing to hex.

struct EditorSrgb8Color {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    float a = 1.0F;
};

[[nodiscard]] auto Srgb8ChannelToLinear(std::uint8_t channel) noexcept -> float;
[[nodiscard]] auto LinearChannelToSrgb8(float linear) noexcept -> std::uint8_t;
[[nodiscard]] auto MakeLinearColorFromSrgb8(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                           float a = 1.0F) noexcept -> duct::math::float4;
[[nodiscard]] auto LinearColorToSrgb8(const duct::math::float4& linear) noexcept
    -> EditorSrgb8Color;

// ---- Stage 1: source token factory (pure data) ----

[[nodiscard]] auto MakeThemeSource(EditorThemeId id) -> Result<EditorThemeSourceTokens>;

// Internal factory used by MakeThemeSource(DuctIndustrialGraphite). Exposed for
// unit tests that want to assert specific token values without going through
// the id enum.
[[nodiscard]] auto MakeDuctIndustrialGraphiteSource() -> EditorThemeSourceTokens;

// ---- Stage 2: resolve runtime tokens ----

/// Resolve source tokens into runtime tokens by binding fonts through the
/// resolver and applying dpiScale to spacing / font sizes. dpiScale multiplies
/// spacing values and font sizePx before resolving; colors are copied unchanged.
/// If the resolver returns Err for any font role, this function returns Err —
/// no silent fallback to a default font.
[[nodiscard]] auto ResolveThemeTokens(const EditorThemeSourceTokens& src,
                                      IEditorFontResolver& fonts, float dpiScale)
    -> Result<EditorThemeRuntimeTokens>;

// ---- Stage 3: write ImGuiStyle ----

/// Apply runtime tokens to the current thread's ImGuiStyle (colors, spacing,
/// rounding, border, disabled alpha). Requires a live ImGui context on the
/// calling thread. Returns Err if no context is current. Does NOT touch the
/// EditorThemeRuntimeStore — store update is a separate explicit step.
[[nodiscard]] auto ApplyThemeToImGuiStyle(const EditorThemeRuntimeTokens& tokens) -> Result<void>;

// ---- Theme runtime store ----

/// Owning store for the current runtime tokens. PR 4 EditorWorkbench owns one
/// instance; grid/gizmo read it via a borrowed pointer. Lifetime = EditorWorkbench
/// lifetime; the contained ImFont* bindings become invalid when the ImGui
/// context is torn down (which must happen before EditorWorkbench shutdown).
class EditorThemeRuntimeStore {
  public:
    EditorThemeRuntimeStore() = default;

    EditorThemeRuntimeStore(const EditorThemeRuntimeStore&) = delete;
    auto operator=(const EditorThemeRuntimeStore&) -> EditorThemeRuntimeStore& = delete;
    EditorThemeRuntimeStore(EditorThemeRuntimeStore&&) = delete;
    auto operator=(EditorThemeRuntimeStore&&) -> EditorThemeRuntimeStore& = delete;

    /// Store the current runtime tokens. Called by the workbench after
    /// ApplyThemeToImGuiStyle (or directly by tests).
    [[nodiscard]] auto Apply(const EditorThemeRuntimeTokens& tokens) -> Result<void>;
    void Reset() noexcept;

    /// Borrow the current tokens. Returns nullptr if Apply has not been called.
    [[nodiscard]] auto Current() const noexcept -> const EditorThemeRuntimeTokens*;

  private:
    bool hasValue_ = false;
    EditorThemeRuntimeTokens tokens_{};
};

// ---- Service accessors (read from store; for runtime code: grid/gizmo/panel) ----

/// Returns Err when the store is empty or the requested role is outside the
/// declared role range. Callers must not silently turn missing theme data into
/// zero colors. On success the float4 RGB channels are linear [0,1], not sRGB.
[[nodiscard]] auto TryColor(const EditorThemeRuntimeStore& store, EditorColorRole role)
    -> Result<duct::math::float4>;
/// Returns Err when the store is empty or the requested role is outside the
/// declared role range. Callers must not silently turn missing theme data into
/// zero spacing.
[[nodiscard]] auto TrySpacing(const EditorThemeRuntimeStore& store, EditorSpacingRole role)
    -> Result<float>;

} // namespace duct::imgui_theme
