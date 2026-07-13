#include "d3d12_debug.h"

#include "d3d12_device_lost.h"
#include "engine/core/log/log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <dxgidebug.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <bit>
#include <string>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] auto ConfigureDXGIDebugInfoQueue() -> Result<void> {
    using DXGIGetDebugInterface1Proc = HRESULT(WINAPI*)(UINT, REFIID, void**);
    static_assert(sizeof(DXGIGetDebugInterface1Proc) == sizeof(FARPROC));

    HMODULE dxgiDebug = LoadLibraryA("dxgidebug.dll");
    if (dxgiDebug == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 validation requested but dxgidebug.dll is unavailable",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto freeLibrary = [&]() noexcept { FreeLibrary(dxgiDebug); };

    const FARPROC rawProc = GetProcAddress(dxgiDebug, "DXGIGetDebugInterface1");
    if (rawProc == nullptr) {
        freeLibrary();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "dxgidebug.dll does not export DXGIGetDebugInterface1",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto proc = std::bit_cast<DXGIGetDebugInterface1Proc>(rawProc);

    ComPtr<IDXGIInfoQueue> infoQueue;
    HRESULT result =
        proc(0, __uuidof(IDXGIInfoQueue), reinterpret_cast<void**>(infoQueue.GetAddressOf()));
    if (FAILED(result)) {
        freeLibrary();
        return Result<void>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("DXGIGetDebugInterface1(IDXGIInfoQueue)", result),
            duct::ErrorSubsystem::Rendering);
    }

    result = infoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL,
                                           DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION, TRUE);
    if (FAILED(result)) {
        infoQueue.Reset();
        freeLibrary();
        return Result<void>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("IDXGIInfoQueue::SetBreakOnSeverity(CORRUPTION)", result),
            duct::ErrorSubsystem::Rendering);
    }

    result =
        infoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR, TRUE);
    if (FAILED(result)) {
        infoQueue.Reset();
        freeLibrary();
        return Result<void>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("IDXGIInfoQueue::SetBreakOnSeverity(ERROR)", result),
            duct::ErrorSubsystem::Rendering);
    }

    infoQueue.Reset();
    freeLibrary();
    return Result<void>::Ok();
}

[[nodiscard]] auto ToWideDebugName(const char* name) -> std::wstring {
    std::wstring wide;
    for (const char* cursor = name; cursor != nullptr && *cursor != '\0'; ++cursor) {
        const unsigned char value = static_cast<unsigned char>(*cursor);
        wide.push_back(value < 0x80 ? static_cast<wchar_t>(value) : L'?');
    }
    return wide;
}

} // namespace

auto EnableD3D12DebugLayer(const RHIConfig& config) -> Result<void> {
    if (!config.enableValidation) {
        return Result<void>::Ok();
    }

    ComPtr<ID3D12Debug> debug;
    HRESULT result = D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 D3D12HResultMessage("D3D12GetDebugInterface(ID3D12Debug)", result),
                                 duct::ErrorSubsystem::Rendering);
    }

    debug->EnableDebugLayer();

    auto dxgiDebugResult = ConfigureDXGIDebugInfoQueue();
    if (dxgiDebugResult.IsErr()) {
        return dxgiDebugResult;
    }

    DUCT_LOG_INFO(log::Category{"D3D12"}, "D3D12 debug layer and DXGI InfoQueue enabled");
    return Result<void>::Ok();
}

auto ConfigureD3D12InfoQueue(ID3D12Device& device, const RHIConfig& config) -> Result<void> {
    if (!config.enableValidation) {
        return Result<void>::Ok();
    }

    ComPtr<ID3D12InfoQueue> infoQueue;
    HRESULT result = device.QueryInterface(IID_PPV_ARGS(infoQueue.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("ID3D12Device::QueryInterface(ID3D12InfoQueue)", result),
            duct::ErrorSubsystem::Rendering);
    }

    result = infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
    if (FAILED(result)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("ID3D12InfoQueue::SetBreakOnSeverity(CORRUPTION)", result),
            duct::ErrorSubsystem::Rendering);
    }

    result = infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
    if (FAILED(result)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("ID3D12InfoQueue::SetBreakOnSeverity(ERROR)", result),
            duct::ErrorSubsystem::Rendering);
    }

    return Result<void>::Ok();
}

void SetD3D12ObjectName(ID3D12Object& object, const char* name, bool enableDebugLabels) noexcept {
    if (!enableDebugLabels || name == nullptr || name[0] == '\0') {
        return;
    }

    const std::wstring wideName = ToWideDebugName(name);
    (void)object.SetName(wideName.c_str());
}

} // namespace duct::rhi::d3d12
