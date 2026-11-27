#include "engine/rendering/d3d12/d3d12_presentation_target.h"

#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/d3d12/d3d12_frame_fence.h"

#include "engine/core/error/assert.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

constexpr DXGI_FORMAT kPresentationSwapchainFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr DXGI_FORMAT kPresentationRenderTargetFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
constexpr UINT kPresentationSwapchainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

[[nodiscard]] auto ToRhiFormat(DXGI_FORMAT format) noexcept -> Format {
    switch (format) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        return Format::B8G8R8A8_UNorm;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        return Format::R8G8B8A8_UNorm;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return Format::B8G8R8A8_SRGB;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return Format::R8G8B8A8_SRGB;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return Format::R16G16B16A16_SFloat;
    default:
        return Format::Undefined;
    }
}

} // namespace

auto ResolvePresentationBufferCount(std::uint32_t deviceFrameSlotCount) noexcept -> std::uint32_t {
    return std::clamp(deviceFrameSlotCount, 2U, kMaxFrameSlots);
}

auto ResolvePresentationMode(PresentMode preferred) -> Result<PresentMode> {
    switch (preferred) {
    case PresentMode::Immediate:
        return Result<PresentMode>::Ok(PresentMode::Immediate);
    case PresentMode::Fifo:
    case PresentMode::Mailbox:
    case PresentMode::Adaptive:
        // The current DXGI backend provides neither mailbox nor adaptive presentation.
        // Report the actual FIFO mode, not the requested preference.
        return Result<PresentMode>::Ok(PresentMode::Fifo);
    }
    return Result<PresentMode>::Err(
        Error(ErrorCode::InvalidData, "D3D12 presentation target received an unknown present mode",
              ErrorSubsystem::Rendering));
}

auto PresentationTarget::Create(PresentationTargetCreateInfo info)
    -> Result<std::unique_ptr<PresentationTarget>> {
    if (info.factory == nullptr || info.device == nullptr || info.commandQueue == nullptr ||
        info.deviceLostTracker == nullptr || info.hwnd == nullptr) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            Error(ErrorCode::InvalidData,
                  "D3D12 presentation target requires factory, device, queue, tracker, and HWND",
                  ErrorSubsystem::Rendering));
    }
    if (info.width == 0 || info.height == 0) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            Error(ErrorCode::SwapchainCreationFailed,
                  "Cannot create D3D12 presentation target with zero-sized framebuffer",
                  ErrorSubsystem::Rendering));
    }
    if (info.bufferCount < 2 || info.bufferCount > kMaxFrameSlots) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            Error(ErrorCode::InvalidData,
                  "D3D12 presentation target buffer count must be between 2 and 8",
                  ErrorSubsystem::Rendering));
    }
    auto presentMode = ResolvePresentationMode(info.preferredPresentMode);
    if (presentMode.IsErr()) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(std::move(presentMode).TakeError());
    }

    auto target = std::unique_ptr<PresentationTarget>(new PresentationTarget());
    target->factory_ = info.factory;
    target->device_ = info.device;
    target->commandQueue_ = info.commandQueue;
    target->deviceLostTracker_ = info.deviceLostTracker;
    target->hwnd_ = info.hwnd;
    target->width_ = info.width;
    target->height_ = info.height;
    target->bufferCount_ = info.bufferCount;
    target->presentMode_ = presentMode.Unwrap();
    target->enableDebugLabels_ = info.enableDebugLabels;
    BOOL tearingSupported = FALSE;
    const HRESULT tearingResult = target->factory_->CheckFeatureSupport(
        DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearingSupported, sizeof(tearingSupported));
    target->allowTearing_ = SUCCEEDED(tearingResult) && tearingSupported == TRUE;
    target->swapchainFlags_ = kPresentationSwapchainFlags |
                              (target->allowTearing_ ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0U);
    if (target->presentMode_ == PresentMode::Immediate && !target->allowTearing_) {
        target->presentMode_ = PresentMode::Fifo;
    }

    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = target->bufferCount_;
    HRESULT result = target->device_->CreateDescriptorHeap(
        &rtvHeapDesc, IID_PPV_ARGS(target->rtvHeap_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(MakeError(
            *target->deviceLostTracker_, "ID3D12Device::CreateDescriptorHeap(presentation RTV)",
            result, target->device_, ErrorCode::SwapchainCreationFailed));
    }
    target->rtvDescriptorSize_ =
        target->device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = target->width_;
    desc.Height = target->height_;
    desc.Format = kPresentationSwapchainFormat;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = target->bufferCount_;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = info.transparentFramebuffer ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL
                                                  : DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode =
        info.transparentFramebuffer ? DXGI_ALPHA_MODE_PREMULTIPLIED : DXGI_ALPHA_MODE_UNSPECIFIED;
    desc.Flags = target->swapchainFlags_;

    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapchain1;
    result =
        info.transparentFramebuffer
            ? target->factory_->CreateSwapChainForComposition(target->commandQueue_, &desc, nullptr,
                                                              swapchain1.GetAddressOf())
            : target->factory_->CreateSwapChainForHwnd(target->commandQueue_, target->hwnd_, &desc,
                                                       nullptr, nullptr, swapchain1.GetAddressOf());
    if (FAILED(result)) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            MakeError(*target->deviceLostTracker_, "IDXGIFactory::CreateSwapChain", result,
                      target->device_, ErrorCode::SwapchainCreationFailed));
    }
    if (info.transparentFramebuffer) {
        result = DCompositionCreateDevice(nullptr,
                                          IID_PPV_ARGS(target->compositionDevice_.GetAddressOf()));
        if (SUCCEEDED(result)) {
            result = target->compositionDevice_->CreateTargetForHwnd(
                target->hwnd_, TRUE, target->compositionTarget_.GetAddressOf());
        }
        if (SUCCEEDED(result)) {
            result =
                target->compositionDevice_->CreateVisual(target->compositionVisual_.GetAddressOf());
        }
        if (SUCCEEDED(result)) {
            result = target->compositionVisual_->SetContent(swapchain1.Get());
        }
        if (SUCCEEDED(result)) {
            result = target->compositionTarget_->SetRoot(target->compositionVisual_.Get());
        }
        if (SUCCEEDED(result)) {
            result = target->compositionDevice_->Commit();
        }
        if (FAILED(result)) {
            return Result<std::unique_ptr<PresentationTarget>>::Err(MakeError(
                *target->deviceLostTracker_, "DirectComposition presentation target creation",
                result, target->device_, ErrorCode::SwapchainCreationFailed));
        }
    }
    result = swapchain1.As(&target->swapchain_);
    if (FAILED(result)) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            MakeError(*target->deviceLostTracker_, "IDXGISwapChain1::As", result, target->device_,
                      ErrorCode::SwapchainCreationFailed));
    }
    Microsoft::WRL::ComPtr<IDXGISwapChain2> swapchain2;
    result = target->swapchain_.As(&swapchain2);
    if (FAILED(result)) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            MakeError(*target->deviceLostTracker_, "IDXGISwapChain3::As(IDXGISwapChain2)", result,
                      target->device_, ErrorCode::SwapchainCreationFailed));
    }
    result = swapchain2->SetMaximumFrameLatency(1);
    if (FAILED(result)) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            MakeError(*target->deviceLostTracker_, "IDXGISwapChain2::SetMaximumFrameLatency",
                      result, target->device_, ErrorCode::SwapchainCreationFailed));
    }
    target->frameLatencyWaitableObject_ = swapchain2->GetFrameLatencyWaitableObject();
    if (target->frameLatencyWaitableObject_ == nullptr) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(
            Error(ErrorCode::SwapchainCreationFailed,
                  "D3D12 presentation target did not expose its frame-latency waitable object",
                  ErrorSubsystem::Rendering));
    }
    // Composition swap chains are attached through DirectComposition, not a DXGI HWND association.
    if (!info.transparentFramebuffer) {
        result = target->factory_->MakeWindowAssociation(target->hwnd_, DXGI_MWA_NO_ALT_ENTER);
        if (FAILED(result)) {
            return Result<std::unique_ptr<PresentationTarget>>::Err(
                MakeError(*target->deviceLostTracker_, "IDXGIFactory::MakeWindowAssociation",
                          result, target->device_, ErrorCode::SwapchainCreationFailed));
        }
    }
    target->swapchainFormat_ = kPresentationSwapchainFormat;
    target->renderTargetFormat_ = kPresentationRenderTargetFormat;

    auto rebuild = target->RebuildRenderTargets();
    if (rebuild.IsErr()) {
        return Result<std::unique_ptr<PresentationTarget>>::Err(std::move(rebuild).TakeError());
    }
    return Result<std::unique_ptr<PresentationTarget>>::Ok(std::move(target));
}

PresentationTarget::~PresentationTarget() {
    if (frameLatencyWaitableObject_ != nullptr) {
        CloseHandle(frameLatencyWaitableObject_);
        frameLatencyWaitableObject_ = nullptr;
    }
}

auto PresentationTarget::IsInitialized() const noexcept -> bool {
    return factory_ != nullptr && device_ != nullptr && commandQueue_ != nullptr &&
           deviceLostTracker_ != nullptr && hwnd_ != nullptr && swapchain_ != nullptr &&
           rtvHeap_ != nullptr && width_ != 0 && height_ != 0 && bufferCount_ >= 2 &&
           renderTargets_.size() == bufferCount_ && currentImageIndex_ < renderTargets_.size() &&
           renderTargets_[currentImageIndex_] != nullptr;
}

void PresentationTarget::RequestResize(std::uint32_t width, std::uint32_t height) noexcept {
    resizePending_ = true;
    pendingWidth_ = width;
    pendingHeight_ = height;
}

auto PresentationTarget::ApplyPendingResizeAfterGpuCompletion() -> Result<void> {
    if (!resizePending_) {
        return Result<void>::Err(Error(ErrorCode::InvalidState,
                                       "D3D12 presentation target has no pending resize",
                                       ErrorSubsystem::Rendering));
    }
    if (pendingWidth_ == 0 || pendingHeight_ == 0) {
        return Result<void>::Err(
            Error(ErrorCode::SwapchainCreationFailed,
                  "Cannot resize D3D12 presentation target to zero-sized framebuffer",
                  ErrorSubsystem::Rendering));
    }
    if (swapchain_ == nullptr) {
        return Result<void>::Err(Error(ErrorCode::NotInitialized,
                                       "D3D12 presentation target swapchain is unavailable",
                                       ErrorSubsystem::Rendering));
    }

    renderTargets_.clear();
    const HRESULT result = swapchain_->ResizeBuffers(bufferCount_, pendingWidth_, pendingHeight_,
                                                     swapchainFormat_, swapchainFlags_);
    if (FAILED(result)) {
        Error error = MakeError(*deviceLostTracker_, "IDXGISwapChain::ResizeBuffers", result,
                                device_, ErrorCode::SwapchainCreationFailed);
        auto restore = RebuildRenderTargets();
        if (restore.IsErr()) {
            error = std::move(error).WithRelated(std::move(restore).TakeError().WithContext(
                "while restoring D3D12 presentation buffers after failed resize"));
        }
        return Result<void>::Err(std::move(error));
    }

    width_ = pendingWidth_;
    height_ = pendingHeight_;
    auto rebuild = RebuildRenderTargets();
    if (rebuild.IsErr()) {
        return rebuild;
    }
    resizePending_ = false;
    pendingWidth_ = 0;
    pendingHeight_ = 0;
    return Result<void>::Ok();
}

void PresentationTarget::RefreshCurrentBackBufferIndex() noexcept {
    DUCT_ASSERT(swapchain_ != nullptr,
                "D3D12 presentation target requires a swapchain before refreshing its image");
    currentImageIndex_ = swapchain_->GetCurrentBackBufferIndex();
    DUCT_ASSERT(currentImageIndex_ < renderTargets_.size(),
                "D3D12 presentation target back-buffer index must be in range");
}

auto PresentationTarget::GetCurrentBackBuffer() const noexcept -> ID3D12Resource* {
    return currentImageIndex_ < renderTargets_.size() ? renderTargets_[currentImageIndex_].Get()
                                                      : nullptr;
}

auto PresentationTarget::GetCurrentRtv() const noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
    if (rtvHeap_ == nullptr || currentImageIndex_ >= renderTargets_.size()) {
        return {};
    }
    D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += static_cast<SIZE_T>(currentImageIndex_) * rtvDescriptorSize_;
    return handle;
}

auto PresentationTarget::Present(PresentationPacingRole pacingRole) noexcept -> HRESULT {
    DUCT_ASSERT(IsInitialized(), "D3D12 presentation target must be initialized before Present");
    const bool follower = pacingRole == PresentationPacingRole::Follower;
    const UINT syncInterval = follower || presentMode_ == PresentMode::Immediate ? 0U : 1U;
    UINT flags = follower ? DXGI_PRESENT_DO_NOT_WAIT : 0U;
    BOOL fullscreen = FALSE;
    const HRESULT fullscreenResult = swapchain_->GetFullscreenState(&fullscreen, nullptr);
    if (allowTearing_ && syncInterval == 0 && SUCCEEDED(fullscreenResult) && !fullscreen &&
        presentMode_ == PresentMode::Immediate) {
        flags |= DXGI_PRESENT_ALLOW_TEARING;
    }
    return swapchain_->Present(syncInterval, flags);
}

auto PresentationTarget::IsFrameLatencyCompletionReady() const noexcept -> bool {
    return frameLatencyWaitableObject_ != nullptr &&
           WaitForSingleObject(frameLatencyWaitableObject_, 0) == WAIT_OBJECT_0;
}

auto PresentationTarget::GetFormat() const noexcept -> Format {
    return ToRhiFormat(renderTargetFormat_);
}

auto PresentationTarget::RebuildRenderTargets() -> Result<void> {
    if (device_ == nullptr || deviceLostTracker_ == nullptr || swapchain_ == nullptr ||
        rtvHeap_ == nullptr || bufferCount_ == 0) {
        return Result<void>::Err(
            Error(ErrorCode::NotInitialized,
                  "D3D12 presentation target cannot rebuild buffers before initialization",
                  ErrorSubsystem::Rendering));
    }

    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> renderTargets(bufferCount_);
    D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    for (std::uint32_t index = 0; index < bufferCount_; ++index) {
        const HRESULT result =
            swapchain_->GetBuffer(index, IID_PPV_ARGS(renderTargets[index].GetAddressOf()));
        if (FAILED(result)) {
            return Result<void>::Err(MakeError(*deviceLostTracker_, "IDXGISwapChain::GetBuffer",
                                               result, device_,
                                               ErrorCode::SwapchainCreationFailed));
        }
        D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
        rtvDesc.Format = renderTargetFormat_;
        rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        rtvDesc.Texture2D.MipSlice = 0;
        rtvDesc.Texture2D.PlaneSlice = 0;
        device_->CreateRenderTargetView(renderTargets[index].Get(), &rtvDesc, handle);
        if (enableDebugLabels_) {
            std::array<char, 64> name{};
            std::snprintf(name.data(), name.size(), "D3D12 presentation buffer %u", index);
            SetObjectName(*renderTargets[index].Get(), name.data(), true);
        }
        handle.ptr += rtvDescriptorSize_;
    }
    renderTargets_ = std::move(renderTargets);
    RefreshCurrentBackBufferIndex();
    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
