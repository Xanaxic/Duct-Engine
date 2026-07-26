#include "engine/application/startup_handoff.h"

#include <gtest/gtest.h>

namespace {

using duct::app::ApplicationInitialFramePolicy;
using duct::app::FramebufferExtent;
using duct::app::FrameNotPresentedReason;
using duct::app::RenderFrameCompletion;
using duct::app::RenderFrameNoRenderDevice;
using duct::app::RenderFrameNotPresented;
using duct::app::RenderFramePresented;
using duct::app::StartupHandoffAction;
using duct::app::StartupHandoffStateMachine;
using duct::app::StartupReadinessPhase;

[[nodiscard]] auto Presented(std::uint32_t width, std::uint32_t height) -> RenderFrameCompletion {
    return RenderFramePresented{
        .presentedExtent = FramebufferExtent{.width = width, .height = height},
    };
}

TEST(StartupHandoff, ImmediateRequiresCurrentPresentedExtentWithoutPendingResize) {
    StartupHandoffStateMachine state(ApplicationInitialFramePolicy::Immediate);
    const FramebufferExtent framebuffer{.width = 1280, .height = 720};

    auto unavailable = state.ObserveFrame(
        RenderFrameNotPresented{
            .reason = FrameNotPresentedReason::PresentationUnavailableBeforeSubmission,
        },
        framebuffer, false, true, 1);
    ASSERT_TRUE(unavailable.IsOk());
    EXPECT_EQ(unavailable.Unwrap(), StartupHandoffAction::Continue);

    auto oldExtent = state.ObserveFrame(Presented(1024, 768), framebuffer, false, true, 2);
    ASSERT_TRUE(oldExtent.IsOk());
    EXPECT_EQ(oldExtent.Unwrap(), StartupHandoffAction::Continue);

    auto pendingResize = state.ObserveFrame(Presented(1280, 720), framebuffer, true, true, 3);
    ASSERT_TRUE(pendingResize.IsOk());
    EXPECT_EQ(pendingResize.Unwrap(), StartupHandoffAction::Continue);

    auto ready = state.ObserveFrame(Presented(1280, 720), framebuffer, false, true, 4);
    ASSERT_TRUE(ready.IsOk());
    EXPECT_EQ(ready.Unwrap(), StartupHandoffAction::MarkReady);
    EXPECT_EQ(state.Phase(), StartupReadinessPhase::Complete);
    EXPECT_TRUE(state.ObserveFrame(Presented(1280, 720), framebuffer, false, true, 5).IsErr());
}

TEST(StartupHandoff, DeferredRequiresLaterEventPumpVisiblePresentAndStableExtent) {
    StartupHandoffStateMachine state(ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame);
    const FramebufferExtent framebuffer{.width = 1280, .height = 720};

    auto prepared = state.ObserveFrame(Presented(1280, 720), framebuffer, false, false, 1);
    ASSERT_TRUE(prepared.IsOk());
    EXPECT_EQ(prepared.Unwrap(), StartupHandoffAction::ShowWithoutActivation);
    EXPECT_EQ(state.Phase(), StartupReadinessPhase::AwaitingQualifyingPresent);

    ASSERT_TRUE(state.ConfirmShowAccepted(1).IsOk());
    EXPECT_EQ(state.Phase(), StartupReadinessPhase::AwaitingVisiblePresent);

    auto samePump = state.ObserveFrame(Presented(1280, 720), framebuffer, false, true, 1);
    ASSERT_TRUE(samePump.IsOk());
    EXPECT_EQ(samePump.Unwrap(), StartupHandoffAction::Continue);

    auto notVisible = state.ObserveFrame(Presented(1280, 720), framebuffer, false, false, 2);
    ASSERT_TRUE(notVisible.IsOk());
    EXPECT_EQ(notVisible.Unwrap(), StartupHandoffAction::Continue);

    auto extentDrift = state.ObserveFrame(
        Presented(1280, 720), FramebufferExtent{.width = 1440, .height = 900}, false, true, 2);
    ASSERT_TRUE(extentDrift.IsOk());
    EXPECT_EQ(extentDrift.Unwrap(), StartupHandoffAction::Continue);

    auto pendingResize = state.ObserveFrame(
        Presented(1440, 900), FramebufferExtent{.width = 1440, .height = 900}, true, true, 3);
    ASSERT_TRUE(pendingResize.IsOk());
    EXPECT_EQ(pendingResize.Unwrap(), StartupHandoffAction::Continue);

    auto ready = state.ObserveFrame(
        Presented(1440, 900), FramebufferExtent{.width = 1440, .height = 900}, false, true, 3);
    ASSERT_TRUE(ready.IsOk());
    EXPECT_EQ(ready.Unwrap(), StartupHandoffAction::MarkReady);
    EXPECT_EQ(state.Phase(), StartupReadinessPhase::Complete);
}

TEST(StartupHandoff, DeferredNativeRevealRequiresLaterEventPumpVisiblePresent) {
    StartupHandoffStateMachine state(ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame);
    const FramebufferExtent framebuffer{.width = 1280, .height = 720};

    auto nativeReveal = state.ObserveFrame(Presented(1280, 720), framebuffer, false, true, 1);
    ASSERT_TRUE(nativeReveal.IsOk());
    EXPECT_EQ(nativeReveal.Unwrap(), StartupHandoffAction::NativeRevealObserved);
    EXPECT_EQ(state.Phase(), StartupReadinessPhase::AwaitingVisiblePresent);
    EXPECT_TRUE(state.ConfirmShowAccepted(1).IsErr());

    auto samePump = state.ObserveFrame(Presented(1280, 720), framebuffer, false, true, 1);
    ASSERT_TRUE(samePump.IsOk());
    EXPECT_EQ(samePump.Unwrap(), StartupHandoffAction::Continue);

    auto invisible = state.ObserveFrame(Presented(1280, 720), framebuffer, false, false, 2);
    ASSERT_TRUE(invisible.IsOk());
    EXPECT_EQ(invisible.Unwrap(), StartupHandoffAction::Continue);

    auto ready = state.ObserveFrame(Presented(1280, 720), framebuffer, false, true, 2);
    ASSERT_TRUE(ready.IsOk());
    EXPECT_EQ(ready.Unwrap(), StartupHandoffAction::MarkReady);
    EXPECT_EQ(state.Phase(), StartupReadinessPhase::Complete);
}

TEST(StartupHandoff, RejectsInvalidShowConfirmationAndMissingRenderDevice) {
    StartupHandoffStateMachine immediate(ApplicationInitialFramePolicy::Immediate);
    EXPECT_TRUE(immediate.ConfirmShowAccepted(1).IsErr());

    StartupHandoffStateMachine deferred(
        ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame);
    EXPECT_TRUE(deferred.ConfirmShowAccepted(0).IsErr());
    EXPECT_TRUE(deferred
                    .ObserveFrame(RenderFrameNoRenderDevice{},
                                  FramebufferExtent{.width = 1280, .height = 720}, false, false, 1)
                    .IsErr());
}

TEST(StartupHandoff, PreReadyEventAllowListExcludesOrdinaryInput) {
    using duct::app::IsStartupLifecycleEvent;
    using duct::platform::EventType;

    EXPECT_TRUE(IsStartupLifecycleEvent(EventType::Quit));
    EXPECT_TRUE(IsStartupLifecycleEvent(EventType::WindowClose));
    EXPECT_TRUE(IsStartupLifecycleEvent(EventType::WindowFramebufferResize));
    EXPECT_TRUE(IsStartupLifecycleEvent(EventType::WindowDisplayScaleChanged));
    EXPECT_TRUE(IsStartupLifecycleEvent(EventType::WindowRestored));

    EXPECT_FALSE(IsStartupLifecycleEvent(EventType::KeyDown));
    EXPECT_FALSE(IsStartupLifecycleEvent(EventType::MouseMove));
    EXPECT_FALSE(IsStartupLifecycleEvent(EventType::MouseButtonDown));
    EXPECT_FALSE(IsStartupLifecycleEvent(EventType::TextInput));
    EXPECT_FALSE(IsStartupLifecycleEvent(EventType::WindowPointerEnter));
}

} // namespace
