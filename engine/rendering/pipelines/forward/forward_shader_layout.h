#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace duct::shader {
class Library;
}

namespace duct::rhi {
class Device;
}

namespace duct::render_pipeline_forward {

struct ForwardComputeProgram {
    rhi::ShaderHandle shader{};
    rhi::BindGroupLayoutHandle bindings{};
    rhi::PipelineHandle layout{}, pipeline{};
    [[nodiscard]] auto Ensure(rhi::Device& device, const shader::Library& shaders, const char* name)
        -> Result<void>;
    void Destroy(rhi::Device& device) noexcept;
};

struct ForwardShaderVariants {
    const char* vertex;
    const char* fragment;
};

[[nodiscard]] constexpr auto SelectForwardShaderVariants(bool localReflections, bool clustered,
                                                         bool lightmapped, bool shadowed) noexcept
    -> ForwardShaderVariants {
    constexpr const char* fragments[2][3][2] = {
        {{"standard_pbr", "local_reflections"},
         {"clustered", "local_reflections_clustered"},
         {"lightmapped", "local_reflections_lightmapped"}},
        {{"shadowed", "shadowed_local_reflections"},
         {"shadowed_clustered", "shadowed_local_reflections_clustered"},
         {"shadowed_lightmapped", "shadowed_local_reflections_lightmapped"}},
    };
    const std::size_t layout = lightmapped ? 2U : clustered ? 1U : 0U;
    return {
        .vertex = lightmapped ? (shadowed ? "shadowed_lightmapped" : "lightmapped")
                              : (shadowed ? "shadowed" : "standard_pbr"),
        .fragment = fragments[shadowed][layout][localReflections],
    };
}

[[nodiscard]] auto LoadShaderModule(rhi::Device& device, const shader::Package& package,
                                    const char* debugName) -> Result<rhi::ShaderHandle>;

void MergeShaderReflection(shader::Reflection& merged, const shader::Reflection& next);

[[nodiscard]] auto AlignUniformBindingRange(rhi::Device& device, std::uint64_t byteSize) noexcept
    -> std::uint64_t;

[[nodiscard]] auto FindLayoutGroup(const shader::PipelineLayoutDescriptor& layout,
                                   std::string_view name)
    -> Result<const shader::PipelineLayoutGroup*>;

[[nodiscard]] auto CreateBindGroupLayout(rhi::Device& device,
                                         const shader::PipelineLayoutGroup& group,
                                         const char* debugName)
    -> Result<rhi::BindGroupLayoutHandle>;

} // namespace duct::render_pipeline_forward
