#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/render_residency/render_residency_state.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstddef>
#include <cstdint>
#include <memory>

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

inline constexpr std::uint64_t kLightmapUploadFrameBudgetBytes = 8ULL * 1024 * 1024;

struct LightmapAtlasUpload;
struct LightmapAtlasRecord {
    LightmapAtlasRecord();
    ~LightmapAtlasRecord();
    LightmapAtlasRecord(LightmapAtlasRecord&&) noexcept;
    auto operator=(LightmapAtlasRecord&&) noexcept -> LightmapAtlasRecord&;

    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    rhi::TextureHandle atlas;
    rhi::BufferHandle rectangles;
    std::uint32_t defaultSlot = 0;
    std::uint64_t bytes = 0;
    bool hasSubmittedImageData = false;
    std::unique_ptr<LightmapAtlasUpload> upload;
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
