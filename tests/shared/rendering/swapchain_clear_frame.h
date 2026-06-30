#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <string>

namespace duct::tests::rendering {

[[nodiscard]] inline auto SubmitActiveSwapchainClearFrame(duct::rhi::RHIDevice& device,
                                                          const duct::rhi::ClearColor& color)
    -> duct::Result<void> {
    auto abortWith = [&device](const auto& result) -> duct::Result<void> {
        device.AbortFrame();
        return duct::Result<void>::Err(result.GetError(), std::string(result.GetMessage()));
    };

    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return abortWith(swapchainResult);
    }
    const duct::rhi::RHISwapchain& swapchain = swapchainResult.Unwrap().get();

    auto commandListResult = device.BeginCommandList();
    if (commandListResult.IsErr()) {
        return abortWith(commandListResult);
    }
    duct::rhi::RHICommandList* commandList = commandListResult.Unwrap();

    auto beginCommandList = commandList->Begin();
    if (beginCommandList.IsErr()) {
        return abortWith(beginCommandList);
    }

    duct::rhi::RenderingInfo renderingInfo{};
    renderingInfo.colorAttachment.target.kind = duct::rhi::RenderingAttachmentTargetKind::Swapchain;
    renderingInfo.colorAttachment.format = swapchain.GetFormat();
    renderingInfo.colorAttachment.clearColor = color;
    renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
    renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
    renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
    renderingInfo.renderWidth = swapchain.GetWidth();
    renderingInfo.renderHeight = swapchain.GetHeight();

    auto beginRendering = commandList->BeginRendering(renderingInfo);
    if (beginRendering.IsErr()) {
        return abortWith(beginRendering);
    }

    auto endRendering = commandList->EndRendering();
    if (endRendering.IsErr()) {
        return abortWith(endRendering);
    }

    auto endCommandList = commandList->End();
    if (endCommandList.IsErr()) {
        return abortWith(endCommandList);
    }

    return device.SubmitAndPresent(*commandList);
}

[[nodiscard]] inline auto SubmitSwapchainClearFrame(duct::rhi::RHIDevice& device,
                                                    const duct::rhi::ClearColor& color,
                                                    bool* frameStarted = nullptr)
    -> duct::Result<void> {
    if (frameStarted != nullptr) {
        *frameStarted = false;
    }
    auto beginFrame = device.BeginFrame();
    if (beginFrame.IsErr()) {
        return beginFrame;
    }
    if (frameStarted != nullptr) {
        *frameStarted = true;
    }

    auto frameContext = device.GetFrameResourceContext();
    if (frameContext.IsErr()) {
        device.AbortFrame();
        return duct::Result<void>::Err(frameContext.GetError(),
                                       std::string(frameContext.GetMessage()));
    }
    if (frameContext.Unwrap().framesInFlight == 0u) {
        device.AbortFrame();
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "swapchain clear frame reported zero frame slots");
    }

    return SubmitActiveSwapchainClearFrame(device, color);
}

} // namespace duct::tests::rendering
