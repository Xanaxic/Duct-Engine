#pragma once

#include "engine/ui/dgui/dgui_frame_stats.h"

#include <cstdint>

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

[[nodiscard]] auto ResolveDguiQuality(const DguiVisualBudget& budget,
                                      const DguiFrameStats& previousFrame) -> DguiResolvedQuality;

} // namespace duct::dgui
