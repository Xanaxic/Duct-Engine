#pragma once

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/temp_dir.h"
#include "tests/unit/dgui/dgui_dock_test_support.h"
#include "tests/unit/editor_app/assets/editor_box_resource_test_support.h"
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::product_test {

inline constexpr float kTestPaneTabHeight = 28.0F;

[[nodiscard]] auto TestScenePreview() noexcept -> render_runtime::Instance*;

class ProductInputWindow final : public IManagedWindowPlatform {
  public:
    platform::WindowId window;
    auto QueryPlatformViewport(dgui::PlatformViewportId viewport) const
        -> Result<dgui::PlatformViewportInfo> override;
    auto ConfigureToolWindow(dgui::PlatformViewportId, const platform::WindowSizeConstraints&)
        -> Result<platform::WindowChromeCapabilities> override {
        return Result<platform::WindowChromeCapabilities>::Ok({});
    }
    auto SubmitHitTestProvider(dgui::PlatformViewportId, platform::WindowHitTestProvider)
        -> Result<void> override {
        return Result<void>::Ok();
    }
    auto Minimize(dgui::PlatformViewportId) -> Result<void> override { return Result<void>::Ok(); }
    auto ToggleMaximize(dgui::PlatformViewportId) -> Result<void> override {
        return Result<void>::Ok();
    }
    auto SetRelativePointerMode(platform::WindowId target, platform::WindowRelativePointerMode mode)
        -> Result<void> override;
    platform::WindowId pointerModeWindow;
    platform::WindowRelativePointerMode pointerMode = platform::WindowRelativePointerMode::Absolute;
    int pointerModeChanges = 0;
    std::optional<platform::WindowRelativePointerMode> failPointerMode;
    bool failPointerModePersistently = false;
    std::vector<std::pair<platform::WindowId, platform::WindowRelativePointerMode>>
        pointerModeRequests;
};

class EditorProductPathTest : public ::testing::Test {
  protected:
    void SetUp() override;

    void TearDown() override { EXPECT_TRUE(jobs.Shutdown().IsOk()); }

    auto PrepareViews(Workbench& workbench, bool wireframeSupported = false)
        -> Result<std::vector<render_runtime::ViewRequest>>;

    dgui::test::ImGuiContextGuard contextGuard{1280.0F, 720.0F};
    dgui::test_support::NativeDockFixture fixture;
    dgui::Runtime dguiRuntime;
    std::optional<platform::Platform> platform;
    std::optional<platform::Window> window;
    std::optional<tests::TempDir> directory;
    config::Project project;
    jobs::JobSystem jobs;
    ecs::World world;
    scene::World sceneWorld{world};
    test_support::BoxResourceHarness editorBox;
    app::EngineContext engine{};
    tests::rendering::MockDevice rhiDevice;
    SettingsSession settings;
    ProductInputWindow managedWindow;
};

class EditorWorkbenchProductPathTest : public EditorProductPathTest {
  protected:
    void SetUp() override;

    void TearDown() override;

    void RunFrame(bool commit, std::string_view observeTarget = {}, bool requireTarget = true);

    void Queue(platform::Event event);

    auto ContentRect(std::string_view scope) -> dgui::Rect;

    void Click(dgui::Vec2 point);

    void Navigate(bool pressed);

    void Key(platform::KeyCode key, bool pressed);

    auto CameraPosition() -> math::float3;

    void SettleInput();

    auto BeginHierarchyRename() -> ecs::EntityHandle;

    void Text(std::string_view text);

    void HistoryShortcut(platform::KeyCode key);

    std::vector<core::SceneEntityId> selectionToInstall;
    std::optional<dgui::Rect> observedTarget;
    imgui_backend::ImGuiPlatformInput nativeInput;
    Workbench workbench;
    bool workbenchInitialized = false;
    bool viewportTextureAvailable = false;
    bool canUndo = false;
    bool documentDirty = false;
    std::string activeToolName;
    // Native platform focus seam; logical Pane focus still comes from actual DGUI interactions.
    bool primaryWindowFocused = true;
    std::vector<imgui_backend::InputEvent> processedInput;
    std::vector<render_runtime::ViewRequest> preparedViews;
    std::vector<render_overlays::AnalyticGridViewConfig> preparedGrids;
    std::vector<render_overlays::WorldLineViewConfig> preparedVolumeBounds;
};

} // namespace duct::editor::product_test
