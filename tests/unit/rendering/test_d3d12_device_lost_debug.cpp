#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"

#include <gtest/gtest.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <functional>
#include <string>
#include <string_view>

namespace {

using duct::ErrorCode;
using duct::rhi::Backend;
using duct::rhi::DeviceLostInfo;
using duct::rhi::RHIConfig;
using duct::rhi::d3d12::ClassifyD3D12Failure;
using duct::rhi::d3d12::D3D12Device;
using duct::rhi::d3d12::D3D12DeviceLostTracker;
using duct::rhi::d3d12::EnableD3D12DebugLayer;
using duct::rhi::d3d12::HandleD3D12CommandListCloseFailure;
using duct::rhi::d3d12::IsD3D12DeviceRemovedResult;
using duct::rhi::d3d12::RecordSubmittedFrameFenceSignalFailure;

TEST(D3D12Device, FallbackFeatureProfileAdvertisesResourceDrawPublicCapabilities) {
    D3D12Device device;

    const auto& profile = device.GetFeatureProfile();
    EXPECT_EQ(profile.backend, Backend::D3D12);
    EXPECT_EQ(profile.maxPushConstantBytes, 128u);
    EXPECT_EQ(profile.maxBindGroups, 8u);
    EXPECT_FALSE(profile.supportsSeparateTextureSampler);
    EXPECT_TRUE(profile.supportsCombinedImageSampler);
    EXPECT_FALSE(profile.supportsAccelerationStructures);
    EXPECT_FALSE(profile.supportsMemoryBudget);
}

TEST(D3D12DeviceLost, ClassifiesDeviceRemovedHresults) {
    EXPECT_TRUE(IsD3D12DeviceRemovedResult(DXGI_ERROR_DEVICE_HUNG));
    EXPECT_TRUE(IsD3D12DeviceRemovedResult(DXGI_ERROR_DEVICE_REMOVED));
    EXPECT_TRUE(IsD3D12DeviceRemovedResult(DXGI_ERROR_DEVICE_RESET));
    EXPECT_TRUE(IsD3D12DeviceRemovedResult(DXGI_ERROR_DRIVER_INTERNAL_ERROR));
    EXPECT_FALSE(IsD3D12DeviceRemovedResult(E_INVALIDARG));
    EXPECT_FALSE(IsD3D12DeviceRemovedResult(S_OK));
}

TEST(D3D12DeviceLost, RecordsRemovedResultOnceAndNotifiesObservers) {
    D3D12DeviceLostTracker tracker;
    std::string notifications;

    auto first = tracker.Register([&notifications](const DeviceLostInfo& info) {
        notifications += "A:";
        notifications += info.message;
        notifications += ";";
    });
    auto second = tracker.Register([&notifications](const DeviceLostInfo& info) {
        notifications += "B:";
        notifications += info.message;
        notifications += ";";
    });
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    ASSERT_TRUE(second.IsOk()) << second.GetMessage();

    EXPECT_TRUE(tracker.RecordIfDeviceRemoved("IDXGISwapChain::Present", DXGI_ERROR_DEVICE_REMOVED,
                                              nullptr));
    EXPECT_TRUE(tracker.IsDeviceLost());
    EXPECT_NE(tracker.LostInfo().message.find("IDXGISwapChain::Present"), std::string_view::npos);
    EXPECT_NE(tracker.LostInfo().message.find("0x887A0005"), std::string_view::npos);
    EXPECT_NE(notifications.find("A:IDXGISwapChain::Present"), std::string::npos);
    EXPECT_NE(notifications.find("B:IDXGISwapChain::Present"), std::string::npos);

    const std::string firstMessage = tracker.LostInfo().message;
    EXPECT_TRUE(tracker.RecordIfDeviceRemoved("ID3D12Fence::SetEventOnCompletion",
                                              DXGI_ERROR_DEVICE_HUNG, nullptr));
    EXPECT_EQ(tracker.LostInfo().message, firstMessage);
}

TEST(D3D12DeviceLost, OrdinaryFailureDoesNotSetLostState) {
    D3D12DeviceLostTracker tracker;
    bool called = false;
    auto observer = tracker.Register([&called](const DeviceLostInfo&) { called = true; });
    ASSERT_TRUE(observer.IsOk()) << observer.GetMessage();

    EXPECT_FALSE(
        tracker.RecordIfDeviceRemoved("ID3D12Device::CreateRootSignature", E_INVALIDARG, nullptr));
    EXPECT_FALSE(tracker.IsDeviceLost());
    EXPECT_FALSE(called);
}

TEST(D3D12DeviceLost, ClassifiesOperationFailureWithoutInflatingOrdinaryErrors) {
    D3D12DeviceLostTracker ordinaryTracker;
    EXPECT_EQ(ClassifyD3D12Failure(ordinaryTracker, "ID3D12GraphicsCommandList::Reset",
                                   E_INVALIDARG, nullptr),
              ErrorCode::InvalidData);
    EXPECT_FALSE(ordinaryTracker.IsDeviceLost());

    D3D12DeviceLostTracker removedTracker;
    EXPECT_EQ(ClassifyD3D12Failure(removedTracker, "ID3D12GraphicsCommandList::Reset",
                                   DXGI_ERROR_DEVICE_REMOVED, nullptr),
              ErrorCode::DeviceLost);
    EXPECT_TRUE(removedTracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, ClassifiesFenceControlOperationsWithoutInflatingOrdinaryErrors) {
    D3D12DeviceLostTracker signalTracker;
    EXPECT_EQ(
        ClassifyD3D12Failure(signalTracker, "ID3D12CommandQueue::Signal", E_INVALIDARG, nullptr),
        ErrorCode::InvalidData);
    EXPECT_FALSE(signalTracker.IsDeviceLost());

    D3D12DeviceLostTracker waitTracker;
    EXPECT_EQ(ClassifyD3D12Failure(waitTracker, "ID3D12Fence::SetEventOnCompletion", E_INVALIDARG,
                                   nullptr),
              ErrorCode::InvalidData);
    EXPECT_FALSE(waitTracker.IsDeviceLost());

    D3D12DeviceLostTracker removedTracker;
    EXPECT_EQ(ClassifyD3D12Failure(removedTracker, "ID3D12CommandQueue::Signal",
                                   DXGI_ERROR_DEVICE_REMOVED, nullptr),
              ErrorCode::DeviceLost);
    EXPECT_TRUE(removedTracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, CloseFailureAttemptsRecoveryAndReturnsInvalidDataWhenDeviceIsPresent) {
    D3D12DeviceLostTracker tracker;
    bool recreateCalled = false;

    auto result =
        HandleD3D12CommandListCloseFailure(tracker, E_INVALIDARG, nullptr, [&recreateCalled]() {
            recreateCalled = true;
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_TRUE(recreateCalled);
    EXPECT_FALSE(tracker.IsDeviceLost());
    EXPECT_NE(result.GetMessage().find("ID3D12GraphicsCommandList::Close"), std::string_view::npos);
}

TEST(D3D12DeviceLost, CloseFailurePropagatesRecreateFailureMessage) {
    D3D12DeviceLostTracker tracker;

    auto result = HandleD3D12CommandListCloseFailure(tracker, E_INVALIDARG, nullptr, []() {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "recreate failed");
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("command list recreation failed"), std::string_view::npos);
    EXPECT_NE(result.GetMessage().find("recreate failed"), std::string_view::npos);
    EXPECT_FALSE(tracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, CloseDeviceRemovedSkipsRecoveryAndMarksDeviceLost) {
    D3D12DeviceLostTracker tracker;
    bool recreateCalled = false;

    auto result = HandleD3D12CommandListCloseFailure(tracker, DXGI_ERROR_DEVICE_REMOVED, nullptr,
                                                     [&recreateCalled]() {
                                                         recreateCalled = true;
                                                         return duct::Result<void>::Ok();
                                                     });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::DeviceLost);
    EXPECT_FALSE(recreateCalled);
    EXPECT_TRUE(tracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, SubmittedFrameFenceSignalFailurePoisonsDevice) {
    D3D12DeviceLostTracker tracker;
    std::string notification;
    auto observer = tracker.Register(
        [&notification](const DeviceLostInfo& info) { notification = info.message; });
    ASSERT_TRUE(observer.IsOk()) << observer.GetMessage();

    auto result = RecordSubmittedFrameFenceSignalFailure(
        tracker, "ID3D12CommandQueue::Signal(frame) failed (HRESULT=0x80004005)");

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::DeviceLost);
    EXPECT_NE(result.GetMessage().find("frame lifetime cannot be tracked safely"),
              std::string_view::npos);
    EXPECT_TRUE(tracker.IsDeviceLost());
    EXPECT_NE(tracker.LostInfo().message.find("ExecuteCommandLists"), std::string_view::npos);
    EXPECT_NE(tracker.LostInfo().message.find("0x80004005"), std::string_view::npos);
    EXPECT_EQ(notification, tracker.LostInfo().message);
}

TEST(D3D12Debug, ValidationDisabledDoesNotRequireDebugLayer) {
    RHIConfig config;
    config.enableValidation = false;

    auto result = EnableD3D12DebugLayer(config);
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(D3D12Debug, ValidationEnabledReportsMissingDebugComponentsExplicitly) {
    RHIConfig config;
    config.enableValidation = true;

    auto result = EnableD3D12DebugLayer(config);
    if (result.IsErr()) {
        EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
        EXPECT_TRUE(result.GetMessage().find("D3D12GetDebugInterface") != std::string_view::npos ||
                    result.GetMessage().find("dxgidebug.dll") != std::string_view::npos ||
                    result.GetMessage().find("DXGIGetDebugInterface1") != std::string_view::npos ||
                    result.GetMessage().find("InfoQueue") != std::string_view::npos);
    }
}

} // namespace
