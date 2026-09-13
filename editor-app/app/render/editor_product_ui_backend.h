#pragma once

#include "editor_ui_runtime_assets.h"

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor {

struct ProductUiBackendOptions {
    imgui_backend::MultiViewportPolicy multiViewportPolicy =
        imgui_backend::MultiViewportPolicy::Disabled;
    rhi::PresentMode supplementalPresentMode = rhi::PresentMode::Fifo;
    imgui_backend::MultiViewportBudgetDesc multiViewportBudget{};
};

// Applies the complete product-owned multi-viewport contract to a backend descriptor. Disabled
// mode intentionally leaves all supplemental ownership fields empty; Required mode fails unless
// every Application-owned platform/presentation dependency is available.
[[nodiscard]] auto
ConfigureProductMultiViewportBackend(imgui_backend::ImGuiBackendDesc& backendDesc,
                                     const app::EngineContext& engine,
                                     const ProductUiBackendOptions& options) -> Result<void>;

struct ProductUiBackendInitResult {
    std::vector<ui_runtime::IconAtlasDesc> iconAtlases{};
    ui_runtime::TexturePolicyDesc texturePolicy{};
    ui_runtime::ScaleEnvironment scale{};
    std::uint32_t framesInFlight = 0;
};

[[nodiscard]] auto InitializeProductUiBackend(
    imgui_backend::ImGuiBackend& imgui, app::EngineContext& engine, std::uint32_t framesInFlight,
    std::string_view shaderDir, std::string_view ownerName, const ProductUiBackendOptions& options,
    const ui_runtime::ScaleEnvironment& scale) -> Result<ProductUiBackendInitResult>;

} // namespace duct::editor
