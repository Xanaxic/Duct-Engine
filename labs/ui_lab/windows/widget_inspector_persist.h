#pragma once

// Pure logic for the UI Lab widget inspector: seeding the draft from the
// compiled theme source, sRGB<->linear color conversion (for the pickers and
// export), TOML draft persistence (mirrors editor_settings.cpp conventions),
// and Export-to-source C++ text generation.
//
// This translation unit holds NO ImGui calls so it can be unit-tested in
// isolation (see tests/unit for the round-trip test).

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "labs/ui_lab/windows/widget_inspector_state.h"

#include <filesystem>
#include <string>

namespace duct::ui_lab {

// ---- Color space ----
// Theme source colors are stored LINEAR; pickers and C++ export work in sRGB.

// Inverse of imgui_theme's Srgb8ToLinear, applied per RGB channel (alpha passes
// through). Used to feed ImGui::ColorEdit4 an sRGB value that visually matches
// the rendered widget.
[[nodiscard]] auto LinearToSrgb(const math::float4& linear) -> math::float4;
// sRGB (from the picker) back to linear for storage in the draft tokens.
[[nodiscard]] auto SrgbToLinear(const math::float4& srgb) -> math::float4;

// ---- Draft lifecycle ----

// Seed a fresh draft from the compiled DuctIndustrialGraphite source + default
// card geometry. Returns Err only if the theme source factory fails.
[[nodiscard]] auto SeedWidgetInspectorDraft(UiLabWidgetInspectorState& inspector) -> Result<void>;

// True when the draft differs from the compiled source (drives the dirty
// indicator). Compares colors/spacing/rounding/border and card geometry.
[[nodiscard]] auto WidgetInspectorDiffersFromSource(const UiLabWidgetInspectorState& inspector)
    -> bool;

// ---- Draft persistence (TOML scratch, gitignored) ----

// Stable CWD-relative scratch path.
[[nodiscard]] auto WidgetInspectorDraftPath() -> std::filesystem::path;

// Load the draft from disk into inspector. Missing file is Ok (leaves the
// already-seeded draft untouched). Malformed values fall back per-field.
[[nodiscard]] auto LoadWidgetInspectorDraft(UiLabWidgetInspectorState& inspector,
                                            const std::filesystem::path& path) -> Result<void>;

// Serialize the current draft to TOML and write atomically.
[[nodiscard]] auto SaveWidgetInspectorDraft(const UiLabWidgetInspectorState& inspector,
                                            const std::filesystem::path& path) -> Result<void>;

// Serialize the draft to the TOML text form (exposed for the round-trip test).
[[nodiscard]] auto SerializeWidgetInspectorDraft(const UiLabWidgetInspectorState& inspector)
    -> std::string;
// Parse TOML text into inspector (exposed for the round-trip test). Unknown keys
// and sections are ignored (forward-compatible), matching editor_settings.cpp.
[[nodiscard]] auto DeserializeWidgetInspectorDraft(UiLabWidgetInspectorState& inspector,
                                                   std::string_view text) -> Result<void>;

// ---- Export to source ----

// Build copy-pasteable C++: a MakeDuctIndustrialGraphiteSource color/spacing
// block plus a DuctProjectCardStyle initializer. Values that differ from the
// compiled source are flagged with a trailing comment.
[[nodiscard]] auto BuildWidgetInspectorSourceExport(const UiLabWidgetInspectorState& inspector)
    -> std::string;

} // namespace duct::ui_lab
