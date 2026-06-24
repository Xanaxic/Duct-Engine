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
//   EditorThemeRuntimeStore owns the current runtime tokens. PR 4 EditorHost
//   owns one instance; PR 8 grid / PR 9 gizmo read it through a borrowed
//   pointer. ApplyThemeToImGuiStyle only writes ImGuiStyle; store.Apply only
//   writes the store. The two steps are deliberately separate so callers
//   control apply+store ordering (see spec §4).

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

struct ImFont;
struct ImGuiContext;

namespace duct::imgui_theme {

// ---- Runtime-layer font binding (holds ImFont*, NOT serializable) ----

/// Resolved font binding produced by IEditorFontResolver. Only valid within the
/// live ImGui context / font atlas lifetime. Must not be persisted.
struct EditorFontBinding {
    ImFont* font = nullptr; // Filled by the font atlas owner. May be nullptr for
                            // EditorFontRole::Icon in E6 (icon font not loaded yet).
};

// ---- Runtime tokens (resolved, hold ImFont*, NOT serializable) ----

struct EditorThemeRuntimeTokens {
    std::array<duct::math::float4, kEditorColorRoleCount> colors{};
    std::array<float, kEditorSpacingRoleCount> spacing{};
    std::array<EditorFontBinding, kEditorFontRoleCount> fonts{};
    std::array<char32_t, kEditorIconRoleCount> icons{};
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

// ---- Stage 1: source token factory (pure data) ----

[[nodiscard]] auto MakeThemeSource(EditorThemeId id) -> Result<EditorThemeSourceTokens>;

// Internal factory used by MakeThemeSource(DuctIndustrialGraphite). Exposed for
// unit tests that want to assert specific token values without going through
// the id enum.
[[nodiscard]] auto MakeDuctIndustrialGraphiteSource() -> EditorThemeSourceTokens;

// ---- Stage 2: resolve runtime tokens ----

/// Resolve source tokens into runtime tokens by binding fonts through the
/// resolver and applying dpiScale to spacing / font sizes. dpiScale multiplies
/// spacing values and font sizePx before resolving; color and icon codepoints
/// are copied unchanged. If the resolver returns Err for any font role other
/// than EditorFontRole::Icon (which may be unbound in E6), this function
/// returns Err — no silent fallback to a default font.
[[nodiscard]] auto ResolveThemeTokens(const EditorThemeSourceTokens& src,
                                      IEditorFontResolver& fonts, float dpiScale)
    -> Result<EditorThemeRuntimeTokens>;

// ---- Stage 3: write ImGuiStyle ----

/// Apply runtime tokens to the current thread's ImGuiStyle (colors, spacing,
/// rounding, border, disabled alpha). Requires a live ImGui context on the
/// calling thread. Returns Err if no context is current. Does NOT touch the
/// EditorThemeRuntimeStore — store update is a separate explicit step.
[[nodiscard]] auto ApplyThemeToImGuiStyle(const EditorThemeRuntimeTokens& tokens) -> Result<void>;

// ---- Pure token accessors (unit-test / low-level) ----

[[nodiscard]] auto Color(const EditorThemeRuntimeTokens& tokens, EditorColorRole role)
    -> duct::math::float4;
[[nodiscard]] auto Spacing(const EditorThemeRuntimeTokens& tokens, EditorSpacingRole role) -> float;

// ---- Theme runtime store ----

/// Owning store for the current runtime tokens. PR 4 EditorHost owns one
/// instance; grid/gizmo read it via a borrowed pointer. Lifetime = EditorHost
/// lifetime; the contained ImFont* bindings become invalid when the ImGui
/// context is torn down (which must happen before EditorHost shutdown).
class EditorThemeRuntimeStore {
  public:
    EditorThemeRuntimeStore() = default;

    EditorThemeRuntimeStore(const EditorThemeRuntimeStore&) = delete;
    auto operator=(const EditorThemeRuntimeStore&) -> EditorThemeRuntimeStore& = delete;
    EditorThemeRuntimeStore(EditorThemeRuntimeStore&&) = delete;
    auto operator=(EditorThemeRuntimeStore&&) -> EditorThemeRuntimeStore& = delete;

    /// Store the current runtime tokens. Called by the host after
    /// ApplyThemeToImGuiStyle (or directly by tests).
    [[nodiscard]] auto Apply(const EditorThemeRuntimeTokens& tokens) -> Result<void>;

    /// Borrow the current tokens. Returns nullptr if Apply has not been called.
    [[nodiscard]] auto Current() const noexcept -> const EditorThemeRuntimeTokens*;

  private:
    bool hasValue_ = false;
    EditorThemeRuntimeTokens tokens_{};
};

// ---- Service accessors (read from store; for runtime code: grid/gizmo/panel) ----

/// Read a color from the store. Returns a zero vector if the store is empty
/// (Current()==nullptr) — this is a read-only diagnostic path, not a mutation,
/// so it does not raise an Err. Callers that require a valid theme should check
/// store.Current() first.
[[nodiscard]] auto Color(const EditorThemeRuntimeStore& store, EditorColorRole role)
    -> duct::math::float4;
[[nodiscard]] auto Spacing(const EditorThemeRuntimeStore& store, EditorSpacingRole role) -> float;

} // namespace duct::imgui_theme
