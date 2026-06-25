#include "engine/ui/dgui/dgui_visual_budget.h"

namespace duct::dgui {

namespace {

constexpr const char* kInvalidBudgetReason = "invalid visual budget";
constexpr const char* kDrawCommandBudgetReason = "draw command budget exceeded";
constexpr const char* kVertexBudgetReason = "vertex budget exceeded";
constexpr const char* kIndexBudgetReason = "index budget exceeded";
constexpr const char* kTextureSwitchBudgetReason = "texture switch budget exceeded";
constexpr const char* kOffscreenPassBudgetReason = "offscreen pass budget exceeded";
constexpr const char* kOffscreenPassUnavailableReason = "offscreen pass budget unavailable";

[[nodiscard]] auto IsKnownTier(DguiVisualTier tier) noexcept -> bool {
    switch (tier) {
    case DguiVisualTier::Basic:
    case DguiVisualTier::Refined:
    case DguiVisualTier::Product:
    case DguiVisualTier::Cinematic:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsBudgetValid(const DguiVisualBudget& budget) noexcept -> bool {
    return IsKnownTier(budget.requestedTier) && budget.maxDrawCommands > 0 &&
           budget.maxVertices > 0 && budget.maxIndices > 0 && budget.maxUiTextures > 0 &&
           budget.maxOffscreenPasses >= 0;
}

[[nodiscard]] auto Demote(DguiVisualTier tier) noexcept -> DguiVisualTier {
    switch (tier) {
    case DguiVisualTier::Cinematic:
        return DguiVisualTier::Product;
    case DguiVisualTier::Product:
        return DguiVisualTier::Refined;
    case DguiVisualTier::Refined:
        return DguiVisualTier::Basic;
    case DguiVisualTier::Basic:
        return DguiVisualTier::Basic;
    }
    return DguiVisualTier::Basic;
}

[[nodiscard]] auto ResolveTier(DguiVisualTier tier) noexcept -> DguiResolvedQuality {
    switch (tier) {
    case DguiVisualTier::Basic:
        return DguiResolvedQuality{
            .activeTier = DguiVisualTier::Basic,
            .cheapShadow = false,
            .textureShadow = false,
            .gradient = false,
            .noiseTexture = false,
            .blur = false,
            .animatedEffects = false,
        };
    case DguiVisualTier::Refined:
        return DguiResolvedQuality{
            .activeTier = DguiVisualTier::Refined,
            .cheapShadow = true,
            .textureShadow = false,
            .gradient = true,
            .noiseTexture = false,
            .blur = false,
            .animatedEffects = true,
        };
    case DguiVisualTier::Product:
        return DguiResolvedQuality{
            .activeTier = DguiVisualTier::Product,
            .cheapShadow = true,
            .textureShadow = true,
            .gradient = true,
            .noiseTexture = true,
            .blur = false,
            .animatedEffects = true,
        };
    case DguiVisualTier::Cinematic:
        return DguiResolvedQuality{
            .activeTier = DguiVisualTier::Cinematic,
            .cheapShadow = true,
            .textureShadow = true,
            .gradient = true,
            .noiseTexture = true,
            .blur = true,
            .animatedEffects = true,
        };
    }
    return ResolveTier(DguiVisualTier::Basic);
}

[[nodiscard]] auto FirstBudgetOverrun(const DguiVisualBudget& budget,
                                      const DguiFrameStats& previousFrame) noexcept -> const char* {
    if (previousFrame.drawCommands > budget.maxDrawCommands) {
        return kDrawCommandBudgetReason;
    }
    if (previousFrame.totalVertices > budget.maxVertices) {
        return kVertexBudgetReason;
    }
    if (previousFrame.totalIndices > budget.maxIndices) {
        return kIndexBudgetReason;
    }
    if (previousFrame.textureSwitches > budget.maxUiTextures) {
        return kTextureSwitchBudgetReason;
    }
    if (previousFrame.offscreenPasses > budget.maxOffscreenPasses) {
        return kOffscreenPassBudgetReason;
    }
    return nullptr;
}

[[nodiscard]] auto StaticTierConstraintReason(DguiVisualTier tier,
                                              const DguiVisualBudget& budget) noexcept
    -> const char* {
    if (tier == DguiVisualTier::Cinematic && budget.maxOffscreenPasses == 0) {
        return kOffscreenPassUnavailableReason;
    }
    return nullptr;
}

} // namespace

auto ResolveDguiQuality(const DguiVisualBudget& budget, const DguiFrameStats& previousFrame)
    -> DguiResolvedQuality {
    if (!IsBudgetValid(budget)) {
        DguiResolvedQuality quality = ResolveTier(DguiVisualTier::Basic);
        quality.downgradeReason = kInvalidBudgetReason;
        return quality;
    }

    const char* reason = nullptr;
    DguiVisualTier activeTier = budget.requestedTier;
    reason = StaticTierConstraintReason(activeTier, budget);
    if (reason != nullptr) {
        activeTier = Demote(activeTier);
    }
    if (budget.adaptiveQuality) {
        const char* overrunReason = FirstBudgetOverrun(budget, previousFrame);
        if (overrunReason != nullptr) {
            reason = overrunReason;
            activeTier = Demote(activeTier);
        }
    }

    DguiResolvedQuality quality = ResolveTier(activeTier);
    quality.downgradeReason = reason;
    return quality;
}

} // namespace duct::dgui
