#include "d3d12_multi_window_probe.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"

#include <Windows.h>
#include <d3d12.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <winver.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace duct::multi_window_probe {

namespace {

using Microsoft::WRL::ComPtr;

constexpr DXGI_FORMAT kSwapchainFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_SWAP_EFFECT kSwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
constexpr std::uint32_t kBufferCount = 3;
constexpr std::uint32_t kMaximumTargets = 4;
constexpr DWORD kWaitTimeoutMilliseconds = 10'000;
constexpr UINT kSwapchainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
constexpr std::int32_t kExpectedLiveDeviceMessageId =
    static_cast<std::int32_t>(D3D12_MESSAGE_ID_LIVE_DEVICE);

struct D3D12Environment final {
    std::string adapterName;
    std::string d3d12RuntimePath;
    std::string d3d12RuntimeVersion;
    std::string dxgiRuntimePath;
    std::string dxgiRuntimeVersion;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t subsystemId = 0;
    std::uint32_t revision = 0;
    std::uint64_t dedicatedVideoMemory = 0;
    std::uint64_t sharedSystemMemory = 0;
    std::uint32_t driverVersionHigh = 0;
    std::uint32_t driverVersionLow = 0;
    D3D_FEATURE_LEVEL maximumFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    bool tearingSupported = false;
    bool validationEnabled = false;
};

struct ModuleFingerprint final {
    std::string path;
    std::string version;
};

[[nodiscard]] auto MakeD3D12Error(const char* operation, HRESULT result,
                                  ErrorCode code = ErrorCode::BackendFailure) -> Error {
    return Error(code,
                 std::string(operation) + " failed with HRESULT " +
                     Hex(static_cast<std::int64_t>(result)),
                 ErrorSubsystem::Rendering,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(result)});
}

[[nodiscard]] auto MakeWin32Error(const char* operation, DWORD errorCode) -> Error {
    return Error(ErrorCode::PlatformFailure,
                 std::string(operation) + " failed with Win32 error " + std::to_string(errorCode),
                 ErrorSubsystem::Platform,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(errorCode)});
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
            MakeWin32Error("WideCharToMultiByte(size)", GetLastError()));
    }
    std::string value(static_cast<std::size_t>(required), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), value.data(), required, nullptr,
                            nullptr) != required) {
        return Result<std::string>::Err(
            MakeWin32Error("WideCharToMultiByte(data)", GetLastError()));
    }
    return Result<std::string>::Ok(std::move(value));
}

[[nodiscard]] auto QueryLoadedModuleFingerprint(const wchar_t* moduleName)
    -> Result<ModuleFingerprint> {
    const HMODULE module = GetModuleHandleW(moduleName);
    if (module == nullptr) {
        return Result<ModuleFingerprint>::Err(
            MakeWin32Error("GetModuleHandleW(runtime fingerprint)", GetLastError()));
    }
    std::array<wchar_t, 32768> pathBuffer{};
    const DWORD length =
        GetModuleFileNameW(module, pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));
    if (length == 0 || length >= pathBuffer.size()) {
        return Result<ModuleFingerprint>::Err(ErrorCode::PlatformFailure,
                                              "failed to resolve runtime module path",
                                              ErrorSubsystem::Platform);
    }
    DWORD ignored = 0;
    const DWORD versionSize = GetFileVersionInfoSizeW(pathBuffer.data(), &ignored);
    if (versionSize == 0) {
        return Result<ModuleFingerprint>::Err(
            MakeWin32Error("GetFileVersionInfoSizeW", GetLastError()));
    }
    std::vector<std::byte> versionData(versionSize);
    if (!GetFileVersionInfoW(pathBuffer.data(), 0, versionSize, versionData.data())) {
        return Result<ModuleFingerprint>::Err(
            MakeWin32Error("GetFileVersionInfoW", GetLastError()));
    }
    VS_FIXEDFILEINFO* fixedInfo = nullptr;
    UINT fixedInfoSize = 0;
    if (!VerQueryValueW(versionData.data(), L"\\", reinterpret_cast<void**>(&fixedInfo),
                        &fixedInfoSize) ||
        fixedInfo == nullptr || fixedInfoSize < sizeof(VS_FIXEDFILEINFO) ||
        fixedInfo->dwSignature != VS_FFI_SIGNATURE) {
        return Result<ModuleFingerprint>::Err(ErrorCode::InvalidData,
                                              "runtime module has no valid fixed version record",
                                              ErrorSubsystem::Platform);
    }
    auto path = WideToUtf8({pathBuffer.data(), length});
    if (path.IsErr()) {
        return Result<ModuleFingerprint>::Err(std::move(path).TakeError());
    }
    return Result<ModuleFingerprint>::Ok(ModuleFingerprint{
        .path = std::move(path).Unwrap(),
        .version = std::to_string(HIWORD(fixedInfo->dwFileVersionMS)) + "." +
                   std::to_string(LOWORD(fixedInfo->dwFileVersionMS)) + "." +
                   std::to_string(HIWORD(fixedInfo->dwFileVersionLS)) + "." +
                   std::to_string(LOWORD(fixedInfo->dwFileVersionLS)),
    });
}

[[nodiscard]] auto SelectHardwareAdapter(IDXGIFactory6& factory) -> Result<ComPtr<IDXGIAdapter1>> {
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT result = factory.EnumAdapterByGpuPreference(
            index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(adapter.GetAddressOf()));
        if (result == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        if (FAILED(result)) {
            return Result<ComPtr<IDXGIAdapter1>>::Err(
                MakeD3D12Error("IDXGIFactory6::EnumAdapterByGpuPreference", result));
        }
        DXGI_ADAPTER_DESC1 description{};
        const HRESULT descriptionResult = adapter->GetDesc1(&description);
        if (FAILED(descriptionResult)) {
            return Result<ComPtr<IDXGIAdapter1>>::Err(
                MakeD3D12Error("IDXGIAdapter1::GetDesc1", descriptionResult));
        }
        if ((description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 &&
            SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
                                        __uuidof(ID3D12Device), nullptr))) {
            return Result<ComPtr<IDXGIAdapter1>>::Ok(std::move(adapter));
        }
    }
    return Result<ComPtr<IDXGIAdapter1>>::Err(
        ErrorCode::BackendFailure, "no hardware adapter supports D3D12 feature level 11_0",
        ErrorSubsystem::Rendering);
}

[[nodiscard]] auto QueryMaximumFeatureLevel(ID3D12Device& device) -> Result<D3D_FEATURE_LEVEL> {
    constexpr std::array<D3D_FEATURE_LEVEL, 5> kLevels = {
        D3D_FEATURE_LEVEL_12_2, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D12_FEATURE_DATA_FEATURE_LEVELS levels{};
    levels.NumFeatureLevels = static_cast<UINT>(kLevels.size());
    levels.pFeatureLevelsRequested = kLevels.data();
    const HRESULT result =
        device.CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels));
    if (FAILED(result)) {
        return Result<D3D_FEATURE_LEVEL>::Err(
            MakeD3D12Error("ID3D12Device::CheckFeatureSupport(feature levels)", result));
    }
    return Result<D3D_FEATURE_LEVEL>::Ok(levels.MaxSupportedFeatureLevel);
}

[[nodiscard]] auto FeatureLevelName(D3D_FEATURE_LEVEL level) noexcept -> const char* {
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

[[nodiscard]] auto HresultName(HRESULT result) -> std::string {
    if (result == S_OK) {
        return "S_OK";
    }
    if (result == DXGI_STATUS_OCCLUDED) {
        return "DXGI_STATUS_OCCLUDED";
    }
    if (result == DXGI_ERROR_WAS_STILL_DRAWING) {
        return "DXGI_ERROR_WAS_STILL_DRAWING";
    }
    return Hex(static_cast<std::int64_t>(result));
}

[[nodiscard]] auto SeverityName(std::int32_t severity) noexcept -> const char* {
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

[[nodiscard]] auto TrimMessage(const char* description, std::size_t length) -> std::string {
    if (description == nullptr) {
        return {};
    }
    while (length > 0 && description[length - 1] == '\0') {
        --length;
    }
    return std::string(description, length);
}

[[nodiscard]] auto IsExpectedLiveDeviceReport(std::int32_t messageId,
                                              const std::string& description) noexcept -> bool {
    return messageId == kExpectedLiveDeviceMessageId &&
           description.starts_with("Live ID3D12Device at ") &&
           description.find(", Refcount: ") != std::string::npos;
}

class D3D12MultiWindowProbe final : public ProbePresentationBackend {
  public:
    [[nodiscard]] static auto Create(std::span<ProbeWindow> windows, bool enableValidation)
        -> Result<std::unique_ptr<ProbePresentationBackend>>;

    ~D3D12MultiWindowProbe() override;

    [[nodiscard]] auto PresentFrame(std::uint64_t frameIndex, std::span<const bool> eligibleTargets,
                                    bool injectLastFollowerUnavailable)
        -> Result<BatchFrameObservation> override;
    [[nodiscard]] auto ResizeTarget(std::uint32_t targetIndex, PixelExtent extent)
        -> Result<RetirementObservation> override;
    [[nodiscard]] auto ReleaseTarget(std::uint32_t targetIndex)
        -> Result<RetirementObservation> override;
    [[nodiscard]] auto AddTarget(std::uint32_t targetIndex, ProbeWindow& window)
        -> Result<void> override;
    [[nodiscard]] auto RecordRetirementCapabilityEvidence(ProbeEvidence& evidence)
        -> Result<void> override;
    [[nodiscard]] auto FinalizeForValidation() -> Result<void> override;
    [[nodiscard]] auto RecordEnvironment(ProbeEvidence& evidence) const -> Result<void> override;
    [[nodiscard]] auto WriteDebugArtifacts(ProbeEvidence& evidence) const -> Result<void> override;
    [[nodiscard]] auto CapabilityDecision() const -> std::string override;
    [[nodiscard]] auto ValidationIssueCount() const noexcept -> std::uint32_t override;

  private:
    struct Target final {
        HWND window = nullptr;
        ComPtr<IDXGISwapChain3> swapchain;
        ComPtr<IDXGISwapChain2> swapchain2;
        std::array<ComPtr<ID3D12Resource>, kBufferCount> buffers;
        HANDLE latencyWaitableObject = nullptr;
        PixelExtent extent;
        bool hasPresented = false;
        bool wsiCompletionObserved = false;
    };

    D3D12MultiWindowProbe() = default;

    [[nodiscard]] auto Initialize(bool enableValidation) -> Result<void>;
    [[nodiscard]] auto CreateTarget(std::uint32_t targetIndex, ProbeWindow& window) -> Result<void>;
    [[nodiscard]] auto CreateTargetViews(std::uint32_t targetIndex) -> Result<void>;
    [[nodiscard]] auto SignalAndWaitForGpu() -> Result<std::chrono::nanoseconds>;
    [[nodiscard]] auto WaitForWsi(Target& target) -> Result<std::chrono::nanoseconds>;
    void DestroyTarget(std::uint32_t targetIndex) noexcept;

    ComPtr<IDXGIFactory6> factory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12InfoQueue> d3d12InfoQueue_;
    ComPtr<IDXGIInfoQueue> dxgiInfoQueue_;
    ComPtr<ID3D12CommandQueue> commandQueue_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12CommandAllocator> commandAllocator_;
    ComPtr<ID3D12GraphicsCommandList> commandList_;
    ComPtr<ID3D12Fence> fence_;
    HANDLE fenceEvent_ = nullptr;
    std::uint64_t nextFenceValue_ = 1;
    std::uint32_t descriptorSize_ = 0;
    std::array<std::optional<Target>, kMaximumTargets> targets_;
    D3D12Environment environment_;
};

auto D3D12MultiWindowProbe::Initialize(bool enableValidation) -> Result<void> {
    if (enableValidation) {
        ComPtr<ID3D12Debug> debug;
        const HRESULT debugResult = D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()));
        if (FAILED(debugResult)) {
            return Result<void>::Err(MakeD3D12Error("D3D12GetDebugInterface", debugResult));
        }
        debug->EnableDebugLayer();
    }

    const UINT factoryFlags = enableValidation ? DXGI_CREATE_FACTORY_DEBUG : 0;
    HRESULT result = CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(factory_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("CreateDXGIFactory2", result));
    }
    auto adapter = SelectHardwareAdapter(*factory_.Get());
    if (adapter.IsErr()) {
        return Result<void>::Err(std::move(adapter).TakeError());
    }
    adapter_ = std::move(adapter).Unwrap();
    result = D3D12CreateDevice(adapter_.Get(), D3D_FEATURE_LEVEL_11_0,
                               IID_PPV_ARGS(device_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("D3D12CreateDevice", result));
    }

    if (enableValidation) {
        result = device_.As(&d3d12InfoQueue_);
        if (FAILED(result)) {
            return Result<void>::Err(
                MakeD3D12Error("ID3D12Device::QueryInterface(ID3D12InfoQueue)", result));
        }
        result = DXGIGetDebugInterface1(0, IID_PPV_ARGS(dxgiInfoQueue_.GetAddressOf()));
        if (FAILED(result)) {
            return Result<void>::Err(MakeD3D12Error("DXGIGetDebugInterface1", result));
        }
        d3d12InfoQueue_->ClearStoredMessages();
        dxgiInfoQueue_->ClearStoredMessages(DXGI_DEBUG_ALL);
    }

    D3D12_COMMAND_QUEUE_DESC queueDescription{};
    queueDescription.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    result =
        device_->CreateCommandQueue(&queueDescription, IID_PPV_ARGS(commandQueue_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("ID3D12Device::CreateCommandQueue", result));
    }

    D3D12_DESCRIPTOR_HEAP_DESC heapDescription{};
    heapDescription.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heapDescription.NumDescriptors = kMaximumTargets * kBufferCount;
    result = device_->CreateDescriptorHeap(&heapDescription, IID_PPV_ARGS(rtvHeap_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("ID3D12Device::CreateDescriptorHeap(RTV)", result));
    }
    descriptorSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    result = device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                             IID_PPV_ARGS(commandAllocator_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("ID3D12Device::CreateCommandAllocator", result));
    }
    result = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, commandAllocator_.Get(),
                                        nullptr, IID_PPV_ARGS(commandList_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("ID3D12Device::CreateCommandList", result));
    }
    result = commandList_->Close();
    if (FAILED(result)) {
        return Result<void>::Err(
            MakeD3D12Error("ID3D12GraphicsCommandList::Close(initial)", result));
    }
    result = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("ID3D12Device::CreateFence", result));
    }
    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (fenceEvent_ == nullptr) {
        return Result<void>::Err(MakeWin32Error("CreateEventW(D3D12 fence)", GetLastError()));
    }

    DXGI_ADAPTER_DESC1 description{};
    result = adapter_->GetDesc1(&description);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("IDXGIAdapter1::GetDesc1", result));
    }
    const std::size_t nameLength = std::char_traits<wchar_t>::length(description.Description);
    auto adapterName = WideToUtf8({description.Description, nameLength});
    if (adapterName.IsErr()) {
        return Result<void>::Err(std::move(adapterName).TakeError());
    }
    LARGE_INTEGER driverVersion{};
    result = adapter_->CheckInterfaceSupport(__uuidof(IDXGIDevice), &driverVersion);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("IDXGIAdapter::CheckInterfaceSupport", result));
    }
    auto maximumFeatureLevel = QueryMaximumFeatureLevel(*device_.Get());
    if (maximumFeatureLevel.IsErr()) {
        return Result<void>::Err(std::move(maximumFeatureLevel).TakeError());
    }
    auto d3d12Runtime = QueryLoadedModuleFingerprint(L"d3d12.dll");
    if (d3d12Runtime.IsErr()) {
        return Result<void>::Err(std::move(d3d12Runtime).TakeError());
    }
    auto dxgiRuntime = QueryLoadedModuleFingerprint(L"dxgi.dll");
    if (dxgiRuntime.IsErr()) {
        return Result<void>::Err(std::move(dxgiRuntime).TakeError());
    }
    BOOL tearingSupported = FALSE;
    ComPtr<IDXGIFactory5> factory5;
    result = factory_.As(&factory5);
    if (FAILED(result)) {
        return Result<void>::Err(
            MakeD3D12Error("IDXGIFactory6::QueryInterface(IDXGIFactory5)", result));
    }
    result = factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearingSupported,
                                           sizeof(tearingSupported));
    if (FAILED(result)) {
        return Result<void>::Err(
            MakeD3D12Error("IDXGIFactory5::CheckFeatureSupport(allow tearing)", result));
    }
    environment_ = D3D12Environment{
        .adapterName = std::move(adapterName).Unwrap(),
        .d3d12RuntimePath = std::move(d3d12Runtime.Unwrap().path),
        .d3d12RuntimeVersion = std::move(d3d12Runtime.Unwrap().version),
        .dxgiRuntimePath = std::move(dxgiRuntime.Unwrap().path),
        .dxgiRuntimeVersion = std::move(dxgiRuntime.Unwrap().version),
        .vendorId = description.VendorId,
        .deviceId = description.DeviceId,
        .subsystemId = description.SubSysId,
        .revision = description.Revision,
        .dedicatedVideoMemory = static_cast<std::uint64_t>(description.DedicatedVideoMemory),
        .sharedSystemMemory = static_cast<std::uint64_t>(description.SharedSystemMemory),
        .driverVersionHigh = static_cast<std::uint32_t>(driverVersion.HighPart),
        .driverVersionLow = driverVersion.LowPart,
        .maximumFeatureLevel = maximumFeatureLevel.Unwrap(),
        .tearingSupported = tearingSupported == TRUE,
        .validationEnabled = enableValidation,
    };
    return Result<void>::Ok();
}

auto D3D12MultiWindowProbe::Create(std::span<ProbeWindow> windows, bool enableValidation)
    -> Result<std::unique_ptr<ProbePresentationBackend>> {
    if (windows.empty() || windows.size() > kMaximumTargets) {
        return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
            ErrorCode::InvalidData, "D3D12 probe requires between one and four windows",
            ErrorSubsystem::Rendering);
    }
    auto probe = std::unique_ptr<D3D12MultiWindowProbe>(new D3D12MultiWindowProbe());
    auto initialized = probe->Initialize(enableValidation);
    if (initialized.IsErr()) {
        return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
            std::move(initialized).TakeError());
    }
    for (std::uint32_t index = 0; index < windows.size(); ++index) {
        auto target = probe->CreateTarget(index, windows[index]);
        if (target.IsErr()) {
            return Result<std::unique_ptr<ProbePresentationBackend>>::Err(
                std::move(target).TakeError());
        }
    }
    return Result<std::unique_ptr<ProbePresentationBackend>>::Ok(std::move(probe));
}

D3D12MultiWindowProbe::~D3D12MultiWindowProbe() {
    if (commandQueue_ != nullptr && fence_ != nullptr && fenceEvent_ != nullptr) {
        (void)SignalAndWaitForGpu();
    }
    for (std::uint32_t index = 0; index < targets_.size(); ++index) {
        if (targets_[index].has_value()) {
            (void)WaitForWsi(*targets_[index]);
        }
        DestroyTarget(index);
    }
    if (fenceEvent_ != nullptr) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
}

auto D3D12MultiWindowProbe::CreateTarget(std::uint32_t targetIndex, ProbeWindow& window)
    -> Result<void> {
    if (targetIndex >= targets_.size() || targets_[targetIndex].has_value()) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "D3D12 target slot is invalid or already occupied",
                                 ErrorSubsystem::Rendering);
    }
    auto nativeWindow = window.NativeWindow();
    if (nativeWindow.IsErr()) {
        return Result<void>::Err(std::move(nativeWindow).TakeError());
    }
    auto extent = window.PixelSize();
    if (extent.IsErr()) {
        return Result<void>::Err(std::move(extent).TakeError());
    }

    targets_[targetIndex].emplace();
    Target& target = *targets_[targetIndex];
    target.window = nativeWindow.Unwrap();
    target.extent = extent.Unwrap();

    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Width = target.extent.width;
    description.Height = target.extent.height;
    description.Format = kSwapchainFormat;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = kBufferCount;
    description.Scaling = DXGI_SCALING_STRETCH;
    description.SwapEffect = kSwapEffect;
    description.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    description.Flags = kSwapchainFlags;

    ComPtr<IDXGISwapChain1> swapchain1;
    HRESULT result =
        factory_->CreateSwapChainForHwnd(commandQueue_.Get(), target.window, &description, nullptr,
                                         nullptr, swapchain1.GetAddressOf());
    if (FAILED(result)) {
        DestroyTarget(targetIndex);
        return Result<void>::Err(MakeD3D12Error("IDXGIFactory2::CreateSwapChainForHwnd", result,
                                                ErrorCode::SwapchainCreationFailed));
    }
    result = swapchain1.As(&target.swapchain);
    if (FAILED(result)) {
        DestroyTarget(targetIndex);
        return Result<void>::Err(MakeD3D12Error("Query IDXGISwapChain3", result));
    }
    result = swapchain1.As(&target.swapchain2);
    if (FAILED(result)) {
        DestroyTarget(targetIndex);
        return Result<void>::Err(MakeD3D12Error("Query IDXGISwapChain2", result));
    }
    result = target.swapchain2->SetMaximumFrameLatency(1);
    if (FAILED(result)) {
        DestroyTarget(targetIndex);
        return Result<void>::Err(MakeD3D12Error("IDXGISwapChain2::SetMaximumFrameLatency", result));
    }
    target.latencyWaitableObject = target.swapchain2->GetFrameLatencyWaitableObject();
    if (target.latencyWaitableObject == nullptr) {
        const DWORD errorCode = GetLastError();
        DestroyTarget(targetIndex);
        return Result<void>::Err(
            MakeWin32Error("IDXGISwapChain2::GetFrameLatencyWaitableObject", errorCode));
    }
    result = factory_->MakeWindowAssociation(target.window, DXGI_MWA_NO_ALT_ENTER);
    if (FAILED(result)) {
        DestroyTarget(targetIndex);
        return Result<void>::Err(MakeD3D12Error("IDXGIFactory::MakeWindowAssociation", result));
    }
    auto views = CreateTargetViews(targetIndex);
    if (views.IsErr()) {
        DestroyTarget(targetIndex);
        return views;
    }
    return Result<void>::Ok();
}

auto D3D12MultiWindowProbe::CreateTargetViews(std::uint32_t targetIndex) -> Result<void> {
    Target& target = *targets_[targetIndex];
    D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(targetIndex * kBufferCount) * descriptorSize_;
    for (std::uint32_t bufferIndex = 0; bufferIndex < kBufferCount; ++bufferIndex) {
        const HRESULT result = target.swapchain->GetBuffer(
            bufferIndex, IID_PPV_ARGS(target.buffers[bufferIndex].GetAddressOf()));
        if (FAILED(result)) {
            return Result<void>::Err(MakeD3D12Error("IDXGISwapChain::GetBuffer", result,
                                                    ErrorCode::SwapchainCreationFailed));
        }
        device_->CreateRenderTargetView(target.buffers[bufferIndex].Get(), nullptr, handle);
        handle.ptr += descriptorSize_;
    }
    return Result<void>::Ok();
}

auto D3D12MultiWindowProbe::SignalAndWaitForGpu() -> Result<std::chrono::nanoseconds> {
    const auto start = std::chrono::steady_clock::now();
    const std::uint64_t value = nextFenceValue_++;
    const HRESULT signalResult = commandQueue_->Signal(fence_.Get(), value);
    if (FAILED(signalResult)) {
        return Result<std::chrono::nanoseconds>::Err(
            MakeD3D12Error("ID3D12CommandQueue::Signal", signalResult));
    }
    if (fence_->GetCompletedValue() < value) {
        const HRESULT eventResult = fence_->SetEventOnCompletion(value, fenceEvent_);
        if (FAILED(eventResult)) {
            return Result<std::chrono::nanoseconds>::Err(
                MakeD3D12Error("ID3D12Fence::SetEventOnCompletion", eventResult));
        }
        const DWORD waitResult = WaitForSingleObject(fenceEvent_, kWaitTimeoutMilliseconds);
        if (waitResult == WAIT_FAILED) {
            return Result<std::chrono::nanoseconds>::Err(
                MakeWin32Error("WaitForSingleObject(D3D12 fence)", GetLastError()));
        }
        if (waitResult != WAIT_OBJECT_0) {
            return Result<std::chrono::nanoseconds>::Err(
                ErrorCode::BackendFailure, "D3D12 GPU fence exceeded the 10-second timeout",
                ErrorSubsystem::Rendering);
        }
    }
    return Result<std::chrono::nanoseconds>::Ok(std::chrono::steady_clock::now() - start);
}

auto D3D12MultiWindowProbe::WaitForWsi(Target& target) -> Result<std::chrono::nanoseconds> {
    const auto start = std::chrono::steady_clock::now();
    if (target.hasPresented && !target.wsiCompletionObserved) {
        const DWORD waitResult =
            WaitForSingleObject(target.latencyWaitableObject, kWaitTimeoutMilliseconds);
        if (waitResult == WAIT_FAILED) {
            return Result<std::chrono::nanoseconds>::Err(
                MakeWin32Error("WaitForSingleObject(DXGI frame latency)", GetLastError()));
        }
        if (waitResult != WAIT_OBJECT_0) {
            return Result<std::chrono::nanoseconds>::Err(
                ErrorCode::BackendFailure,
                "DXGI frame-latency waitable object exceeded the 10-second timeout",
                ErrorSubsystem::Rendering);
        }
        target.wsiCompletionObserved = true;
    }
    if (target.hasPresented) {
        const HRESULT flushResult = DwmFlush();
        if (FAILED(flushResult)) {
            return Result<std::chrono::nanoseconds>::Err(
                MakeD3D12Error("DwmFlush(DXGI retirement)", flushResult));
        }
    }
    return Result<std::chrono::nanoseconds>::Ok(std::chrono::steady_clock::now() - start);
}

void D3D12MultiWindowProbe::DestroyTarget(std::uint32_t targetIndex) noexcept {
    if (targetIndex >= targets_.size() || !targets_[targetIndex].has_value()) {
        return;
    }
    Target& target = *targets_[targetIndex];
    for (ComPtr<ID3D12Resource>& buffer : target.buffers) {
        buffer.Reset();
    }
    target.swapchain.Reset();
    target.swapchain2.Reset();
    if (target.latencyWaitableObject != nullptr) {
        CloseHandle(target.latencyWaitableObject);
        target.latencyWaitableObject = nullptr;
    }
    targets_[targetIndex].reset();
}

auto D3D12MultiWindowProbe::PresentFrame(std::uint64_t frameIndex,
                                         std::span<const bool> eligibleTargets,
                                         bool injectLastFollowerUnavailable)
    -> Result<BatchFrameObservation> {
    if (eligibleTargets.size() < targets_.size()) {
        return Result<BatchFrameObservation>::Err(
            ErrorCode::InvalidData, "eligible-target span must contain four stable slots",
            ErrorSubsystem::Rendering);
    }
    const auto frameStart = std::chrono::steady_clock::now();
    BatchFrameObservation observation;
    observation.frameIndex = frameIndex;

    std::optional<std::uint32_t> injectedTarget;
    if (injectLastFollowerUnavailable) {
        for (std::uint32_t index = 1; index < targets_.size(); ++index) {
            if (targets_[index].has_value() && eligibleTargets[index]) {
                injectedTarget = index;
            }
        }
    }
    std::optional<std::uint32_t> pacingTarget;
    for (std::uint32_t index = 0; index < targets_.size(); ++index) {
        if (targets_[index].has_value() && eligibleTargets[index] && injectedTarget != index) {
            pacingTarget = index;
            break;
        }
    }

    HRESULT result = commandAllocator_->Reset();
    if (FAILED(result)) {
        return Result<BatchFrameObservation>::Err(
            MakeD3D12Error("ID3D12CommandAllocator::Reset", result));
    }
    result = commandList_->Reset(commandAllocator_.Get(), nullptr);
    if (FAILED(result)) {
        return Result<BatchFrameObservation>::Err(
            MakeD3D12Error("ID3D12GraphicsCommandList::Reset", result));
    }

    struct RenderedTarget final {
        std::uint32_t targetIndex = 0;
        std::uint32_t bufferIndex = 0;
        std::size_t observationIndex = 0;
    };
    std::vector<RenderedTarget> renderedTargets;
    for (std::uint32_t targetIndex = 0; targetIndex < targets_.size(); ++targetIndex) {
        if (!targets_[targetIndex].has_value()) {
            continue;
        }
        Target& target = *targets_[targetIndex];
        TargetFrameObservation targetObservation{
            .targetIndex = targetIndex,
            .requested = eligibleTargets[targetIndex],
            .extent = target.extent,
        };
        if (!eligibleTargets[targetIndex]) {
            targetObservation.acquireResult = "EXCLUDED";
            targetObservation.presentResult = "EXCLUDED";
            observation.targets.push_back(std::move(targetObservation));
            continue;
        }
        if (injectedTarget == targetIndex) {
            targetObservation.injectedUnavailable = true;
            targetObservation.acquireResult = "DXGI_ERROR_WAS_STILL_DRAWING(injected)";
            targetObservation.presentResult = "NOT_REQUESTED";
            observation.targets.push_back(std::move(targetObservation));
            continue;
        }

        const auto acquireStart = std::chrono::steady_clock::now();
        const std::uint32_t bufferIndex = target.swapchain->GetCurrentBackBufferIndex();
        targetObservation.acquireDuration = std::chrono::steady_clock::now() - acquireStart;
        targetObservation.acquireResult = "GetCurrentBackBufferIndex";
        targetObservation.rendered = true;

        ID3D12Resource* buffer = target.buffers[bufferIndex].Get();
        D3D12_RESOURCE_BARRIER toRenderTarget{};
        toRenderTarget.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toRenderTarget.Transition.pResource = buffer;
        toRenderTarget.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toRenderTarget.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        toRenderTarget.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        commandList_->ResourceBarrier(1, &toRenderTarget);

        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(targetIndex * kBufferCount + bufferIndex) * descriptorSize_;
        const ProbeColor color = ProbeColorForTarget(targetIndex, frameIndex);
        const std::array<float, 4> clearColor = {color.red, color.green, color.blue, color.alpha};
        commandList_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        commandList_->ClearRenderTargetView(rtv, clearColor.data(), 0, nullptr);

        D3D12_RESOURCE_BARRIER toPresent = toRenderTarget;
        toPresent.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        toPresent.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        commandList_->ResourceBarrier(1, &toPresent);
        const std::size_t observationIndex = observation.targets.size();
        observation.targets.push_back(std::move(targetObservation));
        renderedTargets.push_back(RenderedTarget{.targetIndex = targetIndex,
                                                 .bufferIndex = bufferIndex,
                                                 .observationIndex = observationIndex});
    }
    if (renderedTargets.empty()) {
        (void)commandList_->Close();
        return Result<BatchFrameObservation>::Err(
            ErrorCode::InvalidState, "D3D12 frame has no renderable presentation target",
            ErrorSubsystem::Rendering);
    }

    result = commandList_->Close();
    if (FAILED(result)) {
        return Result<BatchFrameObservation>::Err(
            MakeD3D12Error("ID3D12GraphicsCommandList::Close", result));
    }
    const auto submitStart = std::chrono::steady_clock::now();
    ID3D12CommandList* lists[] = {commandList_.Get()};
    commandQueue_->ExecuteCommandLists(1, lists);
    observation.submitDuration = std::chrono::steady_clock::now() - submitStart;
    observation.graphicsSubmissionCount = 1;

    bool allPresented = true;
    for (const RenderedTarget& rendered : renderedTargets) {
        Target& target = *targets_[rendered.targetIndex];
        TargetFrameObservation& targetObservation = observation.targets[rendered.observationIndex];
        const bool pacesFrame = pacingTarget == rendered.targetIndex;
        const UINT syncInterval = pacesFrame ? 1U : 0U;
        const UINT presentFlags = pacesFrame ? 0U : static_cast<UINT>(DXGI_PRESENT_DO_NOT_WAIT);
        const auto presentStart = std::chrono::steady_clock::now();
        const HRESULT presentResult = target.swapchain->Present(syncInterval, presentFlags);
        targetObservation.presentDuration = std::chrono::steady_clock::now() - presentStart;
        targetObservation.presentResult = HresultName(presentResult);
        targetObservation.presented = presentResult == S_OK;
        target.hasPresented = target.hasPresented || targetObservation.presented;
        if (targetObservation.presented) {
            target.wsiCompletionObserved = false;
        }
        allPresented = allPresented && targetObservation.presented;
        if (FAILED(presentResult) && presentResult != DXGI_ERROR_WAS_STILL_DRAWING) {
            return Result<BatchFrameObservation>::Err(
                MakeD3D12Error("IDXGISwapChain::Present", presentResult));
        }
    }

    auto gpuCompletion = SignalAndWaitForGpu();
    if (gpuCompletion.IsErr()) {
        return Result<BatchFrameObservation>::Err(std::move(gpuCompletion).TakeError());
    }
    observation.gpuCompletionDuration = gpuCompletion.Unwrap();

    std::vector<HANDLE> waitables;
    for (const RenderedTarget& rendered : renderedTargets) {
        if (observation.targets[rendered.observationIndex].presented) {
            waitables.push_back(targets_[rendered.targetIndex]->latencyWaitableObject);
        }
    }
    const auto wsiStart = std::chrono::steady_clock::now();
    if (!waitables.empty()) {
        const DWORD waitResult = WaitForMultipleObjects(
            static_cast<DWORD>(waitables.size()), waitables.data(), TRUE, kWaitTimeoutMilliseconds);
        if (waitResult == WAIT_FAILED) {
            return Result<BatchFrameObservation>::Err(
                MakeWin32Error("WaitForMultipleObjects(DXGI frame latency)", GetLastError()));
        }
        if (waitResult < WAIT_OBJECT_0 ||
            waitResult >= WAIT_OBJECT_0 + static_cast<DWORD>(waitables.size())) {
            return Result<BatchFrameObservation>::Err(
                ErrorCode::BackendFailure,
                "DXGI frame-latency waitables exceeded the 10-second timeout",
                ErrorSubsystem::Rendering);
        }
        for (const RenderedTarget& rendered : renderedTargets) {
            if (observation.targets[rendered.observationIndex].presented) {
                targets_[rendered.targetIndex]->wsiCompletionObserved = true;
            }
        }
    }
    observation.wsiCompletionDuration = std::chrono::steady_clock::now() - wsiStart;
    observation.overallPresentResult =
        allPresented && !injectedTarget.has_value() ? "all-presented" : "target-local-unavailable";
    observation.cpuFrameDuration = std::chrono::steady_clock::now() - frameStart;
    return Result<BatchFrameObservation>::Ok(std::move(observation));
}

auto D3D12MultiWindowProbe::ResizeTarget(std::uint32_t targetIndex, PixelExtent extent)
    -> Result<RetirementObservation> {
    if (targetIndex >= targets_.size() || !targets_[targetIndex].has_value() || extent.width == 0 ||
        extent.height == 0) {
        return Result<RetirementObservation>::Err(
            ErrorCode::InvalidData, "D3D12 resize requires a live target and non-zero extent",
            ErrorSubsystem::Rendering);
    }
    Target& target = *targets_[targetIndex];
    auto gpu = SignalAndWaitForGpu();
    if (gpu.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(gpu).TakeError());
    }
    auto wsi = WaitForWsi(target);
    if (wsi.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(wsi).TakeError());
    }
    for (ComPtr<ID3D12Resource>& buffer : target.buffers) {
        buffer.Reset();
    }
    const HRESULT resizeResult = target.swapchain->ResizeBuffers(
        kBufferCount, extent.width, extent.height, kSwapchainFormat, kSwapchainFlags);
    if (FAILED(resizeResult)) {
        return Result<RetirementObservation>::Err(MakeD3D12Error(
            "IDXGISwapChain::ResizeBuffers", resizeResult, ErrorCode::SwapchainCreationFailed));
    }
    target.extent = extent;
    target.hasPresented = false;
    target.wsiCompletionObserved = false;
    auto views = CreateTargetViews(targetIndex);
    if (views.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(views).TakeError());
    }
    return Result<RetirementObservation>::Ok(RetirementObservation{
        .targetIndex = targetIndex,
        .gpuCompletionMode = "D3D12 shared graphics fence",
        .wsiCompletionMode = "DXGI frame-latency waitable object + DwmFlush safe point",
        .gpuCompletionDuration = gpu.Unwrap(),
        .wsiCompletionDuration = wsi.Unwrap(),
    });
}

auto D3D12MultiWindowProbe::ReleaseTarget(std::uint32_t targetIndex)
    -> Result<RetirementObservation> {
    if (targetIndex >= targets_.size() || !targets_[targetIndex].has_value()) {
        return Result<RetirementObservation>::Err(
            ErrorCode::InvalidData, "D3D12 target is not live", ErrorSubsystem::Rendering);
    }
    Target& target = *targets_[targetIndex];
    auto gpu = SignalAndWaitForGpu();
    if (gpu.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(gpu).TakeError());
    }
    auto wsi = WaitForWsi(target);
    if (wsi.IsErr()) {
        return Result<RetirementObservation>::Err(std::move(wsi).TakeError());
    }
    RetirementObservation observation{
        .targetIndex = targetIndex,
        .gpuCompletionMode = "D3D12 shared graphics fence",
        .wsiCompletionMode = "DXGI frame-latency waitable object + DwmFlush safe point",
        .gpuCompletionDuration = gpu.Unwrap(),
        .wsiCompletionDuration = wsi.Unwrap(),
    };
    DestroyTarget(targetIndex);
    return Result<RetirementObservation>::Ok(std::move(observation));
}

auto D3D12MultiWindowProbe::AddTarget(std::uint32_t targetIndex, ProbeWindow& window)
    -> Result<void> {
    return CreateTarget(targetIndex, window);
}

auto D3D12MultiWindowProbe::RecordRetirementCapabilityEvidence(ProbeEvidence& evidence)
    -> Result<void> {
    const auto start = std::chrono::steady_clock::now();
    const HRESULT flushResult = DwmFlush();
    const auto duration = std::chrono::steady_clock::now() - start;
    if (FAILED(flushResult)) {
        return Result<void>::Err(
            MakeD3D12Error("DwmFlush(retirement capability probe)", flushResult));
    }
    auto event =
        evidence.Record("d3d12.retirement_capability",
                        {{"gpuCompletion", "shared D3D12 graphics fence"},
                         {"wsiObservation", "per-swapchain frame-latency waitable object"},
                         {"compositionSettlement", "DwmFlush at explicit lifecycle safe point"},
                         {"scanoutClaimed", "false"},
                         {"dwmFlushDuration", ToString(duration)},
                         {"perFrameGlobalDrain", "not used"}});
    if (event.IsErr()) {
        return event;
    }
    return evidence.RecordTiming("retirement-capability", 0,
                                 std::numeric_limits<std::uint32_t>::max(), "dwm-flush", duration,
                                 "explicit-safe-point");
}

auto D3D12MultiWindowProbe::FinalizeForValidation() -> Result<void> {
    if (std::any_of(targets_.begin(), targets_.end(),
                    [](const auto& target) { return target.has_value(); })) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "D3D12 validation finalization requires all presentation targets released",
            ErrorSubsystem::Rendering);
    }
    auto gpu = SignalAndWaitForGpu();
    if (gpu.IsErr()) {
        return Result<void>::Err(std::move(gpu).TakeError());
    }
    commandList_.Reset();
    commandAllocator_.Reset();
    rtvHeap_.Reset();
    commandQueue_.Reset();
    fence_.Reset();
    if (fenceEvent_ != nullptr) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
    if (environment_.validationEnabled) {
        ComPtr<ID3D12DebugDevice> debugDevice;
        const HRESULT queryResult = device_.As(&debugDevice);
        if (FAILED(queryResult)) {
            return Result<void>::Err(
                MakeD3D12Error("ID3D12Device::QueryInterface(ID3D12DebugDevice)", queryResult));
        }
        const HRESULT reportResult =
            debugDevice->ReportLiveDeviceObjects(D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL);
        if (FAILED(reportResult)) {
            return Result<void>::Err(
                MakeD3D12Error("ID3D12DebugDevice::ReportLiveDeviceObjects", reportResult));
        }
    }
    return Result<void>::Ok();
}

auto D3D12MultiWindowProbe::RecordEnvironment(ProbeEvidence& evidence) const -> Result<void> {
    return evidence.Record(
        "d3d12.environment",
        {{"adapter", environment_.adapterName},
         {"d3d12RuntimePath", environment_.d3d12RuntimePath},
         {"d3d12RuntimeVersion", environment_.d3d12RuntimeVersion},
         {"dxgiRuntimePath", environment_.dxgiRuntimePath},
         {"dxgiRuntimeVersion", environment_.dxgiRuntimeVersion},
         {"vendorId", Hex(environment_.vendorId)},
         {"deviceId", Hex(environment_.deviceId)},
         {"subsystemId", Hex(environment_.subsystemId)},
         {"revision", std::to_string(environment_.revision)},
         {"dedicatedVideoMemory", std::to_string(environment_.dedicatedVideoMemory)},
         {"sharedSystemMemory", std::to_string(environment_.sharedSystemMemory)},
         {"driverVersionHigh", std::to_string(environment_.driverVersionHigh)},
         {"driverVersionLow", std::to_string(environment_.driverVersionLow)},
         {"requestedFeatureLevel", "11_0"},
         {"maximumFeatureLevel", FeatureLevelName(environment_.maximumFeatureLevel)},
         {"swapchainFormat", "R8G8B8A8_UNORM"},
         {"swapEffect", "FLIP_DISCARD"},
         {"swapchainFlags", Hex(kSwapchainFlags)},
         {"bufferCount", std::to_string(kBufferCount)},
         {"primaryPresentPolicy", "sync-interval-1"},
         {"followerPresentPolicy", "sync-interval-0+DO_NOT_WAIT"},
         {"frameLatency", "1"},
         {"frameLatencyWaitable", "enabled"},
         {"tearingSupported", ToString(environment_.tearingSupported)},
         {"debugLayer", ToString(environment_.validationEnabled)}});
}

auto D3D12MultiWindowProbe::WriteDebugArtifacts(ProbeEvidence& evidence) const -> Result<void> {
    std::ostringstream artifact;
    std::uint32_t issueCount = 0;
    std::uint32_t expectedLiveDeviceReportCount = 0;
    if (d3d12InfoQueue_ != nullptr) {
        const UINT64 count = d3d12InfoQueue_->GetNumStoredMessagesAllowedByRetrievalFilter();
        for (UINT64 index = 0; index < count; ++index) {
            SIZE_T length = 0;
            HRESULT result = d3d12InfoQueue_->GetMessage(index, nullptr, &length);
            if (FAILED(result)) {
                return Result<void>::Err(
                    MakeD3D12Error("ID3D12InfoQueue::GetMessage(size)", result));
            }
            std::vector<std::byte> storage(length);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            result = d3d12InfoQueue_->GetMessage(index, message, &length);
            if (FAILED(result)) {
                return Result<void>::Err(
                    MakeD3D12Error("ID3D12InfoQueue::GetMessage(data)", result));
            }
            const std::string description =
                TrimMessage(message->pDescription, message->DescriptionByteLength);
            const bool expectedLiveDeviceReport =
                IsExpectedLiveDeviceReport(static_cast<std::int32_t>(message->ID), description);
            expectedLiveDeviceReportCount += expectedLiveDeviceReport ? 1U : 0U;
            const bool issue = !expectedLiveDeviceReport &&
                               (message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION ||
                                message->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
                                message->Severity == D3D12_MESSAGE_SEVERITY_WARNING);
            issueCount += issue ? 1U : 0U;
            artifact << "d3d12|" << SeverityName(message->Severity) << '|'
                     << static_cast<std::int32_t>(message->Category) << '|'
                     << static_cast<std::int32_t>(message->ID) << '|' << description << '\n';
        }
    }
    if (dxgiInfoQueue_ != nullptr) {
        const UINT64 count = dxgiInfoQueue_->GetNumStoredMessages(DXGI_DEBUG_ALL);
        for (UINT64 index = 0; index < count; ++index) {
            SIZE_T length = 0;
            HRESULT result = dxgiInfoQueue_->GetMessage(DXGI_DEBUG_ALL, index, nullptr, &length);
            if (FAILED(result)) {
                return Result<void>::Err(
                    MakeD3D12Error("IDXGIInfoQueue::GetMessage(size)", result));
            }
            std::vector<std::byte> storage(length);
            auto* message = reinterpret_cast<DXGI_INFO_QUEUE_MESSAGE*>(storage.data());
            result = dxgiInfoQueue_->GetMessage(DXGI_DEBUG_ALL, index, message, &length);
            if (FAILED(result)) {
                return Result<void>::Err(
                    MakeD3D12Error("IDXGIInfoQueue::GetMessage(data)", result));
            }
            const std::string description =
                TrimMessage(message->pDescription, message->DescriptionByteLength);
            const bool expectedLiveDeviceReport =
                IsExpectedLiveDeviceReport(static_cast<std::int32_t>(message->ID), description);
            expectedLiveDeviceReportCount += expectedLiveDeviceReport ? 1U : 0U;
            const bool issue = !expectedLiveDeviceReport &&
                               (message->Severity == DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION ||
                                message->Severity == DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR ||
                                message->Severity == DXGI_INFO_QUEUE_MESSAGE_SEVERITY_WARNING);
            issueCount += issue ? 1U : 0U;
            artifact << "dxgi|" << SeverityName(message->Severity) << '|'
                     << static_cast<std::int32_t>(message->Category) << '|'
                     << static_cast<std::int32_t>(message->ID) << '|' << description << '\n';
        }
    }
    auto write = evidence.WriteTextArtifact("d3d12-debug.txt", artifact.str());
    if (write.IsErr()) {
        return write;
    }
    return evidence.Record("d3d12.debug_messages", {{"issueCount", std::to_string(issueCount)},
                                                    {"expectedLiveDeviceReportCount",
                                                     std::to_string(expectedLiveDeviceReportCount)},
                                                    {"artifact", "d3d12-debug.txt"}});
}

auto D3D12MultiWindowProbe::CapabilityDecision() const -> std::string {
    return "available: one D3D12 queue/submit; primary-vsync + nonblocking followers; "
           "GPU fence and DXGI frame-latency+DwmFlush retirement safe point";
}

auto D3D12MultiWindowProbe::ValidationIssueCount() const noexcept -> std::uint32_t {
    std::uint32_t issues = 0;
    if (d3d12InfoQueue_ != nullptr) {
        const UINT64 count = d3d12InfoQueue_->GetNumStoredMessagesAllowedByRetrievalFilter();
        for (UINT64 index = 0; index < count; ++index) {
            SIZE_T length = 0;
            if (FAILED(d3d12InfoQueue_->GetMessage(index, nullptr, &length))) {
                ++issues;
                continue;
            }
            std::vector<std::byte> storage(length);
            auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());
            if (FAILED(d3d12InfoQueue_->GetMessage(index, message, &length))) {
                ++issues;
                continue;
            }
            const std::string description =
                TrimMessage(message->pDescription, message->DescriptionByteLength);
            if (!IsExpectedLiveDeviceReport(static_cast<std::int32_t>(message->ID), description) &&
                (message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION ||
                 message->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
                 message->Severity == D3D12_MESSAGE_SEVERITY_WARNING)) {
                ++issues;
            }
        }
    }
    if (dxgiInfoQueue_ != nullptr) {
        const UINT64 count = dxgiInfoQueue_->GetNumStoredMessages(DXGI_DEBUG_ALL);
        for (UINT64 index = 0; index < count; ++index) {
            SIZE_T length = 0;
            if (FAILED(dxgiInfoQueue_->GetMessage(DXGI_DEBUG_ALL, index, nullptr, &length))) {
                ++issues;
                continue;
            }
            std::vector<std::byte> storage(length);
            auto* message = reinterpret_cast<DXGI_INFO_QUEUE_MESSAGE*>(storage.data());
            if (FAILED(dxgiInfoQueue_->GetMessage(DXGI_DEBUG_ALL, index, message, &length))) {
                ++issues;
                continue;
            }
            const std::string description =
                TrimMessage(message->pDescription, message->DescriptionByteLength);
            if (!IsExpectedLiveDeviceReport(static_cast<std::int32_t>(message->ID), description) &&
                (message->Severity == DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION ||
                 message->Severity == DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR ||
                 message->Severity == DXGI_INFO_QUEUE_MESSAGE_SEVERITY_WARNING)) {
                ++issues;
            }
        }
    }
    return issues;
}

} // namespace

auto CreateD3D12MultiWindowProbe(std::span<ProbeWindow> windows, bool enableValidation)
    -> Result<std::unique_ptr<ProbePresentationBackend>> {
    return D3D12MultiWindowProbe::Create(windows, enableValidation);
}

} // namespace duct::multi_window_probe
