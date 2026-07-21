#include "engine_context.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <utility>

namespace duct::app {

auto ValidateRenderDeviceContext(const EngineContext& context) -> Result<void> {
    if (!context.platform) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Platform",
                                 duct::ErrorSubsystem::Application);
    }
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing primary Window",
                                 duct::ErrorSubsystem::Application);
    }
    if (!context.primaryWindowId.IsValid() || context.window->Id() != context.primaryWindowId) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EngineContext primary WindowId does not match the borrowed primary Window",
            duct::ErrorSubsystem::Application);
    }
    if (!context.rhiDevice) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing RHIDevice",
                                 duct::ErrorSubsystem::Application);
    }
    if (!context.gpuRuntime) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing GpuRuntime",
                                 duct::ErrorSubsystem::Application);
    }
    if (!context.primaryPresentationTarget.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EngineContext is missing primary presentation target",
                                 duct::ErrorSubsystem::Application);
    }
    auto targetInfo =
        context.rhiDevice->GetPresentationTargetInfo(context.primaryPresentationTarget);
    if (targetInfo.IsErr()) {
        return Result<void>::Err(
            std::move(targetInfo)
                .TakeError()
                .WithContext("EngineContext primary presentation target lookup failed"));
    }
    if (targetInfo.Unwrap().windowId != context.primaryWindowId ||
        targetInfo.Unwrap().pacingRole != rhi::PresentationPacingRole::PrimaryFramePacer) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EngineContext primary presentation target is not bound to the primary WindowId/role",
            duct::ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

auto ValidateRenderingContext(const EngineContext& context) -> Result<void> {
    auto renderDeviceResult = ValidateRenderDeviceContext(context);
    if (renderDeviceResult.IsErr())
        return renderDeviceResult;
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EngineContext is missing resource services",
                                 duct::ErrorSubsystem::Application);
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms ||
        !context.cameraSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing scene services",
                                 duct::ErrorSubsystem::Application);
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing JobSystem",
                                 duct::ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

} // namespace duct::app
