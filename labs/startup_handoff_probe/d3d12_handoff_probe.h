#pragma once

#include "engine/core/error/result.h"

#include "win32_probe_support.h"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace duct::startup_handoff_probe {

enum class D3D12PresentDisposition : std::uint8_t {
    Presented,
    NotPresentedOccluded,
    NotPresentedStillDrawing,
    UnknownSuccess,
    Failed,
};

struct D3D12PresentObservation {
    D3D12PresentDisposition disposition = D3D12PresentDisposition::Failed;
    HRESULT presentResult = E_FAIL;
    std::uint32_t backBufferIndexBefore = 0;
    std::uint32_t backBufferIndexAfter = 0;
    std::uint64_t fenceValue = 0;
    PixelExtent targetExtent;
    std::uint64_t windowIdentity = 0;
    std::uint64_t swapchainIdentity = 0;
    std::uint64_t surfaceGeneration = 0;
};

struct D3D12EnvironmentSnapshot {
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
    std::uint64_t dedicatedSystemMemory = 0;
    std::uint64_t sharedSystemMemory = 0;
    std::int32_t adapterLuidHigh = 0;
    std::uint32_t adapterLuidLow = 0;
    std::uint32_t driverVersionHigh = 0;
    std::uint32_t driverVersionLow = 0;
    D3D_FEATURE_LEVEL requestedFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    D3D_FEATURE_LEVEL maximumFeatureLevel = D3D_FEATURE_LEVEL_11_0;
    DXGI_FORMAT swapchainFormat = DXGI_FORMAT_UNKNOWN;
    DXGI_SWAP_EFFECT swapEffect = DXGI_SWAP_EFFECT_DISCARD;
    std::uint32_t swapchainFlags = 0;
    std::uint32_t bufferCount = 0;
    std::uint32_t syncInterval = 0;
    bool tearingSupported = false;
    bool debugLayerEnabled = false;
    bool dxgiFactoryDebugEnabled = false;
};

struct D3D12DebugMessage {
    std::string source;
    std::int32_t category = 0;
    std::int32_t severity = 0;
    std::int32_t id = 0;
    std::string description;
};

class D3D12HandoffProbe final {
  public:
    static auto Create(HWND window, PixelExtent requestedExtent, bool enableValidation)
        -> Result<D3D12HandoffProbe>;

    D3D12HandoffProbe(D3D12HandoffProbe&&) noexcept;
    auto operator=(D3D12HandoffProbe&&) noexcept -> D3D12HandoffProbe&;
    ~D3D12HandoffProbe();

    D3D12HandoffProbe(const D3D12HandoffProbe&) = delete;
    auto operator=(const D3D12HandoffProbe&) -> D3D12HandoffProbe& = delete;

    [[nodiscard]] auto PresentClearFrame(const std::array<float, 4>& color)
        -> Result<D3D12PresentObservation>;
    [[nodiscard]] auto Environment() const noexcept -> const D3D12EnvironmentSnapshot&;
    [[nodiscard]] auto Extent() const noexcept -> PixelExtent;
    [[nodiscard]] auto WindowIdentity() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SwapchainIdentity() const noexcept -> std::uint64_t;
    [[nodiscard]] auto SurfaceGeneration() const noexcept -> std::uint64_t;
    [[nodiscard]] auto CopyDebugMessages() const -> Result<std::vector<D3D12DebugMessage>>;

  private:
    struct State;
    explicit D3D12HandoffProbe(std::unique_ptr<State> state);

    std::unique_ptr<State> state_;
};

[[nodiscard]] auto D3D12PresentDispositionName(D3D12PresentDisposition disposition) noexcept
    -> const char*;
[[nodiscard]] auto D3D12FeatureLevelName(D3D_FEATURE_LEVEL level) noexcept -> const char*;
[[nodiscard]] auto DxgiSwapEffectName(DXGI_SWAP_EFFECT effect) noexcept -> const char*;
[[nodiscard]] auto DxgiFormatName(DXGI_FORMAT format) noexcept -> const char*;
[[nodiscard]] auto D3D12MessageSeverityName(std::int32_t severity) noexcept -> const char*;

} // namespace duct::startup_handoff_probe
