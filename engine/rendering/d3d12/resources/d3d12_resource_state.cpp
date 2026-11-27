#include "engine/rendering/d3d12/d3d12_resource_state.h"

#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

auto ResourceStateName(ResourceState state) noexcept -> const char* {
    switch (state) {
    case ResourceState::Undefined:
        return "Undefined";
    case ResourceState::Common:
        return "Common";
    case ResourceState::Present:
        return "Present";
    case ResourceState::CopySrc:
        return "CopySrc";
    case ResourceState::CopyDst:
        return "CopyDst";
    case ResourceState::VertexBuffer:
        return "VertexBuffer";
    case ResourceState::IndexBuffer:
        return "IndexBuffer";
    case ResourceState::UniformBuffer:
        return "UniformBuffer";
    case ResourceState::ShaderRead:
        return "ShaderRead";
    case ResourceState::ShaderWrite:
        return "ShaderWrite";
    case ResourceState::ColorAttachment:
        return "ColorAttachment";
    case ResourceState::DepthWrite:
        return "DepthWrite";
    case ResourceState::DepthRead:
        return "DepthRead";
    case ResourceState::ResolveSrc:
        return "ResolveSrc";
    case ResourceState::ResolveDst:
        return "ResolveDst";
    case ResourceState::AccelerationStructureBuild:
        return "AccelerationStructureBuild";
    case ResourceState::AccelerationStructureRead:
        return "AccelerationStructureRead";
    case ResourceState::AccelerationStructureBuildInputRead:
        return "AccelerationStructureBuildInputRead";
    case ResourceState::AccelerationStructureScratch:
        return "AccelerationStructureScratch";
    }
    return "Unknown";
}

namespace {

[[nodiscard]] auto InvalidState(ResourceState state, const char* resourceKind, const char* reason)
    -> Result<D3D12_RESOURCE_STATES> {
    std::string message = "D3D12 ";
    message += resourceKind;
    message += " state mapping rejected RHI ResourceState::";
    message += ResourceStateName(state);
    message += ": ";
    message += reason;
    return Result<D3D12_RESOURCE_STATES>::Err(ErrorCode::InvalidData, std::move(message),
                                              duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ShaderResourceState() noexcept -> D3D12_RESOURCE_STATES {
    return static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

} // namespace

auto ToD3D12BufferState(ResourceState state) -> Result<D3D12_RESOURCE_STATES> {
    switch (state) {
    case ResourceState::Undefined:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COMMON);
    case ResourceState::Common:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COMMON);
    case ResourceState::Present:
        return InvalidState(state, "buffer", "present is a swapchain texture state");
    case ResourceState::CopySrc:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COPY_SOURCE);
    case ResourceState::CopyDst:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COPY_DEST);
    case ResourceState::VertexBuffer:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    case ResourceState::IndexBuffer:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_INDEX_BUFFER);
    case ResourceState::UniformBuffer:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    case ResourceState::ShaderRead:
        return Result<D3D12_RESOURCE_STATES>::Ok(ShaderResourceState());
    case ResourceState::ShaderWrite:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    case ResourceState::AccelerationStructureBuildInputRead:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    case ResourceState::AccelerationStructureScratch:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    case ResourceState::ColorAttachment:
        return InvalidState(state, "buffer", "color attachment is a texture state");
    case ResourceState::DepthWrite:
        return InvalidState(state, "buffer", "depth write is a texture state");
    case ResourceState::DepthRead:
        return InvalidState(state, "buffer", "depth read is a texture state");
    case ResourceState::ResolveSrc:
        return InvalidState(state, "buffer", "resolve source is a texture state");
    case ResourceState::ResolveDst:
        return InvalidState(state, "buffer", "resolve destination is a texture state");
    case ResourceState::AccelerationStructureBuild:
    case ResourceState::AccelerationStructureRead:
        return InvalidState(state, "buffer",
                            "acceleration structure state requires an AS resource");
    }
    return InvalidState(state, "buffer", "unknown resource state");
}

auto ToD3D12TextureState(ResourceState state) -> Result<D3D12_RESOURCE_STATES> {
    switch (state) {
    case ResourceState::Undefined:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COMMON);
    case ResourceState::Common:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COMMON);
    case ResourceState::Present:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_PRESENT);
    case ResourceState::CopySrc:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COPY_SOURCE);
    case ResourceState::CopyDst:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_COPY_DEST);
    case ResourceState::VertexBuffer:
        return InvalidState(state, "texture", "vertex buffer is a buffer state");
    case ResourceState::IndexBuffer:
        return InvalidState(state, "texture", "index buffer is a buffer state");
    case ResourceState::UniformBuffer:
        return InvalidState(state, "texture", "uniform buffer is a buffer state");
    case ResourceState::ShaderRead:
        return Result<D3D12_RESOURCE_STATES>::Ok(ShaderResourceState());
    case ResourceState::ShaderWrite:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    case ResourceState::ColorAttachment:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_RENDER_TARGET);
    case ResourceState::DepthWrite:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_DEPTH_WRITE);
    case ResourceState::DepthRead:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_DEPTH_READ);
    case ResourceState::ResolveSrc:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
    case ResourceState::ResolveDst:
        return Result<D3D12_RESOURCE_STATES>::Ok(D3D12_RESOURCE_STATE_RESOLVE_DEST);
    case ResourceState::AccelerationStructureBuild:
    case ResourceState::AccelerationStructureRead:
        return InvalidState(state, "texture",
                            "acceleration structure state requires an AS resource");
    case ResourceState::AccelerationStructureBuildInputRead:
    case ResourceState::AccelerationStructureScratch:
        return InvalidState(state, "texture", "scratch state requires a buffer resource");
    }
    return InvalidState(state, "texture", "unknown resource state");
}

auto ToD3D12AccelerationStructureState(ResourceState state) -> Result<D3D12_RESOURCE_STATES> {
    switch (state) {
    case ResourceState::AccelerationStructureBuild:
    case ResourceState::AccelerationStructureRead:
        return Result<D3D12_RESOURCE_STATES>::Ok(
            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    case ResourceState::AccelerationStructureBuildInputRead:
    case ResourceState::AccelerationStructureScratch:
        return InvalidState(state, "acceleration structure",
                            "scratch state requires a scratch buffer resource");
    case ResourceState::Undefined:
    case ResourceState::Common:
    case ResourceState::Present:
    case ResourceState::CopySrc:
    case ResourceState::CopyDst:
    case ResourceState::VertexBuffer:
    case ResourceState::IndexBuffer:
    case ResourceState::UniformBuffer:
    case ResourceState::ShaderRead:
    case ResourceState::ShaderWrite:
    case ResourceState::ColorAttachment:
    case ResourceState::DepthWrite:
    case ResourceState::DepthRead:
    case ResourceState::ResolveSrc:
    case ResourceState::ResolveDst:
        return InvalidState(state, "acceleration structure",
                            "state is not valid for acceleration structure resources");
    }
    return InvalidState(state, "acceleration structure", "unknown resource state");
}

} // namespace duct::rhi::d3d12
