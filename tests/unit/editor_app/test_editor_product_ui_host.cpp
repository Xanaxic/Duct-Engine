#include "editor-app/app/render/editor_product_ui_host.h"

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
    EXPECT_EQ(frame.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(host.HasFinalizedFrame());
}

} // namespace
