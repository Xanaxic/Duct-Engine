#include "d3d12_handoff_probe.h"

#include "engine/core/error/error_code.h"

#include <dxgidebug.h>
#include <winver.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::startup_handoff_probe {

namespace {

using Microsoft::WRL::ComPtr;

constexpr DXGI_FORMAT kSwapchainFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_SWAP_EFFECT kSwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
constexpr std::uint32_t kBufferCount = 3;
constexpr std::uint32_t kSyncInterval = 1;
constexpr std::uint64_t kInitialSurfaceGeneration = 1;
constexpr DWORD kFenceWaitTimeoutMilliseconds = 10'000;

static_assert(static_cast<std::int32_t>(D3D12_MESSAGE_SEVERITY_CORRUPTION) ==
              static_cast<std::int32_t>(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION));
static_assert(static_cast<std::int32_t>(D3D12_MESSAGE_SEVERITY_ERROR) ==
              static_cast<std::int32_t>(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR));
static_assert(static_cast<std::int32_t>(D3D12_MESSAGE_SEVERITY_WARNING) ==
              static_cast<std::int32_t>(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_WARNING));
static_assert(static_cast<std::int32_t>(D3D12_MESSAGE_SEVERITY_INFO) ==
              static_cast<std::int32_t>(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_INFO));
static_assert(static_cast<std::int32_t>(D3D12_MESSAGE_SEVERITY_MESSAGE) ==
              static_cast<std::int32_t>(DXGI_INFO_QUEUE_MESSAGE_SEVERITY_MESSAGE));

struct ModuleFingerprint final {
    std::string path;
    std::string version;
};

[[nodiscard]] auto MakeD3D12ProbeError(const char* operation, HRESULT result,
                                       ErrorCode code = ErrorCode::BackendFailure) -> Error {
    return Error(code,
                 std::string(operation) + " failed with HRESULT " +
                     std::to_string(static_cast<std::int64_t>(result)),
                 ErrorSubsystem::Rendering,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(result)});
}

[[nodiscard]] auto WideToUtf8(std::wstring_view text) -> Result<std::string> {
    if (text.empty()) {
        return Result<std::string>::Ok({});
    }
    const int required =
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (required <= 0) {
        return Result<std::string>::Err(
            MakeWin32ProbeError("WideCharToMultiByte(adapter name size)", GetLastError()));
    }
    std::string result(static_cast<std::size_t>(required), '\0');
    const int written = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                            static_cast<int>(text.size()), result.data(), required,
                                            nullptr, nullptr);
    if (written != required) {
        return Result<std::string>::Err(
            MakeWin32ProbeError("WideCharToMultiByte(adapter name)", GetLastError()));
    }
    return Result<std::string>::Ok(std::move(result));
}

[[nodiscard]] auto QueryLoadedModuleFingerprint(const wchar_t* moduleName)
    -> Result<ModuleFingerprint> {
    const HMODULE module = GetModuleHandleW(moduleName);
    if (module == nullptr) {
        return Result<ModuleFingerprint>::Err(
            MakeWin32ProbeError("GetModuleHandleW(runtime fingerprint)", GetLastError()));
    }
    std::array<wchar_t, 32'768> pathBuffer{};
    const DWORD pathLength =
        GetModuleFileNameW(module, pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));
    if (pathLength == 0) {
        return Result<ModuleFingerprint>::Err(
            MakeWin32ProbeError("GetModuleFileNameW(runtime fingerprint)", GetLastError()));
    }
    if (pathLength >= pathBuffer.size()) {
        return Result<ModuleFingerprint>::Err(
            ErrorCode::InvalidData, "runtime module path exceeded the Win32 extended-path limit",
            ErrorSubsystem::Platform);
    }

    DWORD ignoredHandle = 0;
    const DWORD versionInfoSize = GetFileVersionInfoSizeW(pathBuffer.data(), &ignoredHandle);
    if (versionInfoSize == 0) {
        return Result<ModuleFingerprint>::Err(
            MakeWin32ProbeError("GetFileVersionInfoSizeW(runtime fingerprint)", GetLastError()));
    }
    std::vector<std::byte> versionInfo(versionInfoSize);
    if (!GetFileVersionInfoW(pathBuffer.data(), 0, versionInfoSize, versionInfo.data())) {
        return Result<ModuleFingerprint>::Err(
            MakeWin32ProbeError("GetFileVersionInfoW(runtime fingerprint)", GetLastError()));
    }
    VS_FIXEDFILEINFO* fixedInfo = nullptr;
    UINT fixedInfoSize = 0;
    if (!VerQueryValueW(versionInfo.data(), L"\\", reinterpret_cast<void**>(&fixedInfo),
                        &fixedInfoSize)) {
        return Result<ModuleFingerprint>::Err(
            ErrorCode::InvalidData, "runtime module version resource has no fixed-info root",
            ErrorSubsystem::Platform);
    }
    if (fixedInfo == nullptr || fixedInfoSize < sizeof(VS_FIXEDFILEINFO) ||
        fixedInfo->dwSignature != VS_FFI_SIGNATURE) {
        return Result<ModuleFingerprint>::Err(
            ErrorCode::InvalidData, "runtime module has no valid VS_FIXEDFILEINFO version record",
            ErrorSubsystem::Platform);
    }
    auto pathResult = WideToUtf8(std::wstring_view{pathBuffer.data(), pathLength});
    if (pathResult.IsErr()) {
        return Result<ModuleFingerprint>::Err(std::move(pathResult).TakeError());
    }
    return Result<ModuleFingerprint>::Ok(ModuleFingerprint{
        .path = std::move(pathResult).Unwrap(),
        .version = std::to_string(HIWORD(fixedInfo->dwFileVersionMS)) + "." +
                   std::to_string(LOWORD(fixedInfo->dwFileVersionMS)) + "." +
                   std::to_string(HIWORD(fixedInfo->dwFileVersionLS)) + "." +
                   std::to_string(LOWORD(fixedInfo->dwFileVersionLS)),
    });
}

[[nodiscard]] auto SelectHardwareAdapter(IDXGIFactory6& factory) -> Result<ComPtr<IDXGIAdapter1>> {
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT enumerateResult = factory.EnumAdapterByGpuPreference(
            index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(adapter.GetAddressOf()));
        if (enumerateResult == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(enumerateResult)) {
            return Result<ComPtr<IDXGIAdapter1>>::Err(
                MakeD3D12ProbeError("IDXGIFactory6::EnumAdapterByGpuPreference", enumerateResult));
        }

        DXGI_ADAPTER_DESC1 description{};
        const HRESULT descriptionResult = adapter->GetDesc1(&description);
        if (FAILED(descriptionResult)) {
            return Result<ComPtr<IDXGIAdapter1>>::Err(
                MakeD3D12ProbeError("IDXGIAdapter1::GetDesc1", descriptionResult));
        }
        if ((description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) {
            continue;
        }
        if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                        __uuidof(ID3D12Device), nullptr))) {
            return Result<ComPtr<IDXGIAdapter1>>::Ok(std::move(adapter));
        }
    }
    return Result<ComPtr<IDXGIAdapter1>>::Err(
        ErrorCode::BackendFailure, "no hardware DXGI adapter supports D3D12 feature level 11_0",
        ErrorSubsystem::Rendering);
}

[[nodiscard]] auto QueryMaximumFeatureLevel(ID3D12Device& device) -> Result<D3D_FEATURE_LEVEL> {
    constexpr std::array<D3D_FEATURE_LEVEL, 5> kRequestedLevels = {
        D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D12_FEATURE_DATA_FEATURE_LEVELS levels{};
    levels.NumFeatureLevels = static_cast<UINT>(kRequestedLevels.size());
    levels.pFeatureLevelsRequested = kRequestedLevels.data();
    const HRESULT result =
        device.CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels));
    if (FAILED(result)) {
        return Result<D3D_FEATURE_LEVEL>::Err(
            MakeD3D12ProbeError("ID3D12Device::CheckFeatureSupport(feature levels)", result));
    }
    return Result<D3D_FEATURE_LEVEL>::Ok(levels.MaxSupportedFeatureLevel);
}

[[nodiscard]] auto WaitForFence(ID3D12Fence& fence, std::uint64_t value, HANDLE eventHandle)
    -> Result<void> {
    if (fence.GetCompletedValue() >= value) {
        return Result<void>::Ok();
    }
    const HRESULT result = fence.SetEventOnCompletion(value, eventHandle);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12ProbeError("ID3D12Fence::SetEventOnCompletion", result));
    }
    const DWORD waitResult = WaitForSingleObject(eventHandle, kFenceWaitTimeoutMilliseconds);
    if (waitResult == WAIT_FAILED) {
        return Result<void>::Err(
            MakeWin32ProbeError("WaitForSingleObject(D3D12 fence)", GetLastError()));
    }
    if (waitResult != WAIT_OBJECT_0) {
        return Result<void>::Err(ErrorCode::BackendFailure,
                                 "D3D12 fence did not complete within the 10-second probe timeout",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto TrimMessage(const char* description, std::size_t length) -> std::string {
    if (description == nullptr || length == 0) {
        return {};
    }
    while (length > 0 && description[length - 1] == '\0') {
        --length;
    }
    return std::string(description, length);
}

} // namespace

struct D3D12HandoffProbe::State final {
    HWND window = nullptr;
    ComPtr<IDXGIFactory6> factory;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12InfoQueue> d3d12InfoQueue;
    ComPtr<IDXGIInfoQueue> dxgiInfoQueue;
    ComPtr<ID3D12CommandQueue> commandQueue;
    ComPtr<IDXGISwapChain3> swapchain;
    ComPtr<ID3D12DescriptorHeap> rtvHeap;
    std::vector<ComPtr<ID3D12Resource>> renderTargets;
    ComPtr<ID3D12CommandAllocator> commandAllocator;
    ComPtr<ID3D12GraphicsCommandList> commandList;
    ComPtr<ID3D12Fence> fence;
    HANDLE fenceEvent = nullptr;
    std::uint32_t rtvDescriptorSize = 0;
    std::uint32_t currentBackBufferIndex = 0;
    std::uint64_t nextFenceValue = 1;
    std::uint64_t surfaceGeneration = kInitialSurfaceGeneration;
    PixelExtent extent;
    D3D12EnvironmentSnapshot environment;

    ~State() {
        if (commandQueue != nullptr && fence != nullptr && fenceEvent != nullptr) {
            const std::uint64_t value = nextFenceValue++;
            if (SUCCEEDED(commandQueue->Signal(fence.Get(), value))) {
                (void)WaitForFence(*fence.Get(), value, fenceEvent);
            }
        }
        if (fenceEvent != nullptr) {
            CloseHandle(fenceEvent);
            fenceEvent = nullptr;
        }
    }
};

D3D12HandoffProbe::D3D12HandoffProbe(std::unique_ptr<State> state) : state_(std::move(state)) {}

D3D12HandoffProbe::D3D12HandoffProbe(D3D12HandoffProbe&&) noexcept = default;

auto D3D12HandoffProbe::operator=(D3D12HandoffProbe&&) noexcept -> D3D12HandoffProbe& = default;

D3D12HandoffProbe::~D3D12HandoffProbe() = default;

auto D3D12HandoffProbe::Create(HWND window, PixelExtent requestedExtent, bool enableValidation)
    -> Result<D3D12HandoffProbe> {
    if (window == nullptr || !IsWindow(window) || requestedExtent.width == 0 ||
        requestedExtent.height == 0) {
        return Result<D3D12HandoffProbe>::Err(
            ErrorCode::InvalidData,
            "D3D12 handoff probe requires a valid HWND and non-zero requested extent",
            ErrorSubsystem::Rendering);
    }

    auto state = std::make_unique<State>();
    state->window = window;
    state->extent = requestedExtent;

    if (enableValidation) {
        ComPtr<ID3D12Debug> debug;
        HRESULT result = D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()));
        if (FAILED(result)) {
            return Result<D3D12HandoffProbe>::Err(
                MakeD3D12ProbeError("D3D12GetDebugInterface", result));
        }
        debug->EnableDebugLayer();
    }

    const UINT factoryFlags = enableValidation ? DXGI_CREATE_FACTORY_DEBUG : 0;
    HRESULT result = CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(state->factory.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(MakeD3D12ProbeError("CreateDXGIFactory2", result));
    }
    auto adapterResult = SelectHardwareAdapter(*state->factory.Get());
    if (adapterResult.IsErr()) {
        return Result<D3D12HandoffProbe>::Err(std::move(adapterResult).TakeError());
    }
    state->adapter = std::move(adapterResult).Unwrap();

    result = D3D12CreateDevice(state->adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                               IID_PPV_ARGS(state->device.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(MakeD3D12ProbeError("D3D12CreateDevice", result));
    }

    if (enableValidation) {
        result = state->device.As(&state->d3d12InfoQueue);
        if (FAILED(result)) {
            return Result<D3D12HandoffProbe>::Err(
                MakeD3D12ProbeError("ID3D12Device::QueryInterface(ID3D12InfoQueue)", result));
        }
        state->d3d12InfoQueue->ClearStoredMessages();
        result = DXGIGetDebugInterface1(0, IID_PPV_ARGS(state->dxgiInfoQueue.GetAddressOf()));
        if (FAILED(result)) {
            return Result<D3D12HandoffProbe>::Err(
                MakeD3D12ProbeError("DXGIGetDebugInterface1", result));
        }
        state->dxgiInfoQueue->ClearStoredMessages(DXGI_DEBUG_ALL);
    }

    D3D12_COMMAND_QUEUE_DESC queueDescription{};
    queueDescription.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDescription.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    queueDescription.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
    result = state->device->CreateCommandQueue(&queueDescription,
                                               IID_PPV_ARGS(state->commandQueue.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("ID3D12Device::CreateCommandQueue", result));
    }

    DXGI_SWAP_CHAIN_DESC1 swapchainDescription{};
    swapchainDescription.Width = requestedExtent.width;
    swapchainDescription.Height = requestedExtent.height;
    swapchainDescription.Format = kSwapchainFormat;
    swapchainDescription.SampleDesc.Count = 1;
    swapchainDescription.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swapchainDescription.BufferCount = kBufferCount;
    swapchainDescription.Scaling = DXGI_SCALING_STRETCH;
    swapchainDescription.SwapEffect = kSwapEffect;
    swapchainDescription.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    swapchainDescription.Flags = 0;

    ComPtr<IDXGISwapChain1> swapchain1;
    result = state->factory->CreateSwapChainForHwnd(state->commandQueue.Get(), window,
                                                    &swapchainDescription, nullptr, nullptr,
                                                    swapchain1.GetAddressOf());
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(MakeD3D12ProbeError(
            "IDXGIFactory2::CreateSwapChainForHwnd", result, ErrorCode::SwapchainCreationFailed));
    }
    result = swapchain1.As(&state->swapchain);
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("IDXGISwapChain1::QueryInterface(IDXGISwapChain3)", result,
                                ErrorCode::SwapchainCreationFailed));
    }
    result = state->factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER);
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("IDXGIFactory::MakeWindowAssociation", result));
    }

    DXGI_SWAP_CHAIN_DESC1 actualSwapchainDescription{};
    result = state->swapchain->GetDesc1(&actualSwapchainDescription);
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("IDXGISwapChain1::GetDesc1", result));
    }
    const bool expectedSwapchain =
        actualSwapchainDescription.Width == requestedExtent.width &&
        actualSwapchainDescription.Height == requestedExtent.height &&
        actualSwapchainDescription.Format == kSwapchainFormat &&
        actualSwapchainDescription.SampleDesc.Count == 1 &&
        actualSwapchainDescription.SampleDesc.Quality == 0 &&
        (actualSwapchainDescription.BufferUsage & DXGI_USAGE_RENDER_TARGET_OUTPUT) != 0 &&
        actualSwapchainDescription.BufferCount == kBufferCount &&
        actualSwapchainDescription.Scaling == DXGI_SCALING_STRETCH &&
        actualSwapchainDescription.SwapEffect == kSwapEffect &&
        actualSwapchainDescription.AlphaMode == DXGI_ALPHA_MODE_UNSPECIFIED &&
        actualSwapchainDescription.Flags == 0;
    if (!expectedSwapchain) {
        return Result<D3D12HandoffProbe>::Err(
            ErrorCode::InvalidState,
            "DXGI created a swapchain that does not match the requested handoff invariants",
            ErrorSubsystem::Rendering);
    }
    state->extent = PixelExtent{.width = actualSwapchainDescription.Width,
                                .height = actualSwapchainDescription.Height};

    D3D12_DESCRIPTOR_HEAP_DESC rtvDescription{};
    rtvDescription.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDescription.NumDescriptors = kBufferCount;
    result = state->device->CreateDescriptorHeap(&rtvDescription,
                                                 IID_PPV_ARGS(state->rtvHeap.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("ID3D12Device::CreateDescriptorHeap(RTV)", result));
    }
    state->rtvDescriptorSize =
        state->device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    state->renderTargets.resize(kBufferCount);
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = state->rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (std::uint32_t index = 0; index < kBufferCount; ++index) {
        result = state->swapchain->GetBuffer(
            index, IID_PPV_ARGS(state->renderTargets[index].GetAddressOf()));
        if (FAILED(result)) {
            return Result<D3D12HandoffProbe>::Err(MakeD3D12ProbeError(
                "IDXGISwapChain::GetBuffer", result, ErrorCode::SwapchainCreationFailed));
        }
        state->device->CreateRenderTargetView(state->renderTargets[index].Get(), nullptr,
                                              rtvHandle);
        rtvHandle.ptr += state->rtvDescriptorSize;
    }
    state->currentBackBufferIndex = state->swapchain->GetCurrentBackBufferIndex();

    result = state->device->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(state->commandAllocator.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("ID3D12Device::CreateCommandAllocator", result));
    }
    result = state->device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                              state->commandAllocator.Get(), nullptr,
                                              IID_PPV_ARGS(state->commandList.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("ID3D12Device::CreateCommandList", result));
    }
    result = state->commandList->Close();
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("ID3D12GraphicsCommandList::Close(initial)", result));
    }
    result = state->device->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                        IID_PPV_ARGS(state->fence.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("ID3D12Device::CreateFence", result));
    }
    state->fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (state->fenceEvent == nullptr) {
        return Result<D3D12HandoffProbe>::Err(
            MakeWin32ProbeError("CreateEventW(D3D12 fence)", GetLastError()));
    }

    DXGI_ADAPTER_DESC1 adapterDescription{};
    result = state->adapter->GetDesc1(&adapterDescription);
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("IDXGIAdapter1::GetDesc1(environment)", result));
    }
    const std::size_t descriptionLength =
        std::char_traits<wchar_t>::length(adapterDescription.Description);
    auto adapterName =
        WideToUtf8(std::wstring_view{adapterDescription.Description, descriptionLength});
    if (adapterName.IsErr()) {
        return Result<D3D12HandoffProbe>::Err(std::move(adapterName).TakeError());
    }
    LARGE_INTEGER driverVersion{};
    result = state->adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driverVersion);
    if (FAILED(result)) {
        return Result<D3D12HandoffProbe>::Err(
            MakeD3D12ProbeError("IDXGIAdapter::CheckInterfaceSupport", result));
    }
    auto featureLevel = QueryMaximumFeatureLevel(*state->device.Get());
    if (featureLevel.IsErr()) {
        return Result<D3D12HandoffProbe>::Err(std::move(featureLevel).TakeError());
    }
    auto d3d12Runtime = QueryLoadedModuleFingerprint(L"d3d12.dll");
    if (d3d12Runtime.IsErr()) {
        return Result<D3D12HandoffProbe>::Err(std::move(d3d12Runtime).TakeError());
    }
    auto dxgiRuntime = QueryLoadedModuleFingerprint(L"dxgi.dll");
    if (dxgiRuntime.IsErr()) {
        return Result<D3D12HandoffProbe>::Err(std::move(dxgiRuntime).TakeError());
    }
    ModuleFingerprint d3d12RuntimeFingerprint = std::move(d3d12Runtime).Unwrap();
    ModuleFingerprint dxgiRuntimeFingerprint = std::move(dxgiRuntime).Unwrap();
    BOOL tearingSupported = FALSE;
    ComPtr<IDXGIFactory5> factory5;
    if (SUCCEEDED(state->factory.As(&factory5))) {
        const HRESULT tearingResult = factory5->CheckFeatureSupport(
            DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearingSupported, sizeof(tearingSupported));
        if (FAILED(tearingResult)) {
            tearingSupported = FALSE;
        }
    }
    state->environment = D3D12EnvironmentSnapshot{
        .adapterName = std::move(adapterName).Unwrap(),
        .d3d12RuntimePath = std::move(d3d12RuntimeFingerprint.path),
        .d3d12RuntimeVersion = std::move(d3d12RuntimeFingerprint.version),
        .dxgiRuntimePath = std::move(dxgiRuntimeFingerprint.path),
        .dxgiRuntimeVersion = std::move(dxgiRuntimeFingerprint.version),
        .vendorId = adapterDescription.VendorId,
        .deviceId = adapterDescription.DeviceId,
        .subsystemId = adapterDescription.SubSysId,
        .revision = adapterDescription.Revision,
        .dedicatedVideoMemory = static_cast<std::uint64_t>(adapterDescription.DedicatedVideoMemory),
        .dedicatedSystemMemory =
            static_cast<std::uint64_t>(adapterDescription.DedicatedSystemMemory),
        .sharedSystemMemory = static_cast<std::uint64_t>(adapterDescription.SharedSystemMemory),
        .adapterLuidHigh = adapterDescription.AdapterLuid.HighPart,
        .adapterLuidLow = adapterDescription.AdapterLuid.LowPart,
        .driverVersionHigh = static_cast<std::uint32_t>(driverVersion.HighPart),
        .driverVersionLow = driverVersion.LowPart,
        .requestedFeatureLevel = D3D_FEATURE_LEVEL_11_0,
        .maximumFeatureLevel = featureLevel.Unwrap(),
        .swapchainFormat = actualSwapchainDescription.Format,
        .swapEffect = actualSwapchainDescription.SwapEffect,
        .swapchainFlags = actualSwapchainDescription.Flags,
        .bufferCount = actualSwapchainDescription.BufferCount,
        .syncInterval = kSyncInterval,
        .tearingSupported = tearingSupported == TRUE,
        .debugLayerEnabled = enableValidation,
        .dxgiFactoryDebugEnabled = enableValidation,
    };
    return Result<D3D12HandoffProbe>::Ok(D3D12HandoffProbe{std::move(state)});
}

auto D3D12HandoffProbe::PresentClearFrame(const std::array<float, 4>& color)
    -> Result<D3D12PresentObservation> {
    if (state_ == nullptr) {
        return Result<D3D12PresentObservation>::Err(ErrorCode::NotInitialized,
                                                    "D3D12 handoff probe is not initialized",
                                                    ErrorSubsystem::Rendering);
    }
    if (state_->currentBackBufferIndex >= state_->renderTargets.size()) {
        return Result<D3D12PresentObservation>::Err(
            ErrorCode::InvalidState, "D3D12 current backbuffer index is outside the RTV set",
            ErrorSubsystem::Rendering);
    }

    HRESULT result = state_->commandAllocator->Reset();
    if (FAILED(result)) {
        return Result<D3D12PresentObservation>::Err(
            MakeD3D12ProbeError("ID3D12CommandAllocator::Reset", result));
    }
    result = state_->commandList->Reset(state_->commandAllocator.Get(), nullptr);
    if (FAILED(result)) {
        return Result<D3D12PresentObservation>::Err(
            MakeD3D12ProbeError("ID3D12GraphicsCommandList::Reset", result));
    }

    ID3D12Resource* backbuffer = state_->renderTargets[state_->currentBackBufferIndex].Get();
    D3D12_RESOURCE_BARRIER toRenderTarget{};
    toRenderTarget.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toRenderTarget.Transition.pResource = backbuffer;
    toRenderTarget.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    toRenderTarget.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    toRenderTarget.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    state_->commandList->ResourceBarrier(1, &toRenderTarget);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = state_->rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += static_cast<SIZE_T>(state_->currentBackBufferIndex) *
                     static_cast<SIZE_T>(state_->rtvDescriptorSize);
    state_->commandList->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);
    state_->commandList->ClearRenderTargetView(rtvHandle, color.data(), 0, nullptr);

    D3D12_RESOURCE_BARRIER toPresent = toRenderTarget;
    toPresent.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    toPresent.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    state_->commandList->ResourceBarrier(1, &toPresent);
    result = state_->commandList->Close();
    if (FAILED(result)) {
        return Result<D3D12PresentObservation>::Err(
            MakeD3D12ProbeError("ID3D12GraphicsCommandList::Close", result));
    }

    ID3D12CommandList* commandLists[] = {state_->commandList.Get()};
    state_->commandQueue->ExecuteCommandLists(1, commandLists);
    const std::uint64_t fenceValue = state_->nextFenceValue++;
    result = state_->commandQueue->Signal(state_->fence.Get(), fenceValue);
    if (FAILED(result)) {
        return Result<D3D12PresentObservation>::Err(
            MakeD3D12ProbeError("ID3D12CommandQueue::Signal", result));
    }

    D3D12PresentObservation observation{
        .presentResult = E_FAIL,
        .backBufferIndexBefore = state_->currentBackBufferIndex,
        .backBufferIndexAfter = state_->currentBackBufferIndex,
        .fenceValue = fenceValue,
        .targetExtent = state_->extent,
        .windowIdentity = WindowIdentity(),
        .swapchainIdentity = SwapchainIdentity(),
        .surfaceGeneration = SurfaceGeneration(),
    };
    observation.presentResult = state_->swapchain->Present(kSyncInterval, 0);
    auto waitResult = WaitForFence(*state_->fence.Get(), fenceValue, state_->fenceEvent);
    if (waitResult.IsErr()) {
        return Result<D3D12PresentObservation>::Err(std::move(waitResult).TakeError());
    }

    const std::uint32_t observedBackBufferIndex = state_->swapchain->GetCurrentBackBufferIndex();
    observation.backBufferIndexAfter = observedBackBufferIndex;
    if (observation.presentResult == S_OK) {
        observation.disposition = D3D12PresentDisposition::Presented;
        state_->currentBackBufferIndex = observedBackBufferIndex;
    } else if (observation.presentResult == DXGI_STATUS_OCCLUDED) {
        observation.disposition = D3D12PresentDisposition::NotPresentedOccluded;
    } else if (observation.presentResult == DXGI_ERROR_WAS_STILL_DRAWING) {
        observation.disposition = D3D12PresentDisposition::NotPresentedStillDrawing;
    } else if (SUCCEEDED(observation.presentResult)) {
        observation.disposition = D3D12PresentDisposition::UnknownSuccess;
    } else {
        observation.disposition = D3D12PresentDisposition::Failed;
    }
    return Result<D3D12PresentObservation>::Ok(observation);
}

auto D3D12HandoffProbe::Environment() const noexcept -> const D3D12EnvironmentSnapshot& {
    return state_->environment;
}

auto D3D12HandoffProbe::Extent() const noexcept -> PixelExtent {
    return state_->extent;
}

auto D3D12HandoffProbe::WindowIdentity() const noexcept -> std::uint64_t {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(state_->window));
}

auto D3D12HandoffProbe::SwapchainIdentity() const noexcept -> std::uint64_t {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(state_->swapchain.Get()));
}

auto D3D12HandoffProbe::SurfaceGeneration() const noexcept -> std::uint64_t {
    return state_->surfaceGeneration;
}

auto D3D12HandoffProbe::CopyDebugMessages() const -> Result<std::vector<D3D12DebugMessage>> {
    if (state_ == nullptr) {
        return Result<std::vector<D3D12DebugMessage>>::Err(ErrorCode::NotInitialized,
                                                           "D3D12 handoff probe is not initialized",
                                                           ErrorSubsystem::Rendering);
    }

    std::vector<D3D12DebugMessage> messages;
    if (state_->d3d12InfoQueue != nullptr) {
        const UINT64 count = state_->d3d12InfoQueue->GetNumStoredMessagesAllowedByRetrievalFilter();
        for (UINT64 index = 0; index < count; ++index) {
            SIZE_T messageLength = 0;
            HRESULT result = state_->d3d12InfoQueue->GetMessage(index, nullptr, &messageLength);
            if (FAILED(result)) {
                return Result<std::vector<D3D12DebugMessage>>::Err(
                    MakeD3D12ProbeError("ID3D12InfoQueue::GetMessage(size)", result));
            }
            std::vector<std::byte> storage(messageLength);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            result = state_->d3d12InfoQueue->GetMessage(index, message, &messageLength);
            if (FAILED(result)) {
                return Result<std::vector<D3D12DebugMessage>>::Err(
                    MakeD3D12ProbeError("ID3D12InfoQueue::GetMessage(data)", result));
            }
            messages.push_back(D3D12DebugMessage{
                .source = "d3d12",
                .category = static_cast<std::int32_t>(message->Category),
                .severity = static_cast<std::int32_t>(message->Severity),
                .id = static_cast<std::int32_t>(message->ID),
                .description = TrimMessage(message->pDescription, message->DescriptionByteLength),
            });
        }
    }
    if (state_->dxgiInfoQueue != nullptr) {
        const UINT64 count = state_->dxgiInfoQueue->GetNumStoredMessages(DXGI_DEBUG_ALL);
        for (UINT64 index = 0; index < count; ++index) {
            SIZE_T messageLength = 0;
            HRESULT result =
                state_->dxgiInfoQueue->GetMessage(DXGI_DEBUG_ALL, index, nullptr, &messageLength);
            if (FAILED(result)) {
                return Result<std::vector<D3D12DebugMessage>>::Err(
                    MakeD3D12ProbeError("IDXGIInfoQueue::GetMessage(size)", result));
            }
            std::vector<std::byte> storage(messageLength);
            auto* message = reinterpret_cast<DXGI_INFO_QUEUE_MESSAGE*>(storage.data());
            result =
                state_->dxgiInfoQueue->GetMessage(DXGI_DEBUG_ALL, index, message, &messageLength);
            if (FAILED(result)) {
                return Result<std::vector<D3D12DebugMessage>>::Err(
                    MakeD3D12ProbeError("IDXGIInfoQueue::GetMessage(data)", result));
            }
            messages.push_back(D3D12DebugMessage{
                .source = "dxgi",
                .category = static_cast<std::int32_t>(message->Category),
                .severity = static_cast<std::int32_t>(message->Severity),
                .id = static_cast<std::int32_t>(message->ID),
                .description = TrimMessage(message->pDescription, message->DescriptionByteLength),
            });
        }
    }
    return Result<std::vector<D3D12DebugMessage>>::Ok(std::move(messages));
}

auto D3D12PresentDispositionName(D3D12PresentDisposition disposition) noexcept -> const char* {
    switch (disposition) {
    case D3D12PresentDisposition::Presented:
        return "presented";
    case D3D12PresentDisposition::NotPresentedOccluded:
        return "not-presented-occluded";
    case D3D12PresentDisposition::NotPresentedStillDrawing:
        return "not-presented-still-drawing";
    case D3D12PresentDisposition::UnknownSuccess:
        return "unknown-success-fail-closed";
    case D3D12PresentDisposition::Failed:
        return "failed";
    }
    return "unknown";
}

auto D3D12FeatureLevelName(D3D_FEATURE_LEVEL level) noexcept -> const char* {
    switch (level) {
    case D3D_FEATURE_LEVEL_11_0:
        return "11_0";
    case D3D_FEATURE_LEVEL_11_1:
        return "11_1";
    case D3D_FEATURE_LEVEL_12_0:
        return "12_0";
    case D3D_FEATURE_LEVEL_12_1:
        return "12_1";
    case D3D_FEATURE_LEVEL_12_2:
        return "12_2";
    default:
        return "unknown";
    }
}

auto DxgiSwapEffectName(DXGI_SWAP_EFFECT effect) noexcept -> const char* {
    switch (effect) {
    case DXGI_SWAP_EFFECT_DISCARD:
        return "discard";
    case DXGI_SWAP_EFFECT_SEQUENTIAL:
        return "sequential";
    case DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL:
        return "flip-sequential";
    case DXGI_SWAP_EFFECT_FLIP_DISCARD:
        return "flip-discard";
    default:
        return "unknown";
    }
}

auto DxgiFormatName(DXGI_FORMAT format) noexcept -> const char* {
    return format == DXGI_FORMAT_R8G8B8A8_UNORM ? "R8G8B8A8_UNORM" : "unknown";
}

auto D3D12MessageSeverityName(std::int32_t severity) noexcept -> const char* {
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

} // namespace duct::startup_handoff_probe
