#pragma once

#include "editor_ui_runtime_assets.h"

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::rhi {
struct FrameResourceContext;
} // namespace duct::rhi

namespace duct::editor {

struct EditorProductUiBackendInitResult {
    imgui_backend::ImGuiIconAtlasInfo iconAtlasInfo{};
    EditorUiEffectTextureArray effectTextures{};
    std::size_t effectTextureCount = 0;
    ui_runtime::UiTexturePolicyDesc texturePolicy{};
    float dpiScale = 1.0F;
    std::uint32_t framesInFlight = 0;
};

[[nodiscard]] auto
InitializeEditorProductUiBackend(imgui_backend::ImGuiBackend& imgui, app::EngineContext& engine,
                                 const rhi::FrameResourceContext& frameContext,
                                 std::string_view shaderDir, std::string_view ownerName)
    -> Result<EditorProductUiBackendInitResult>;

} // namespace duct::editor
