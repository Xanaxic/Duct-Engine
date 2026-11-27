#include "engine/rendering/d3d12/d3d12_resource_state.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

using duct::rhi::ResourceState;

[[nodiscard]] auto ShaderResourceState() noexcept -> D3D12_RESOURCE_STATES {
    return static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

void ExpectBufferState(ResourceState state, D3D12_RESOURCE_STATES expected) {
    auto result = duct::rhi::d3d12::ToD3D12BufferState(state);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), expected);
}

void ExpectTextureState(ResourceState state, D3D12_RESOURCE_STATES expected) {
    auto result = duct::rhi::d3d12::ToD3D12TextureState(state);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), expected);
}

void ExpectAccelerationStructureState(ResourceState state, D3D12_RESOURCE_STATES expected) {
    auto result = duct::rhi::d3d12::ToD3D12AccelerationStructureState(state);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), expected);
}

template <typename Mapper>
void ExpectInvalid(Mapper mapper, ResourceState state, std::string_view expectedMessagePart) {
    auto result = mapper(state);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find(expectedMessagePart), std::string_view::npos);
}

} // namespace

TEST(D3D12ResourceState, MapsSharedBufferStates) {
    ExpectBufferState(ResourceState::Common, D3D12_RESOURCE_STATE_COMMON);
    ExpectBufferState(ResourceState::CopySrc, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ExpectBufferState(ResourceState::CopyDst, D3D12_RESOURCE_STATE_COPY_DEST);
    ExpectBufferState(ResourceState::ShaderRead, ShaderResourceState());
    ExpectBufferState(ResourceState::ShaderWrite, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

TEST(D3D12ResourceState, MapsBufferOnlyStates) {
    ExpectBufferState(ResourceState::VertexBuffer, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
    ExpectBufferState(ResourceState::IndexBuffer, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    ExpectBufferState(ResourceState::UniformBuffer,
                      D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
}

TEST(D3D12ResourceState, RejectsTextureOnlyStatesForBuffers) {
    const auto mapper = duct::rhi::d3d12::ToD3D12BufferState;
    ExpectInvalid(mapper, ResourceState::Present, "swapchain texture");
    ExpectInvalid(mapper, ResourceState::ColorAttachment, "texture state");
    ExpectInvalid(mapper, ResourceState::DepthWrite, "texture state");
    ExpectInvalid(mapper, ResourceState::DepthRead, "texture state");
    ExpectInvalid(mapper, ResourceState::ResolveSrc, "texture state");
    ExpectInvalid(mapper, ResourceState::ResolveDst, "texture state");
}

TEST(D3D12ResourceState, MapsSharedTextureStates) {
    ExpectTextureState(ResourceState::Common, D3D12_RESOURCE_STATE_COMMON);
    ExpectTextureState(ResourceState::Present, D3D12_RESOURCE_STATE_PRESENT);
    ExpectTextureState(ResourceState::CopySrc, D3D12_RESOURCE_STATE_COPY_SOURCE);
    ExpectTextureState(ResourceState::CopyDst, D3D12_RESOURCE_STATE_COPY_DEST);
    ExpectTextureState(ResourceState::ShaderRead, ShaderResourceState());
    ExpectTextureState(ResourceState::ShaderWrite, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

TEST(D3D12ResourceState, MapsTextureOnlyStates) {
    ExpectTextureState(ResourceState::ColorAttachment, D3D12_RESOURCE_STATE_RENDER_TARGET);
    ExpectTextureState(ResourceState::DepthWrite, D3D12_RESOURCE_STATE_DEPTH_WRITE);
    ExpectTextureState(ResourceState::DepthRead, D3D12_RESOURCE_STATE_DEPTH_READ);
    ExpectTextureState(ResourceState::ResolveSrc, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
    ExpectTextureState(ResourceState::ResolveDst, D3D12_RESOURCE_STATE_RESOLVE_DEST);
}

TEST(D3D12ResourceState, RejectsBufferOnlyStatesForTextures) {
    const auto mapper = duct::rhi::d3d12::ToD3D12TextureState;
    ExpectInvalid(mapper, ResourceState::VertexBuffer, "buffer state");
    ExpectInvalid(mapper, ResourceState::IndexBuffer, "buffer state");
    ExpectInvalid(mapper, ResourceState::UniformBuffer, "buffer state");
}

TEST(D3D12ResourceState, MapsLogicalUndefinedToNativeCommon) {
    ExpectBufferState(ResourceState::Undefined, D3D12_RESOURCE_STATE_COMMON);
    ExpectTextureState(ResourceState::Undefined, D3D12_RESOURCE_STATE_COMMON);
}

TEST(D3D12ResourceState, MapsAccelerationStructureScratchAsBufferUav) {
    ExpectBufferState(ResourceState::AccelerationStructureScratch,
                      D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

TEST(D3D12ResourceState, RejectsAccelerationStructureStatesForBuffersAndTextures) {
    ExpectInvalid(duct::rhi::d3d12::ToD3D12BufferState, ResourceState::AccelerationStructureBuild,
                  "acceleration structure");
    ExpectInvalid(duct::rhi::d3d12::ToD3D12BufferState, ResourceState::AccelerationStructureRead,
                  "acceleration structure");
    ExpectInvalid(duct::rhi::d3d12::ToD3D12TextureState,
                  ResourceState::AccelerationStructureScratch, "scratch");
}

TEST(D3D12ResourceState, MapsAccelerationStructureStates) {
    ExpectAccelerationStructureState(ResourceState::AccelerationStructureBuild,
                                     D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    ExpectAccelerationStructureState(ResourceState::AccelerationStructureRead,
                                     D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
}

TEST(D3D12ResourceState, RejectsNonAccelerationStructureStates) {
    ExpectInvalid(duct::rhi::d3d12::ToD3D12AccelerationStructureState, ResourceState::Common,
                  "acceleration structure");
    ExpectInvalid(duct::rhi::d3d12::ToD3D12AccelerationStructureState,
                  ResourceState::AccelerationStructureScratch, "scratch");
}
