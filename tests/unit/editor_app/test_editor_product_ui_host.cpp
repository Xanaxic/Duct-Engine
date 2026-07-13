#include "editor-app/app/render/editor_product_ui_host.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"

#include <gtest/gtest.h>

namespace {

TEST(EditorProductUiHost, BeginFrameBeforeInitializeIsRejected) {
    duct::editor::EditorProductUiHost host;
    duct::platform::Window window;

    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Cold);
    EXPECT_FALSE(host.HasFinalizedFrame());

    auto frame = host.BeginFrame(window, 1.0F / 60.0F);

    ASSERT_TRUE(frame.IsErr());
    EXPECT_EQ(frame.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(host.HasFinalizedFrame());
}

TEST(EditorProductUiHost, InitializationFailureRollsBackToRetryableColdState) {
    duct::editor::EditorProductUiHost host;
    duct::app::EngineContext missingServices;
    const duct::editor::EditorProductUiHostDesc desc{
        .shaderDir = "shaders",
        .framesInFlight = 2,
        .ownerName = "HostCpuTest",
    };

    auto first = host.Initialize(missingServices, desc);
    ASSERT_TRUE(first.IsErr());
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Cold);
    EXPECT_FALSE(host.HasLiveGeneration());
    EXPECT_EQ(host.Generation(), 0U);

    auto retry = host.Initialize(missingServices, desc);
    ASSERT_TRUE(retry.IsErr());
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Cold);
    EXPECT_FALSE(host.HasLiveGeneration());
}

TEST(EditorProductUiHost, CleanColdHostCanShutdownAndDestructWithoutGpuServices) {
    duct::editor::EditorProductUiHost host;
    duct::app::EngineContext missingServices;

    auto shutdown = host.ShutdownAfterDrain(missingServices);

    ASSERT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Destroyed);
    EXPECT_FALSE(host.HasLiveGeneration());
}

} // namespace
