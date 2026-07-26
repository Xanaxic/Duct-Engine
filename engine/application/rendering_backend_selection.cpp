#include "engine/application/rendering_backend_selection.h"

#include "engine/core/error/error_code.h"

namespace duct::app::detail {

auto ResolveRenderingBackendSelection(config::RenderingBackend backend)
    -> Result<RenderingBackendSelection> {
    switch (backend) {
    case config::RenderingBackend::Vulkan:
        return Result<RenderingBackendSelection>::Ok(RenderingBackendSelection{
            .windowSurfaceIntent = platform::WindowSurfaceIntent::VulkanSurface,
            .rhiBackend = rhi::Backend::Vulkan,
        });
    case config::RenderingBackend::D3D12:
        return Result<RenderingBackendSelection>::Ok(RenderingBackendSelection{
            .windowSurfaceIntent = platform::WindowSurfaceIntent::NativeHandleOnly,
            .rhiBackend = rhi::Backend::D3D12,
        });
    }
    return Result<RenderingBackendSelection>::Err(ErrorCode::InvalidData,
                                                  "Unknown configured rendering backend",
                                                  duct::ErrorSubsystem::Application);
}

} // namespace duct::app::detail
