#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "engine/rendering/rhi/rhi_types.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d12.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <memory>
#include <vector>

namespace duct::rhi::d3d12 {

class D3D12DeviceLostTracker;

[[nodiscard]] auto ResolveD3D12PresentationBufferCount(std::uint32_t deviceFrameSlotCount) noexcept
    -> std::uint32_t;
[[nodiscard]] auto ResolveD3D12PresentationMode(PresentMode preferred) -> Result<PresentMode>;

struct D3D12PresentationTargetCreateInfo {
    // Borrowed device-lifetime owners. D3D12PresentationTarget must be destroyed before them.
    IDXGIFactory6* factory = nullptr;
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* commandQueue = nullptr;
    D3D12DeviceLostTracker* deviceLostTracker = nullptr;
    HWND hwnd = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t bufferCount = 0;
    PresentMode preferredPresentMode = PresentMode::Fifo;
    bool enableDebugLabels = true;
    bool transparentFramebuffer = false;
};

// Owns one D3D12 presentation target. Device-global command allocators, command lists, queues, and
// fences deliberately stay in D3D12FrameExecutor; HWND ownership stays in Platform.
class D3D12PresentationTarget {
  public:
    [[nodiscard]] static auto Create(D3D12PresentationTargetCreateInfo info)
        -> Result<std::unique_ptr<D3D12PresentationTarget>>;

    ~D3D12PresentationTarget();

    D3D12PresentationTarget(const D3D12PresentationTarget&) = delete;
    auto operator=(const D3D12PresentationTarget&) -> D3D12PresentationTarget& = delete;
    D3D12PresentationTarget(D3D12PresentationTarget&&) = delete;
    auto operator=(D3D12PresentationTarget&&) -> D3D12PresentationTarget& = delete;

    [[nodiscard]] auto IsInitialized() const noexcept -> bool;

    void RequestResize(std::uint32_t width, std::uint32_t height) noexcept;
    [[nodiscard]] auto HasPendingResize() const noexcept -> bool { return resizePending_; }
    [[nodiscard]] auto HasZeroPendingExtent() const noexcept -> bool {
        return resizePending_ && (pendingWidth_ == 0 || pendingHeight_ == 0);
    }
    // Caller must first prove that this target's last GPU use has completed. This method never
    // waits or drains a queue.
    [[nodiscard]] auto ApplyPendingResizeAfterGpuCompletion() -> Result<void>;

    void RefreshCurrentBackBufferIndex() noexcept;
    [[nodiscard]] auto GetCurrentBackBuffer() const noexcept -> ID3D12Resource*;
    [[nodiscard]] auto GetCurrentRtv() const noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE;
    [[nodiscard]] auto Present(PresentationPacingRole pacingRole) noexcept -> HRESULT;
    [[nodiscard]] auto IsFrameLatencyCompletionReady() const noexcept -> bool;

    [[nodiscard]] auto GetImageCount() const noexcept -> std::uint32_t { return bufferCount_; }
    [[nodiscard]] auto GetWidth() const noexcept -> std::uint32_t { return width_; }
    [[nodiscard]] auto GetHeight() const noexcept -> std::uint32_t { return height_; }
    [[nodiscard]] auto GetNativeFormat() const noexcept -> DXGI_FORMAT { return swapchainFormat_; }
    [[nodiscard]] auto GetFormat() const noexcept -> Format;
    [[nodiscard]] auto GetPresentMode() const noexcept -> PresentMode { return presentMode_; }
    [[nodiscard]] auto GetCurrentImageIndex() const noexcept -> std::uint32_t {
        return currentImageIndex_;
    }

  private:
    D3D12PresentationTarget() = default;

    [[nodiscard]] auto RebuildRenderTargets() -> Result<void>;

    IDXGIFactory6* factory_ = nullptr;
    ID3D12Device* device_ = nullptr;
    ID3D12CommandQueue* commandQueue_ = nullptr;
    D3D12DeviceLostTracker* deviceLostTracker_ = nullptr;
    HWND hwnd_ = nullptr;
    HANDLE frameLatencyWaitableObject_ = nullptr;

    Microsoft::WRL::ComPtr<IDXGISwapChain3> swapchain_;
    Microsoft::WRL::ComPtr<IDCompositionDevice> compositionDevice_;
    Microsoft::WRL::ComPtr<IDCompositionTarget> compositionTarget_;
    Microsoft::WRL::ComPtr<IDCompositionVisual> compositionVisual_;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> renderTargets_;

    // DXGI flip-model storage remains UNORM. Rendering uses an sRGB RTV over the compatible
    // back-buffer resource so linear shader output matches Vulkan's sRGB presentation target.
    DXGI_FORMAT swapchainFormat_ = DXGI_FORMAT_R8G8B8A8_UNORM;
    DXGI_FORMAT renderTargetFormat_ = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    PresentMode presentMode_ = PresentMode::Fifo;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t bufferCount_ = 0;
    std::uint32_t currentImageIndex_ = 0;
    UINT rtvDescriptorSize_ = 0;
    bool enableDebugLabels_ = true;
    bool resizePending_ = false;
    std::uint32_t pendingWidth_ = 0;
    std::uint32_t pendingHeight_ = 0;
};

} // namespace duct::rhi::d3d12
