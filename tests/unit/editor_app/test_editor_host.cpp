#include "editor-app/app/editor_host.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"

#include <imgui.h>

#include <gtest/gtest.h>

namespace {

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::SetCurrentContext(ctx_);
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

TEST(EditorHost, InitializeRequiresSceneWorld) {
    duct::editor::EditorHost host;
    duct::app::EngineContext engine;

    auto result = host.Initialize(engine, duct::editor::EditorHostDesc{});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorHost, InitializeOwnsRequiredServicesWithoutCachingSceneWorld) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::app::EngineContext engine;
    engine.sceneWorld = &sceneWorld;

    duct::editor::EditorHost host;
    auto result = host.Initialize(engine, duct::editor::EditorHostDesc{});

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    auto services = host.Services();
    ASSERT_TRUE(services.IsOk()) << services.GetMessage();
    EXPECT_NE(services.Unwrap().theme, nullptr);
    EXPECT_NE(services.Unwrap().reflection, nullptr);
    ASSERT_NE(services.Unwrap().editContext, nullptr);
    EXPECT_NE(services.Unwrap().panels, nullptr);
    EXPECT_NE(services.Unwrap().layout, nullptr);
    EXPECT_EQ(services.Unwrap().editContext->sceneWorld, nullptr);

    host.Shutdown(engine);
}

TEST(EditorHost, LoadLayoutIfNeededDisablesImGuiAutoIniOnRealHostPath) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::app::EngineContext engine;
    engine.sceneWorld = &sceneWorld;

    duct::editor::EditorHost host;
    auto init = host.Initialize(engine, duct::editor::EditorHostDesc{});
    ASSERT_TRUE(init.IsOk()) << init.GetMessage();

    ImGuiContextGuard guard;
    ImGui::GetIO().IniFilename = "imgui.ini";

    auto result = host.LoadLayoutIfNeeded();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(ImGui::GetIO().IniFilename, nullptr);

    host.Shutdown(engine);
}

} // namespace
