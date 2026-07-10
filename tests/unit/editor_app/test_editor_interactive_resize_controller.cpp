#include "editor-app/app/render/editor_interactive_resize_controller.h"

#include <gtest/gtest.h>

namespace {

[[nodiscard]] auto ResizeEvent(duct::platform::EventType type) -> duct::platform::Event {
    duct::platform::Event event{};
    event.type = type;
    return event;
}

TEST(EditorInteractiveResizeController, LifecycleEventsAreIdempotent) {
    using duct::editor::EditorInteractiveResizeState;
    using duct::platform::EventType;
    duct::editor::EditorInteractiveResizeController controller;

    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::Idle);
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeBegin));
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeBegin));
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::InteractiveResize);
    EXPECT_TRUE(controller.FreezesInteraction());

    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeEnd));
    controller.HandleEvent(ResizeEvent(EventType::WindowInteractiveResizeEnd));
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::CommitPending);
    controller.NotifyPresentSucceeded();
    EXPECT_EQ(controller.State(), EditorInteractiveResizeState::CapturePending);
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

} // namespace
