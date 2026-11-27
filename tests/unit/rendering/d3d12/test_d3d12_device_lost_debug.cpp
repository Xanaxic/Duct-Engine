#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/d3d12/d3d12_validation_diagnostics.h"

#include <gtest/gtest.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <array>
#include <functional>
#include <string>
#include <string_view>

namespace {

using duct::ErrorCode;
using duct::rhi::DeviceLostInfo;
using duct::rhi::d3d12::ClassifyFailure;
using duct::rhi::d3d12::Device;
using duct::rhi::d3d12::DeviceLostTracker;
using duct::rhi::d3d12::FormatDredAutoBreadcrumbs;
using duct::rhi::d3d12::FormatDredPageFault;
using duct::rhi::d3d12::HandleCommandListCloseFailure;
using duct::rhi::d3d12::IsDeviceRemovedResult;
using duct::rhi::d3d12::MakeError;
using duct::rhi::d3d12::MakeWin32Error;
using duct::rhi::d3d12::RecordSubmittedFenceSignalFailure;
using duct::rhi::d3d12::ToRhiValidationSeverity;

TEST(D3D12Device, UninitializedDeviceFeatureProfileFailsLoudly) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            Device device;
            (void)device.GetFeatureProfile();
        },
        "Device::GetFeatureProfile called before initialization");
}

TEST(D3D12DeviceLost, ClassifiesDeviceRemovedHresults) {
    EXPECT_TRUE(IsDeviceRemovedResult(DXGI_ERROR_DEVICE_HUNG));
    EXPECT_TRUE(IsDeviceRemovedResult(DXGI_ERROR_DEVICE_REMOVED));
    EXPECT_TRUE(IsDeviceRemovedResult(DXGI_ERROR_DEVICE_RESET));
    EXPECT_TRUE(IsDeviceRemovedResult(DXGI_ERROR_DRIVER_INTERNAL_ERROR));
    EXPECT_FALSE(IsDeviceRemovedResult(E_INVALIDARG));
    EXPECT_FALSE(IsDeviceRemovedResult(S_OK));
}

TEST(D3D12DeviceLost, FormatsBoundedDredBreadcrumbAndPageFaultEvidence) {
    const std::array<D3D12_AUTO_BREADCRUMB_OP, 3> history{
        D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER,
        D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED,
        D3D12_AUTO_BREADCRUMB_OP_PRESENT,
    };
    const UINT32 completed = 2;
    D3D12_AUTO_BREADCRUMB_NODE breadcrumb{};
    breadcrumb.pCommandListDebugNameA = "Duct main graphics list";
    breadcrumb.pCommandQueueDebugNameA = "Duct graphics queue";
    breadcrumb.BreadcrumbCount = static_cast<UINT32>(history.size());
    breadcrumb.pLastBreadcrumbValue = &completed;
    breadcrumb.pCommandHistory = history.data();

    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT breadcrumbs{};
    breadcrumbs.pHeadAutoBreadcrumbNode = &breadcrumb;
    const std::string breadcrumbReport = FormatDredAutoBreadcrumbs(breadcrumbs);
    EXPECT_NE(breadcrumbReport.find("DRED breadcrumbs: 1"), std::string::npos);
    EXPECT_NE(breadcrumbReport.find("list=Duct main graphics list"), std::string::npos);
    EXPECT_NE(breadcrumbReport.find("queue=Duct graphics queue"), std::string::npos);
    EXPECT_NE(breadcrumbReport.find("completed=2/3"), std::string::npos);
    EXPECT_NE(breadcrumbReport.find("last=DrawIndexedInstanced"), std::string::npos);

    D3D12_DRED_ALLOCATION_NODE activeAllocation{};
    activeAllocation.ObjectNameA = "Duct active texture";
    activeAllocation.AllocationType = D3D12_DRED_ALLOCATION_TYPE_RESOURCE;
    D3D12_DRED_ALLOCATION_NODE retiredAllocation{};
    retiredAllocation.ObjectNameA = "Duct retired heap";
    retiredAllocation.AllocationType = D3D12_DRED_ALLOCATION_TYPE_HEAP;
    D3D12_DRED_PAGE_FAULT_OUTPUT pageFault{};
    pageFault.PageFaultVA = 0x1234ABCDULL;
    pageFault.pHeadExistingAllocationNode = &activeAllocation;
    pageFault.pHeadRecentFreedAllocationNode = &retiredAllocation;

    const std::string pageFaultReport = FormatDredPageFault(pageFault);
    EXPECT_NE(pageFaultReport.find("DRED page-fault VA=0x000000001234ABCD"), std::string::npos);
    EXPECT_NE(pageFaultReport.find("existing[0]=Resource(Duct active texture)"), std::string::npos);
    EXPECT_NE(pageFaultReport.find("recently-freed[0]=Heap(Duct retired heap)"), std::string::npos);
}

TEST(D3D12DeviceLost, RecordsRemovedResultOnceAndNotifiesObservers) {
    DeviceLostTracker tracker;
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
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();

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
    DeviceLostTracker tracker;
    bool called = false;
    auto observer = tracker.Register([&called](const DeviceLostInfo&) { called = true; });
    ASSERT_TRUE(observer.IsOk()) << observer.GetError().Message();

    EXPECT_FALSE(
        tracker.RecordIfDeviceRemoved("ID3D12Device::CreateRootSignature", E_INVALIDARG, nullptr));
    EXPECT_FALSE(tracker.IsDeviceLost());
    EXPECT_FALSE(called);
}

TEST(D3D12DeviceLost, ClassifiesOperationFailureWithoutInflatingOrdinaryErrors) {
    DeviceLostTracker ordinaryTracker;
    EXPECT_EQ(
        ClassifyFailure(ordinaryTracker, "ID3D12GraphicsCommandList::Reset", E_INVALIDARG, nullptr),
        ErrorCode::BackendFailure);
    EXPECT_FALSE(ordinaryTracker.IsDeviceLost());

    DeviceLostTracker removedTracker;
    EXPECT_EQ(ClassifyFailure(removedTracker, "ID3D12GraphicsCommandList::Reset",
                              DXGI_ERROR_DEVICE_REMOVED, nullptr),
              ErrorCode::DeviceLost);
    EXPECT_TRUE(removedTracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, ClassifiesFenceControlOperationsWithoutInflatingOrdinaryErrors) {
    DeviceLostTracker signalTracker;
    EXPECT_EQ(ClassifyFailure(signalTracker, "ID3D12CommandQueue::Signal", E_INVALIDARG, nullptr),
              ErrorCode::BackendFailure);
    EXPECT_FALSE(signalTracker.IsDeviceLost());

    DeviceLostTracker waitTracker;
    EXPECT_EQ(
        ClassifyFailure(waitTracker, "ID3D12Fence::SetEventOnCompletion", E_INVALIDARG, nullptr),
        ErrorCode::BackendFailure);
    EXPECT_FALSE(waitTracker.IsDeviceLost());

    DeviceLostTracker removedTracker;
    EXPECT_EQ(ClassifyFailure(removedTracker, "ID3D12CommandQueue::Signal",
                              DXGI_ERROR_DEVICE_REMOVED, nullptr),
              ErrorCode::DeviceLost);
    EXPECT_TRUE(removedTracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, CloseFailureAttemptsRecoveryAndReturnsBackendFailureWhenDeviceIsPresent) {
    DeviceLostTracker tracker;
    bool recreateCalled = false;

    auto result =
        HandleCommandListCloseFailure(tracker, E_INVALIDARG, nullptr, [&recreateCalled]() {
            recreateCalled = true;
            return duct::Result<void>::Ok();
        });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_TRUE(recreateCalled);
    EXPECT_FALSE(tracker.IsDeviceLost());
    ASSERT_TRUE(result.GetError().NativeCode().has_value());
    EXPECT_EQ(result.GetError().NativeCode()->domain, duct::NativeErrorDomain::HResult);
    EXPECT_EQ(result.GetError().NativeCode()->value, E_INVALIDARG);
    EXPECT_NE(result.GetError().Message().find("ID3D12GraphicsCommandList::Close"),
              std::string_view::npos);
}

TEST(D3D12DeviceLost, CloseFailureKeepsNativeRootAndRelatesRecreateFailure) {
    DeviceLostTracker tracker;

    auto result = HandleCommandListCloseFailure(tracker, E_INVALIDARG, nullptr, []() {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "recreate failed",
                                       duct::ErrorSubsystem::Rendering);
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::BackendFailure);
    ASSERT_TRUE(result.GetError().NativeCode().has_value());
    EXPECT_EQ(result.GetError().NativeCode()->domain, duct::NativeErrorDomain::HResult);
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Code(), ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Message(), "recreate failed");
    EXPECT_FALSE(tracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, ErrorFactoryPreservesHresultAndFallback) {
    DeviceLostTracker tracker;
    auto error = MakeError(tracker, "ID3D12Device::CreateCommittedResource", E_INVALIDARG, nullptr,
                           ErrorCode::PipelineCreationFailed);

    EXPECT_EQ(error.Code(), ErrorCode::PipelineCreationFailed);
    EXPECT_EQ(error.Subsystem(), duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(error.NativeCode().has_value());
    EXPECT_EQ(error.NativeCode()->domain, duct::NativeErrorDomain::HResult);
    EXPECT_EQ(error.NativeCode()->value, E_INVALIDARG);
    EXPECT_FALSE(tracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, TrackerIndependentErrorFactoryPreservesHresultAndFallback) {
    auto error =
        MakeError("ID3D12Device::CreateCommandQueue", E_INVALIDARG, ErrorCode::InvalidData);

    EXPECT_EQ(error.Code(), ErrorCode::InvalidData);
    EXPECT_EQ(error.Subsystem(), duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(error.NativeCode().has_value());
    EXPECT_EQ(error.NativeCode()->domain, duct::NativeErrorDomain::HResult);
    EXPECT_EQ(error.NativeCode()->value, E_INVALIDARG);
    EXPECT_NE(error.Message().find("ID3D12Device::CreateCommandQueue"), std::string_view::npos);
}

TEST(D3D12DeviceLost, Win32ErrorFactoryPreservesNativeCodeAndFallback) {
    auto error = MakeWin32Error("CreateEventW", ERROR_ACCESS_DENIED, ErrorCode::PlatformFailure);

    EXPECT_EQ(error.Code(), ErrorCode::PlatformFailure);
    EXPECT_EQ(error.Subsystem(), duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(error.NativeCode().has_value());
    EXPECT_EQ(error.NativeCode()->domain, duct::NativeErrorDomain::Win32);
    EXPECT_EQ(error.NativeCode()->value, ERROR_ACCESS_DENIED);
    EXPECT_NE(error.Message().find("CreateEventW"), std::string_view::npos);
}

TEST(D3D12DeviceLost, CloseDeviceRemovedSkipsRecoveryAndMarksDeviceLost) {
    DeviceLostTracker tracker;
    bool recreateCalled = false;

    auto result = HandleCommandListCloseFailure(tracker, DXGI_ERROR_DEVICE_REMOVED, nullptr,
                                                [&recreateCalled]() {
                                                    recreateCalled = true;
                                                    return duct::Result<void>::Ok();
                                                });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::DeviceLost);
    EXPECT_FALSE(recreateCalled);
    EXPECT_TRUE(tracker.IsDeviceLost());
}

TEST(D3D12DeviceLost, SubmittedFrameFenceSignalFailureDrainsBeforeNotifying) {
    DeviceLostTracker tracker;
    std::string notification;
    bool drained = false;
    auto observer = tracker.Register([&](const DeviceLostInfo& info) {
        EXPECT_TRUE(drained);
        notification = info.message;
    });
    ASSERT_TRUE(observer.IsOk()) << observer.GetError().Message();

    auto error = RecordSubmittedFenceSignalFailure(
        tracker,
        duct::Error(
            ErrorCode::BackendFailure,
            "ID3D12CommandQueue::Signal(frame) failed (HRESULT=0x80004005)",
            duct::ErrorSubsystem::Rendering,
            duct::NativeErrorCode{.domain = duct::NativeErrorDomain::HResult, .value = E_FAIL}),
        [&]() {
            EXPECT_FALSE(tracker.IsDeviceLost());
            drained = true;
            return duct::Result<void>::Ok();
        });

    EXPECT_EQ(error.Code(), ErrorCode::DeviceLost);
    EXPECT_NE(error.Message().find("frame lifetime cannot be tracked safely"),
              std::string_view::npos);
    ASSERT_EQ(error.RelatedErrors().size(), 1U);
    ASSERT_TRUE(error.RelatedErrors()[0].NativeCode().has_value());
    EXPECT_EQ(error.RelatedErrors()[0].NativeCode()->domain, duct::NativeErrorDomain::HResult);
    EXPECT_EQ(error.RelatedErrors()[0].NativeCode()->value, E_FAIL);
    EXPECT_TRUE(tracker.IsDeviceLost());
    EXPECT_NE(tracker.LostInfo().message.find("ExecuteCommandLists"), std::string_view::npos);
    EXPECT_EQ(notification, tracker.LostInfo().message);
}

TEST(D3D12Debug, GpuBasedValidationFollowsDebugLayerAndRequest) {
    using duct::rhi::ValidationPolicy;
    using duct::rhi::d3d12::RequestsGpuBasedValidation;
    EXPECT_FALSE(RequestsGpuBasedValidation(ValidationPolicy::Disabled, true));
    EXPECT_FALSE(RequestsGpuBasedValidation(ValidationPolicy::Disabled, false));
    EXPECT_FALSE(RequestsGpuBasedValidation(ValidationPolicy::Optional, false));
    EXPECT_FALSE(RequestsGpuBasedValidation(ValidationPolicy::Required, false));
    EXPECT_TRUE(RequestsGpuBasedValidation(ValidationPolicy::Optional, true));
    EXPECT_TRUE(RequestsGpuBasedValidation(ValidationPolicy::Required, true));
}

TEST(D3D12Debug, MapsOnlyActionableD3D12AndDxgiSeverities) {
    EXPECT_EQ(ToRhiValidationSeverity(D3D12_MESSAGE_SEVERITY_WARNING),
              duct::rhi::ValidationMessageSeverity::Warning);
    EXPECT_EQ(ToRhiValidationSeverity(D3D12_MESSAGE_SEVERITY_ERROR),
              duct::rhi::ValidationMessageSeverity::Error);
    EXPECT_EQ(ToRhiValidationSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION),
              duct::rhi::ValidationMessageSeverity::Corruption);
    EXPECT_FALSE(ToRhiValidationSeverity(D3D12_MESSAGE_SEVERITY_INFO).has_value());
    EXPECT_FALSE(ToRhiValidationSeverity(D3D12_MESSAGE_SEVERITY_MESSAGE).has_value());

    EXPECT_EQ(ToRhiValidationSeverity(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_WARNING),
              duct::rhi::ValidationMessageSeverity::Warning);
    EXPECT_EQ(ToRhiValidationSeverity(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR),
              duct::rhi::ValidationMessageSeverity::Error);
    EXPECT_EQ(ToRhiValidationSeverity(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION),
              duct::rhi::ValidationMessageSeverity::Corruption);
    EXPECT_FALSE(ToRhiValidationSeverity(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_INFO).has_value());
    EXPECT_FALSE(ToRhiValidationSeverity(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_MESSAGE).has_value());
}

} // namespace
