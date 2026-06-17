#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::frame_graph {

class FrameGraphBuilder;

enum class PassType : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

using ResourceHandle = std::uint32_t;
constexpr ResourceHandle kInvalidResourceHandle = 0xFFFFFFFF;
constexpr std::uint32_t kInvalidPassIndex = 0xFFFFFFFF;

struct FrameGraphTextureDesc {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    const char* debugName = nullptr;
};

enum class FrameGraphResourceKind : std::uint8_t {
    ImportedBackbuffer,
    ImportedTexture,
    TransientTexture,
};

enum class FrameGraphAccessKind : std::uint8_t {
    Read,
    Write,
};

struct FrameGraphResourceAccessRecord {
    ResourceHandle resource = kInvalidResourceHandle;
    rhi::ResourceState state = rhi::ResourceState::Undefined;
};

struct FrameGraphColorAttachmentRecord {
    ResourceHandle resource = kInvalidResourceHandle;
    rhi::LoadOp loadOp = rhi::LoadOp::Clear;
    rhi::StoreOp storeOp = rhi::StoreOp::Store;
};

struct FrameGraphDepthAttachmentRecord {
    ResourceHandle resource = kInvalidResourceHandle;
    rhi::LoadOp loadOp = rhi::LoadOp::Clear;
    rhi::StoreOp storeOp = rhi::StoreOp::DontCare;
};

struct FrameGraphPassRecord {
    std::uint32_t passIndex = kInvalidPassIndex;
    std::uint32_t declarationIndex = kInvalidPassIndex;
    std::string name;
    PassType type = PassType::Graphics;
    std::vector<FrameGraphResourceAccessRecord> reads;
    std::vector<FrameGraphResourceAccessRecord> writes;
    bool hasColorAttachment = false;
    FrameGraphColorAttachmentRecord colorAttachment{};
    bool hasDepthAttachment = false;
    FrameGraphDepthAttachmentRecord depthAttachment{};
};

struct FrameGraphResourceRecord {
    ResourceHandle handle = kInvalidResourceHandle;
    FrameGraphResourceKind kind = FrameGraphResourceKind::TransientTexture;
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    rhi::Format format = rhi::Format::Undefined;
    rhi::TextureHandle texture{};
    std::uint32_t firstWriterPassIndex = kInvalidPassIndex;
    std::uint32_t lastReaderPassIndex = kInvalidPassIndex;
};

struct FrameGraphCompilePlan {
    std::vector<FrameGraphPassRecord> passes;
    std::vector<FrameGraphResourceRecord> resources;
    std::vector<std::string> diagnostics;
};

[[nodiscard]] auto BuildFrameGraphCompilePlan(const FrameGraphBuilder& builder)
    -> Result<FrameGraphCompilePlan>;

} // namespace duct::frame_graph
