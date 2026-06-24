#include "editor-app/app/editor_host.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

namespace {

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

    const auto services = host.Services();
    EXPECT_NE(services.theme, nullptr);
    EXPECT_NE(services.reflection, nullptr);
    ASSERT_NE(services.editContext, nullptr);
    EXPECT_EQ(services.editContext->sceneWorld, nullptr);

    host.Shutdown(engine);
}

} // namespace
