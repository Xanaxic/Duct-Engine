#pragma once

#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <cstdint>

namespace duct::scene_renderer {

// float4x4 may have alignas(16); containing struct padding is benign by design.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif

// Migration-only backend command for the current Vulkan-forward scene path. RF-04 public scene
// extraction output is RenderItemBatch/VisibilitySet; RF-05+ pipelines must consume render items
// and let their selected geometry backend build draw/dispatch commands internally.
struct DrawCommand {
    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    duct::math::float4x4 model = duct::math::float4x4::Identity();
    std::uint32_t materialSlot = 0;
    duct::rhi::BindGroupHandle materialBindGroup{};
    duct::math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    duct::math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace duct::scene_renderer
