#pragma once

#include "editor_ui_runtime_assets.h"

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace duct::app {
struct EngineContext;
} // namespace duct::app

namespace duct::editor {

struct EditorProductUiBackendInitResult {
    std::vector<ui_runtime::UiIconAtlasDesc> iconAtlases{};
    EditorUiEffectTextureArray effectTextures{};
    std::size_t effectTextureCount = 0;
    ui_runtime::UiTexturePolicyDesc texturePolicy{};
    float dpiScale = 1.0F;
    std::uint32_t framesInFlight = 0;
};

[[nodiscard]] auto
InitializeEditorProductUiBackend(imgui_backend::ImGuiBackend& imgui, app::EngineContext& engine,
                                 std::uint32_t framesInFlight, std::string_view shaderDir,
                                 std::string_view ownerName)
    -> Result<EditorProductUiBackendInitResult>;

} // namespace duct::editor
