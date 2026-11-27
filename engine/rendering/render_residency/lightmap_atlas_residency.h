#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstddef>
#include <cstdint>

namespace duct::gpu_runtime {
class Runtime;
class UploadBatch;
} // namespace duct::gpu_runtime
namespace duct::resource {
struct LightmapResourceDesc;
}
namespace duct::rhi {
class Device;
}

namespace duct::render_residency {

struct LightmapAtlasRecord {
    rhi::TextureHandle atlas;
    rhi::BufferHandle rectangles;
    std::uint32_t defaultSlot = 0;
    std::uint64_t bytes = 0;
};

// Native footprint for the array, including the resident per-surface IA buffer.
[[nodiscard]] auto LightmapAtlasBytes(const rhi::Device& device, std::uint32_t width,
                                      std::uint32_t height, std::uint32_t pages,
                                      std::size_t surfaceCount) -> Result<std::uint64_t>;

[[nodiscard]] auto UploadLightmapAtlas(rhi::Device& device, gpu_runtime::Runtime& gpu,
                                       const resource::LightmapResourceDesc& desc,
                                       gpu_runtime::UploadBatch* fallbackBatch = nullptr)
    -> Result<LightmapAtlasRecord>;

} // namespace duct::render_residency
