#pragma once

#include "engine/platform/startup_presentation/startup_window.h"

#include <filesystem>

namespace duct::editor {

// Product-owned startup colors. They intentionally do not depend on the Editor UI theme because
// the startup presentation exists before the Editor UI runtime and survives future UI rewrites.
struct EditorStartupPalette final {
    static constexpr startup_presentation::RgbaColor kTextPrimary{
        .red = 0.9F,
        .green = 0.9F,
        .blue = 0.9F,
        .alpha = 1.0F,
    };
    static constexpr startup_presentation::RgbaColor kTextSecondary{
        .red = 0.6F,
        .green = 0.6F,
        .blue = 0.6F,
        .alpha = 1.0F,
    };
    static constexpr startup_presentation::RgbaColor kProgressTrack{
        .red = 0.08F,
        .green = 0.08F,
        .blue = 0.08F,
        .alpha = 1.0F,
    };
    static constexpr startup_presentation::RgbaColor kProgressFill{
        .red = 0.95F,
        .green = 0.24F,
        .blue = 0.02F,
        .alpha = 1.0F,
    };
};

// Builds the single Editor product visual contract from the physical engine resource root. The
// startup session is created before VFS mounting, so every returned asset path is an absolute loose
// bundle path and never a virtual /engine path.
[[nodiscard]] auto
BuildEditorStartupVisualSpec(const std::filesystem::path& physicalEngineResourceRoot)
    -> Result<startup_presentation::StartupSplashSpec>;

} // namespace duct::editor
