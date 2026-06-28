#include "engine_context.h"

#include "engine/core/error/error_code.h"

namespace duct::app {

auto ValidateRenderDeviceContext(const EngineContext& context) -> Result<void> {
    if (!context.rhiDevice) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing RHIDevice");
    }
    if (!context.gpuRuntime) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing GpuRuntime");
    }
    return Result<void>::Ok();
}

auto ValidateRenderingContext(const EngineContext& context) -> Result<void> {
    if (!context.window) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing Window");
    }
    auto renderDeviceResult = ValidateRenderDeviceContext(context);
    if (renderDeviceResult.IsErr()) return renderDeviceResult;
    if (!context.vfs || !context.assetRegistry || !context.resourceRegistry) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EngineContext is missing resource services");
    }
    if (!context.world || !context.sceneWorld || !context.computeWorldTransforms ||
        !context.cameraSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing scene services");
    }
    if (!context.jobSystem) {
        return Result<void>::Err(ErrorCode::InvalidData, "EngineContext is missing JobSystem");
    }
    return Result<void>::Ok();
}

} // namespace duct::app
