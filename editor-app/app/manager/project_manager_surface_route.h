#pragma once

#include "editor-app/app/manager/project_manager_startup_error.h"
#include "editor-app/app/manager/project_manager/mock/project_manager_mock_intent_handler.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_surfaces/project_manager_surface_runtime.h"

#include <optional>

namespace duct::app {
struct EngineContext;
}

namespace duct::dgui {
class DguiFrame;
}

namespace duct::platform {
struct WindowHitTestProvider;
}

namespace duct::editor {

class EditorChromeController;
class EditorProductUiHost;

namespace detail {

void MakeProjectManagerMaximizeClientOwned(platform::WindowHitTestProvider& provider) noexcept;

} // namespace detail

// App-private owner of the PM3 mock-backed surface composition. It owns deterministic transient
// state and the mock unavailable intent sink; it never reads project or filesystem data.
class ProjectManagerSurfaceRoute final {
  public:
    [[nodiscard]] static constexpr auto ChromeHeight() noexcept -> float {
        return kProjectManagerChromeHeight;
    }
    [[nodiscard]] static auto Create(ProjectManagerPreviewScenario scenario,
                                     std::optional<ProjectManagerStartupError> startupError)
        -> Result<ProjectManagerSurfaceRoute>;

    [[nodiscard]] auto Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                            EditorChromeController& chromeController, float chromeHeight)
        -> Result<void>;

  private:
    ProjectManagerSurfaceState state_{};
    ProjectManagerMockIntentHandler intentHandler_{};
    std::optional<ProjectManagerStartupError> startupError_;
};

} // namespace duct::editor
