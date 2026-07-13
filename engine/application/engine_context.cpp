#include "engine_context.h"

#include "engine/core/error/error_code.h"

namespace duct::app {

auto ValidateRenderDeviceContext(const EngineContext& context) -> Result<void> {
    if (!context.rhiDevice) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing RHIDevice",
                                 duct::ErrorSubsystem::Application);
    }
    if (!context.gpuRuntime) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing GpuRuntime",
                                 duct::ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

auto ValidateRenderingContext(const EngineContext& context) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Window",
                                 duct::ErrorSubsystem::Application);
    }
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
