#include "engine/rendering/rhi/rhi_device_lost.h"

#include <gtest/gtest.h>
#include <string>

namespace {

TEST(RhiDeviceLost, EmptyObserverIsRejected) {
    duct::rhi::DeviceLostObserverRegistry registry;

    auto result = registry.Register({});

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RhiDeviceLost, ObserversAreNotifiedOnceInRegistrationOrder) {
    duct::rhi::DeviceLostObserverRegistry registry;
    std::string notifications;

    auto first = registry.Register([&notifications](const duct::rhi::DeviceLostInfo& info) {
        notifications += "A:";
        notifications += info.message;
        notifications += ";";
    });
    auto second = registry.Register([&notifications](const duct::rhi::DeviceLostInfo& info) {
        notifications += "B:";
        notifications += info.message;
        notifications += ";";
    });

    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsOk());

    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "lost",
    });
    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "second",
    });

    EXPECT_TRUE(registry.HasDeviceLost());
    EXPECT_EQ(registry.GetDeviceLostInfo().message, "lost");
    EXPECT_EQ(notifications, "A:lost;B:lost;");
}

TEST(RhiDeviceLost, UnregisteredObserverIsNotNotified) {
    duct::rhi::DeviceLostObserverRegistry registry;
    bool called = false;

    auto observer = registry.Register([&called](const duct::rhi::DeviceLostInfo&) {
        called = true;
    });
    ASSERT_TRUE(observer.IsOk());

    registry.Unregister(observer.Unwrap());
    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "lost",
    });

    EXPECT_FALSE(called);
}

TEST(RhiDeviceLost, LateObserverReceivesStoredLostInfoOnce) {
    duct::rhi::DeviceLostObserverRegistry registry;
    std::uint32_t calls = 0;
    std::string message;

    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "lost before registration",
    });

    auto observer = registry.Register([&calls, &message](const duct::rhi::DeviceLostInfo& info) {
        ++calls;
        message = info.message;
    });

    ASSERT_TRUE(observer.IsOk());
    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "ignored",
    });

    EXPECT_EQ(calls, 1u);
    EXPECT_EQ(message, "lost before registration");
}

TEST(RhiDeviceLost, LateObserverCanRegisterNestedObserverWithoutDuplicateNotify) {
    duct::rhi::DeviceLostObserverRegistry registry;
    std::uint32_t firstCalls = 0;
    std::uint32_t nestedCalls = 0;

    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "lost before registration",
    });

    auto first = registry.Register([&registry, &firstCalls, &nestedCalls](
                                       const duct::rhi::DeviceLostInfo&) {
        ++firstCalls;
        auto nested = registry.Register(
            [&nestedCalls](const duct::rhi::DeviceLostInfo&) { ++nestedCalls; });
        ASSERT_TRUE(nested.IsOk());
    });

    ASSERT_TRUE(first.IsOk());
    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "ignored",
    });

    EXPECT_EQ(firstCalls, 1u);
    EXPECT_EQ(nestedCalls, 1u);
}

TEST(RhiDeviceLost, ObserverMayUnregisterDuringNotification) {
    duct::rhi::DeviceLostObserverRegistry registry;
    duct::rhi::DeviceLostObserverId firstId{};
    std::string notifications;

    auto first = registry.Register([&registry, &firstId, &notifications](
                                       const duct::rhi::DeviceLostInfo&) {
        notifications += "A";
        registry.Unregister(firstId);
    });
    auto second = registry.Register([&notifications](const duct::rhi::DeviceLostInfo&) {
        notifications += "B";
    });

    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(second.IsOk());
    firstId = first.Unwrap();

    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "lost",
    });
    registry.NotifyOnce(duct::rhi::DeviceLostInfo{
        .error = duct::ErrorCode::DeviceLost,
        .message = "ignored",
    });

    EXPECT_EQ(notifications, "AB");
}

} // namespace
