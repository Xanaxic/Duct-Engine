#include "d3d12_device_lost.h"

#include "engine/core/log/log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

constexpr std::size_t kMaxDredBreadcrumbNodes = 32;
constexpr std::size_t kMaxDredAllocationNodes = 32;
constexpr UINT64 kMaxInfoQueueMessages = 32;
constexpr std::size_t kMaxInfoQueueDescriptionBytes = 2048;

[[nodiscard]] auto DredName(const char* ansiName, const wchar_t* wideName) -> std::string {
    if (ansiName != nullptr && ansiName[0] != '\0') {
        return std::string(ansiName);
    }
    if (wideName == nullptr || wideName[0] == L'\0') {
        return "<unnamed>";
    }

    const int required =
        WideCharToMultiByte(CP_UTF8, 0, wideName, -1, nullptr, 0, nullptr, nullptr);
    if (required <= 1) {
        return "<wide-name-conversion-failed>";
    }
    std::string utf8(static_cast<std::size_t>(required), '\0');
    const int converted =
        WideCharToMultiByte(CP_UTF8, 0, wideName, -1, utf8.data(), required, nullptr, nullptr);
    if (converted != required) {
        return "<wide-name-conversion-failed>";
    }
    utf8.pop_back();
    return utf8;
}

[[nodiscard]] auto DredBreadcrumbOperationName(D3D12_AUTO_BREADCRUMB_OP operation) -> std::string {
    switch (operation) {
    case D3D12_AUTO_BREADCRUMB_OP_SETMARKER:
        return "SetMarker";
    case D3D12_AUTO_BREADCRUMB_OP_BEGINEVENT:
        return "BeginEvent";
    case D3D12_AUTO_BREADCRUMB_OP_ENDEVENT:
        return "EndEvent";
    case D3D12_AUTO_BREADCRUMB_OP_DRAWINSTANCED:
        return "DrawInstanced";
    case D3D12_AUTO_BREADCRUMB_OP_DRAWINDEXEDINSTANCED:
        return "DrawIndexedInstanced";
    case D3D12_AUTO_BREADCRUMB_OP_EXECUTEINDIRECT:
        return "ExecuteIndirect";
    case D3D12_AUTO_BREADCRUMB_OP_DISPATCH:
        return "Dispatch";
    case D3D12_AUTO_BREADCRUMB_OP_COPYBUFFERREGION:
        return "CopyBufferRegion";
    case D3D12_AUTO_BREADCRUMB_OP_COPYTEXTUREREGION:
        return "CopyTextureRegion";
    case D3D12_AUTO_BREADCRUMB_OP_COPYRESOURCE:
        return "CopyResource";
    case D3D12_AUTO_BREADCRUMB_OP_COPYTILES:
        return "CopyTiles";
    case D3D12_AUTO_BREADCRUMB_OP_RESOLVESUBRESOURCE:
        return "ResolveSubresource";
    case D3D12_AUTO_BREADCRUMB_OP_CLEARRENDERTARGETVIEW:
        return "ClearRenderTargetView";
    case D3D12_AUTO_BREADCRUMB_OP_CLEARUNORDEREDACCESSVIEW:
        return "ClearUnorderedAccessView";
    case D3D12_AUTO_BREADCRUMB_OP_CLEARDEPTHSTENCILVIEW:
        return "ClearDepthStencilView";
    case D3D12_AUTO_BREADCRUMB_OP_RESOURCEBARRIER:
        return "ResourceBarrier";
    case D3D12_AUTO_BREADCRUMB_OP_EXECUTEBUNDLE:
        return "ExecuteBundle";
    case D3D12_AUTO_BREADCRUMB_OP_PRESENT:
        return "Present";
    case D3D12_AUTO_BREADCRUMB_OP_RESOLVEQUERYDATA:
        return "ResolveQueryData";
    case D3D12_AUTO_BREADCRUMB_OP_BEGINSUBMISSION:
        return "BeginSubmission";
    case D3D12_AUTO_BREADCRUMB_OP_ENDSUBMISSION:
        return "EndSubmission";
    case D3D12_AUTO_BREADCRUMB_OP_WRITEBUFFERIMMEDIATE:
        return "WriteBufferImmediate";
    default:
        return "Operation(" + std::to_string(static_cast<unsigned int>(operation)) + ")";
    }
}

[[nodiscard]] auto DredAllocationTypeName(D3D12_DRED_ALLOCATION_TYPE allocationType)
    -> std::string {
    switch (allocationType) {
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_QUEUE:
        return "CommandQueue";
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_ALLOCATOR:
        return "CommandAllocator";
    case D3D12_DRED_ALLOCATION_TYPE_PIPELINE_STATE:
        return "PipelineState";
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_LIST:
        return "CommandList";
    case D3D12_DRED_ALLOCATION_TYPE_FENCE:
        return "Fence";
    case D3D12_DRED_ALLOCATION_TYPE_DESCRIPTOR_HEAP:
        return "DescriptorHeap";
    case D3D12_DRED_ALLOCATION_TYPE_HEAP:
        return "Heap";
    case D3D12_DRED_ALLOCATION_TYPE_QUERY_HEAP:
        return "QueryHeap";
    case D3D12_DRED_ALLOCATION_TYPE_COMMAND_SIGNATURE:
        return "CommandSignature";
    case D3D12_DRED_ALLOCATION_TYPE_PIPELINE_LIBRARY:
        return "PipelineLibrary";
    case D3D12_DRED_ALLOCATION_TYPE_RESOURCE:
        return "Resource";
    default:
        return "AllocationType(" + std::to_string(static_cast<unsigned int>(allocationType)) + ")";
    }
}

void AppendDredAllocationNodes(std::string& report, std::string_view label,
                               const D3D12_DRED_ALLOCATION_NODE* node) {
    std::size_t count = 0;
    while (node != nullptr && count < kMaxDredAllocationNodes) {
        report += "\n  ";
        report += label;
        report += "[";
        report += std::to_string(count);
        report += "]=";
        report += DredAllocationTypeName(node->AllocationType);
        report += "(";
        report += DredName(node->ObjectNameA, node->ObjectNameW);
        report += ")";
        node = node->pNext;
        ++count;
    }
    if (count == 0) {
        report += "\n  ";
        report += label;
        report += "=none";
    } else if (node != nullptr) {
        report += "\n  ";
        report += label;
        report += "=truncated-after-";
        report += std::to_string(kMaxDredAllocationNodes);
    }
}

[[nodiscard]] auto D3D12MessageSeverityName(D3D12_MESSAGE_SEVERITY severity) -> const char* {
    switch (severity) {
    case D3D12_MESSAGE_SEVERITY_CORRUPTION:
        return "corruption";
    case D3D12_MESSAGE_SEVERITY_ERROR:
        return "error";
    case D3D12_MESSAGE_SEVERITY_WARNING:
        return "warning";
    case D3D12_MESSAGE_SEVERITY_INFO:
        return "info";
    case D3D12_MESSAGE_SEVERITY_MESSAGE:
        return "message";
    default:
        return "unknown";
    }
}

[[nodiscard]] auto CaptureD3D12InfoQueueDiagnostics(ID3D12Device& device) -> std::string {
    ComPtr<ID3D12InfoQueue> infoQueue;
    HRESULT result = device.QueryInterface(IID_PPV_ARGS(infoQueue.GetAddressOf()));
    if (FAILED(result)) {
        return "D3D12 InfoQueue unavailable: " +
               D3D12HResultMessage("ID3D12Device::QueryInterface(ID3D12InfoQueue)", result);
    }

    const UINT64 totalMessages = infoQueue->GetNumStoredMessagesAllowedByRetrievalFilter();
    if (totalMessages == 0U) {
        return "D3D12 InfoQueue messages: none";
    }

    const UINT64 firstMessage =
        totalMessages > kMaxInfoQueueMessages ? totalMessages - kMaxInfoQueueMessages : 0U;
    std::string report = "D3D12 InfoQueue messages: showing ";
    report += std::to_string(totalMessages - firstMessage);
    report += "/";
    report += std::to_string(totalMessages);

    for (UINT64 index = firstMessage; index < totalMessages; ++index) {
        SIZE_T messageBytes = 0;
        result = infoQueue->GetMessage(index, nullptr, &messageBytes);
        if (FAILED(result) || messageBytes == 0U) {
            report += "\n  [";
            report += std::to_string(index);
            report += "] ";
            report += D3D12HResultMessage("ID3D12InfoQueue::GetMessage(size)", result);
            continue;
        }

        const std::size_t storageCount =
            (static_cast<std::size_t>(messageBytes) + sizeof(std::max_align_t) - 1U) /
            sizeof(std::max_align_t);
        std::vector<std::max_align_t> storage(storageCount);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        result = infoQueue->GetMessage(index, message, &messageBytes);
        if (FAILED(result)) {
            report += "\n  [";
            report += std::to_string(index);
            report += "] ";
            report += D3D12HResultMessage("ID3D12InfoQueue::GetMessage", result);
            continue;
        }

        report += "\n  [";
        report += std::to_string(index);
        report += "] severity=";
        report += D3D12MessageSeverityName(message->Severity);
        report += " id=";
        report += std::to_string(static_cast<unsigned int>(message->ID));
        report += " text=";
        if (message->pDescription == nullptr || message->DescriptionByteLength == 0U) {
            report += "<none>";
            continue;
        }

        std::size_t descriptionBytes =
            (std::min)(static_cast<std::size_t>(message->DescriptionByteLength),
                       kMaxInfoQueueDescriptionBytes);
        while (descriptionBytes > 0U && message->pDescription[descriptionBytes - 1U] == '\0') {
            --descriptionBytes;
        }
        report.append(message->pDescription, descriptionBytes);
        if (message->DescriptionByteLength > kMaxInfoQueueDescriptionBytes) {
            report += "...<truncated>";
        }
    }
    return report;
}

} // namespace

auto D3D12HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[176]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
}

auto MakeD3D12Error(const char* operation, HRESULT operationResult, ErrorCode fallbackCode,
                    std::source_location location) -> Error {
    return Error(fallbackCode, D3D12HResultMessage(operation, operationResult),
                 ErrorSubsystem::Rendering,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(operationResult)},
                 location);
}

auto MakeD3D12Win32Error(const char* operation, DWORD nativeError, ErrorCode fallbackCode,
                         std::source_location location) -> Error {
    std::string message = operation != nullptr ? operation : "D3D12 Win32 operation";
    message += " failed (Win32=";
    message += std::to_string(nativeError);
    message += ")";
    return Error(fallbackCode, std::move(message), ErrorSubsystem::Rendering,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(nativeError)},
                 location);
}

auto IsD3D12DeviceRemovedResult(HRESULT result) noexcept -> bool {
    switch (result) {
    case DXGI_ERROR_DEVICE_HUNG:
    case DXGI_ERROR_DEVICE_REMOVED:
    case DXGI_ERROR_DEVICE_RESET:
    case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
        return true;
    default:
        return false;
    }
}

auto FormatD3D12DredAutoBreadcrumbs(const D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT& output)
    -> std::string {
    std::string report;
    const D3D12_AUTO_BREADCRUMB_NODE* node = output.pHeadAutoBreadcrumbNode;
    std::size_t nodeCount = 0;
    while (node != nullptr && nodeCount < kMaxDredBreadcrumbNodes) {
        report += "\n  breadcrumb[";
        report += std::to_string(nodeCount);
        report += "] list=";
        report += DredName(node->pCommandListDebugNameA, node->pCommandListDebugNameW);
        report += " queue=";
        report += DredName(node->pCommandQueueDebugNameA, node->pCommandQueueDebugNameW);
        report += " completed=";

        const UINT32 completed =
            node->pLastBreadcrumbValue != nullptr ? *node->pLastBreadcrumbValue : 0U;
        report += std::to_string(completed);
        report += "/";
        report += std::to_string(node->BreadcrumbCount);
        report += " last=";
        if (completed == 0U || node->BreadcrumbCount == 0U || node->pCommandHistory == nullptr) {
            report += "<none>";
        } else {
            const UINT32 lastIndex = (completed - 1U) % node->BreadcrumbCount;
            report += DredBreadcrumbOperationName(node->pCommandHistory[lastIndex]);
        }
        node = node->pNext;
        ++nodeCount;
    }

    if (nodeCount == 0) {
        return "DRED breadcrumbs: none";
    }

    report.insert(0, "DRED breadcrumbs: " + std::to_string(nodeCount));
    if (node != nullptr) {
        report += "\n  breadcrumbs=truncated-after-";
        report += std::to_string(kMaxDredBreadcrumbNodes);
    }
    return report;
}

auto FormatD3D12DredPageFault(const D3D12_DRED_PAGE_FAULT_OUTPUT& output) -> std::string {
    char virtualAddress[32]{};
    std::snprintf(virtualAddress, sizeof(virtualAddress), "%016llX",
                  static_cast<unsigned long long>(output.PageFaultVA));
    std::string report = "DRED page-fault VA=0x";
    report += virtualAddress;
    AppendDredAllocationNodes(report, "existing", output.pHeadExistingAllocationNode);
    AppendDredAllocationNodes(report, "recently-freed", output.pHeadRecentFreedAllocationNode);
    return report;
}

auto CaptureD3D12DredDiagnostics(ID3D12Device& device) -> std::string {
    ComPtr<ID3D12DeviceRemovedExtendedData> dred;
    HRESULT result = device.QueryInterface(IID_PPV_ARGS(dred.GetAddressOf()));
    if (FAILED(result)) {
        return "DRED unavailable: " +
               D3D12HResultMessage("ID3D12Device::QueryInterface(ID3D12DeviceRemovedExtendedData)",
                                   result);
    }

    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT breadcrumbs{};
    result = dred->GetAutoBreadcrumbsOutput(&breadcrumbs);
    std::string report;
    if (FAILED(result)) {
        report = D3D12HResultMessage("ID3D12DeviceRemovedExtendedData::GetAutoBreadcrumbsOutput",
                                     result);
    } else {
        report = FormatD3D12DredAutoBreadcrumbs(breadcrumbs);
    }

    D3D12_DRED_PAGE_FAULT_OUTPUT pageFault{};
    result = dred->GetPageFaultAllocationOutput(&pageFault);
    report += "\n";
    if (FAILED(result)) {
        report += D3D12HResultMessage(
            "ID3D12DeviceRemovedExtendedData::GetPageFaultAllocationOutput", result);
    } else {
        report += FormatD3D12DredPageFault(pageFault);
    }
    return report;
}

auto D3D12DeviceLostTracker::IsDeviceLost() const noexcept -> bool {
    return observers_.HasDeviceLost();
}

auto D3D12DeviceLostTracker::LostInfo() const noexcept -> const DeviceLostInfo& {
    return observers_.GetDeviceLostInfo();
}

auto D3D12DeviceLostTracker::Register(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    return observers_.Register(std::move(callback));
}

void D3D12DeviceLostTracker::Unregister(DeviceLostObserverId id) noexcept {
    observers_.Unregister(id);
}

void D3D12DeviceLostTracker::RecordDeviceLost(std::string message) {
    if (observers_.HasDeviceLost()) {
        return;
    }
    DUCT_LOG_ERROR(log::Category{"D3D12"}, "%s", message.c_str());
    observers_.NotifyOnce(DeviceLostInfo{
        .error = ErrorCode::DeviceLost,
        .message = std::move(message),
    });
}

auto D3D12DeviceLostTracker::RecordIfDeviceRemoved(const char* operation, HRESULT operationResult,
                                                   ID3D12Device* device) -> bool {
    if (observers_.HasDeviceLost()) {
        return true;
    }

    HRESULT removedReason = S_OK;
    if (device != nullptr) {
        removedReason = device->GetDeviceRemovedReason();
    }

    if (!IsD3D12DeviceRemovedResult(operationResult) && SUCCEEDED(removedReason)) {
        return false;
    }

    std::string message = D3D12HResultMessage(operation, operationResult);
    if (device != nullptr) {
        message += "; ";
        message += D3D12HResultMessage("ID3D12Device::GetDeviceRemovedReason", removedReason);
        message += "\n";
        message += CaptureD3D12InfoQueueDiagnostics(*device);
        message += "\n";
        message += CaptureD3D12DredDiagnostics(*device);
    }
    RecordDeviceLost(std::move(message));
    return true;
}

auto ClassifyD3D12Failure(D3D12DeviceLostTracker& tracker, const char* operation,
                          HRESULT operationResult, ID3D12Device* device) -> ErrorCode {
    const bool deviceRemoved = tracker.RecordIfDeviceRemoved(operation, operationResult, device);
    return deviceRemoved ? ErrorCode::DeviceLost : ErrorCode::BackendFailure;
}

auto MakeD3D12Error(D3D12DeviceLostTracker& tracker, const char* operation, HRESULT operationResult,
                    ID3D12Device* device, ErrorCode fallbackCode, std::source_location location)
    -> Error {
    const ErrorCode classified = ClassifyD3D12Failure(tracker, operation, operationResult, device);
    const ErrorCode code = classified == ErrorCode::DeviceLost ? classified : fallbackCode;
    return MakeD3D12Error(operation, operationResult, code, location);
}

auto HandleD3D12CommandListCloseFailure(
    D3D12DeviceLostTracker& tracker, HRESULT closeResult, ID3D12Device* device,
    const std::function<Result<void>()>& recreateClosedCommandList) -> Result<void> {
    Error closeError =
        MakeD3D12Error(tracker, "ID3D12GraphicsCommandList::Close", closeResult, device);
    if (closeError.Code() == ErrorCode::DeviceLost) {
        return Result<void>::Err(std::move(closeError));
    }

    auto recreateResult = recreateClosedCommandList();
    if (recreateResult.IsErr()) {
        return Result<void>::Err(
            std::move(closeError)
                .WithRelated(std::move(recreateResult)
                                 .TakeError()
                                 .WithContext("while recreating the closed D3D12 command list")));
    }

    return Result<void>::Err(std::move(closeError));
}

auto MakeSubmittedFrameUntrackableError(D3D12DeviceLostTracker& tracker, std::string message,
                                        Error&& cause) -> Error {
    tracker.RecordDeviceLost(message);
    return Error(ErrorCode::DeviceLost, std::move(message), duct::ErrorSubsystem::Rendering)
        .WithRelated(std::move(cause));
}

auto RecordSubmittedFrameFenceSignalFailure(D3D12DeviceLostTracker& tracker, Error&& signalFailure)
    -> Error {
    return MakeSubmittedFrameUntrackableError(
        tracker,
        "D3D12 submitted frame fence signal failed after ExecuteCommandLists; frame lifetime "
        "cannot be tracked safely",
        std::move(signalFailure).WithContext("signaling the submitted D3D12 frame fence"));
}

} // namespace duct::rhi::d3d12
