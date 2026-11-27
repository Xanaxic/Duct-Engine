// A minimal recording CommandList for unit tests: captures the sequence of
// calls (pipeline, viewport, scissor, vertex/index buffers, bind-group binds,
// push constants, indexed draws) so tests can assert the ImGui renderer emits
// the expected command stream without a real GPU.

#pragma once

#include "engine/rendering/rhi/rhi_command_list.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace duct::tests::rendering {

class RecordingCommandList final : public duct::rhi::CommandList {
  public:
    auto ResetTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto WriteTimestamp(duct::rhi::TimestampQueryPoolHandle, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto ResolveTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    struct DrawIndexedCall {
        std::uint32_t indexCount;
        std::uint32_t instanceCount;
        std::uint32_t firstIndex;
        std::int32_t vertexOffset;
        std::uint32_t firstInstance;
    };
    struct BindCall {
        std::uint32_t groupIndex;
        duct::rhi::BindGroupHandle bindGroup;
    };

    auto Begin() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto End() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto BeginRendering(const duct::rhi::RenderingInfo&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto EndRendering() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc> barriers)
        -> duct::Result<void> override {
        transitions.insert(transitions.end(), barriers.begin(), barriers.end());
        return duct::Result<void>::Ok();
    }
    auto CopyBufferToTexture(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                             std::uint32_t rowPitch, duct::rhi::TextureHandle dst,
                             const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        bufferTextureCopies.push_back({src, srcOffset, rowPitch, dst, region});
        return duct::Result<void>::Ok();
    }
    struct BufferTextureCopy {
        duct::rhi::BufferHandle src;
        std::uint64_t offset;
        std::uint32_t rowPitch;
        duct::rhi::TextureHandle dst;
        duct::rhi::TextureCopyRegion region;
    };
    std::vector<BufferTextureCopy> bufferTextureCopies;

    auto CopyTextureRegion(const duct::rhi::RenderingAttachmentTarget& source,
                           duct::rhi::TextureHandle destination,
                           const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        auto validation = duct::rhi::ValidateTextureCopyRegion(source, destination, region);
        if (validation.IsErr()) {
            return validation;
        }
        textureCopies.push_back({source, destination, region});
        return duct::Result<void>::Ok();
    }

    auto SetPipeline(duct::rhi::PipelineHandle pipeline) -> duct::Result<void> override {
        pipelines.push_back(pipeline);
        return duct::Result<void>::Ok();
    }
    auto SetViewport(const duct::rhi::Viewport& viewport) -> duct::Result<void> override {
        viewports.push_back(viewport);
        return duct::Result<void>::Ok();
    }
    auto SetScissor(const duct::rhi::ScissorRect& rect) -> duct::Result<void> override {
        scissors.push_back(rect);
        return duct::Result<void>::Ok();
    }
    auto SetVertexBufferAt(std::uint32_t, duct::rhi::BufferHandle buffer, std::uint64_t = 0)
        -> duct::Result<void> override {
        vertexBuffers.push_back(buffer);
        return duct::Result<void>::Ok();
    }
    auto SetIndexBuffer(duct::rhi::BufferHandle buffer, std::uint64_t = 0)
        -> duct::Result<void> override {
        indexBuffers.push_back(buffer);
        return duct::Result<void>::Ok();
    }
    auto SetBindGroup(std::uint32_t groupIndex, duct::rhi::PipelineHandle,
                      duct::rhi::BindGroupHandle bindGroup) -> duct::Result<void> override {
        binds.push_back({groupIndex, bindGroup});
        return duct::Result<void>::Ok();
    }
    auto Draw(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount,
                     std::uint32_t firstIndex, std::int32_t vertexOffset,
                     std::uint32_t firstInstance) -> duct::Result<void> override {
        draws.push_back({indexCount, instanceCount, firstIndex, vertexOffset, firstInstance});
        return duct::Result<void>::Ok();
    }
    auto PushConstants(duct::rhi::PipelineHandle, duct::rhi::ShaderStageMask, std::uint32_t,
                       std::span<const std::byte> data) -> duct::Result<void> override {
        pushConstants.assign(data.begin(), data.end());
        return duct::Result<void>::Ok();
    }

    std::vector<duct::rhi::PipelineHandle> pipelines;
    std::vector<duct::rhi::Viewport> viewports;
    std::vector<duct::rhi::ScissorRect> scissors;
    std::vector<duct::rhi::BufferHandle> vertexBuffers;
    std::vector<duct::rhi::BufferHandle> indexBuffers;
    std::vector<BindCall> binds;
    std::vector<DrawIndexedCall> draws;
    std::vector<std::byte> pushConstants;
    std::vector<duct::rhi::ResourceBarrierDesc> transitions;
    struct TextureCopyCall {
        duct::rhi::RenderingAttachmentTarget source{};
        duct::rhi::TextureHandle destination{};
        duct::rhi::TextureCopyRegion region{};
    };
    std::vector<TextureCopyCall> textureCopies;
};

} // namespace duct::tests::rendering
