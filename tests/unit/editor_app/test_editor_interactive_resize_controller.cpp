#include "editor-app/app/render/editor_interactive_resize_controller.h"
#include "engine/ui/dgui/dgui_frame.h"

#include <gtest/gtest.h>

namespace {

[[nodiscard]] auto ResizeEvent(duct::platform::EventType type) -> duct::platform::Event {
    duct::platform::Event event{};
    event.type = type;
    return event;
}

TEST(EditorInteractiveResizeController, LifecycleWaitsForMatchingFinalPresent) {
    using duct::editor::EditorInteractiveResizeState;
    using duct::platform::EventType;
    duct::editor::EditorInteractiveResizeController controller;
    ASSERT_TRUE(controller.OnFramebufferResized(800, 600).IsOk());

    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeBegin));
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeBegin));
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::InteractiveResize);
    EXPECT_TRUE(controller.FreezesInteraction());

    ASSERT_TRUE(controller.OnFramebufferResized(1200, 900).IsOk());
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeEnd));
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeEnd));
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::AwaitingFinalPresent);

    controller.NotifyPresentSucceeded(800, 600);
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::AwaitingFinalPresent);
    controller.NotifyPresentSucceeded(1200, 900);
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::Idle);
    EXPECT_FALSE(controller.FreezesInteraction());
}

TEST(EditorInteractiveResizeController, LateFramebufferResizeUpdatesFinalPresentExtent) {
    using duct::editor::EditorInteractiveResizeState;
    using duct::platform::EventType;
    duct::editor::EditorInteractiveResizeController controller;
    ASSERT_TRUE(controller.OnFramebufferResized(800, 600).IsOk());
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeBegin));
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeEnd));

    ASSERT_TRUE(controller.OnFramebufferResized(1600, 1000).IsOk());
    controller.NotifyPresentSucceeded(800, 600);
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::AwaitingFinalPresent);
    controller.NotifyPresentSucceeded(1600, 1000);
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::Idle);
}

TEST(EditorInteractiveResizeController, CloseCancelsResizeState) {
    using duct::editor::EditorInteractiveResizeState;
    using duct::platform::EventType;
    duct::editor::EditorInteractiveResizeController controller;
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeBegin));
    controller.HandleEvent(ResizeEvent(EventType::WindowClose));
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::Idle);
    EXPECT_FALSE(controller.FreezesInteraction());
}

TEST(EditorInteractiveResizeController, InvalidFramebufferExtentFailsExplicitly) {
    duct::editor::EditorInteractiveResizeController controller;

    auto result = controller.OnFramebufferResized(0, 600);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorInteractiveResizeController, UninitializedPresentationIsAnExplicitNoOp) {
    duct::editor::EditorInteractiveResizeController controller;
    duct::dgui::DguiFrame frame;

    auto result = controller.DrawPresentation(frame, 1.0F);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

} // namespace
