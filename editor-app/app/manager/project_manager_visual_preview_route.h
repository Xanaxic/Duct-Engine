#pragma once

#include "editor-app/app/manager/project_manager/mock/project_manager_visual_mock_intent_handler.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_runtime.h"

#include <cstdint>

namespace duct::app {
struct EngineContext;
}

namespace duct::dgui {
class DguiFrame;
}

namespace duct::editor {

class EditorChromeController;
class EditorProductUiHost;

// App-private owner of the protected visual oracle composition. It owns deterministic preview
// state, generation-bound font bindings, and the mock unavailable intent sink; it never reads
// project or filesystem data.
class ProjectManagerVisualPreviewRoute final {
  public:
    [[nodiscard]] static constexpr auto ChromeHeight() noexcept -> float {
        return kProjectManagerVisualPreviewChromeHeight;
    }
    [[nodiscard]] static auto Create(ProjectManagerVisualPreviewScenario scenario)
        -> Result<ProjectManagerVisualPreviewRoute>;

    [[nodiscard]] auto EnsureGeneration(EditorProductUiHost& host) -> Result<void>;
    void ResetGeneration() noexcept;
    [[nodiscard]] auto Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                            EditorChromeController& chromeController, float chromeHeight)
        -> Result<void>;

  private:
    ProjectManagerVisualPreviewState state_{};
    ProjectManagerVisualMockIntentHandler intentHandler_{};
    ProjectManagerVisualPreviewFonts fonts_{};
    std::uint64_t fontsGeneration_ = 0;
};

} // namespace duct::editor
