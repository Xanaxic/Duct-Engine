#pragma once

#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_ids.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

namespace duct::gpu_runtime {
class GpuRuntime;
} // namespace duct::gpu_runtime

namespace duct::resource {
class AssetRegistry;
class ResourceRegistry;
} // namespace duct::resource

namespace duct::render_runtime {

struct RenderPipelineDeviceServices {
    rhi::RHIDevice* rhiDevice = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
    resource::AssetRegistry* assetRegistry = nullptr;
    resource::ResourceRegistry* resourceRegistry = nullptr;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
};

struct RenderPipelineFrameSettings {
    render::RenderFrameSerial serial{};
    rhi::ClearColor clearColor{};
    render::ObjectMaskRequest objectMask{};
};

} // namespace duct::render_runtime
