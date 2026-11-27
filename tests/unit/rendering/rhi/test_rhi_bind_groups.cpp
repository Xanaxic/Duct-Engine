#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <algorithm>
#include <array>
#include <gtest/gtest.h>
#include <limits>
#include <span>
#include <utility>

namespace {

TEST(RhibindGroups, ShaderStageMaskHasAllFlagsRequiresFullSubset) {
    const auto vertexFragment =
        duct::rhi::ShaderStageMask::Vertex | duct::rhi::ShaderStageMask::Fragment;

    EXPECT_TRUE(duct::rhi::HasAnyFlag(vertexFragment, duct::rhi::ShaderStageMask::Vertex));
    EXPECT_TRUE(duct::rhi::HasAllFlags(vertexFragment, duct::rhi::ShaderStageMask::Vertex));
    EXPECT_TRUE(duct::rhi::HasAllFlags(vertexFragment, vertexFragment));
    EXPECT_FALSE(duct::rhi::HasAllFlags(duct::rhi::ShaderStageMask::Fragment, vertexFragment));
}

TEST(RhibindGroups, LayoutEntryDefaultsRejectMissingStageMask) {
    const duct::rhi::BindGroupLayoutEntry entry;
    const auto result = duct::rhi::Validate(entry);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhibindGroups, LayoutDescAcceptsSingleCombinedImageSampler) {
    const duct::rhi::BindGroupLayoutEntry entry{
        .binding = 0,
        .type = duct::rhi::BindingType::CombinedImageSampler,
        .stages = duct::rhi::ShaderStageMask::Fragment,
        .count = 1,
    };
    const duct::rhi::BindGroupLayoutDesc desc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(&entry, 1),
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhibindGroups, LayoutEntryRejectsZeroCount) {
    const duct::rhi::BindGroupLayoutEntry entry{
        .binding = 0,
        .type = duct::rhi::BindingType::UniformBuffer,
        .stages = duct::rhi::ShaderStageMask::Vertex,
        .count = 0,
    };
    const auto result = duct::rhi::Validate(entry);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhibindGroups, LayoutEntryAcceptsFixedDescriptorArrays) {
    const duct::rhi::BindGroupLayoutEntry entry{
        .binding = 0,
        .type = duct::rhi::BindingType::UniformBuffer,
        .stages = duct::rhi::ShaderStageMask::Vertex,
        .count = 2,
    };
    const auto result = duct::rhi::Validate(entry);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhibindGroups, LayoutEntryRejectsUnsupportedBindingType) {
    const duct::rhi::BindGroupLayoutEntry entry{
        .binding = 0,
        .type = static_cast<duct::rhi::BindingType>(255),
        .stages = duct::rhi::ShaderStageMask::Vertex,
        .count = 1,
    };

    const auto result = duct::rhi::Validate(entry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("unsupported binding type"), std::string_view::npos);
}

TEST(RhibindGroups, LayoutDescRejectsDuplicateBindings) {
    const duct::rhi::BindGroupLayoutEntry entries[2]{
        {
            .binding = 2,
            .type = duct::rhi::BindingType::UniformBuffer,
            .stages = duct::rhi::ShaderStageMask::Vertex,
            .count = 1,
        },
        {
            .binding = 2,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .stages = duct::rhi::ShaderStageMask::Fragment,
            .count = 1,
        },
    };
    const duct::rhi::BindGroupLayoutDesc desc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(entries),
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
}

TEST(RhibindGroups, RegisterRangesRejectOverlapAndOverflowButAllowAdjacency) {
    using namespace duct::rhi;
    for (const auto type : {BindingType::UniformBuffer, BindingType::CombinedImageSampler}) {
        std::array entries{BindGroupLayoutEntry{1, type, ShaderStageMask::Fragment, 4},
                           BindGroupLayoutEntry{2, type, ShaderStageMask::Fragment, 1}};
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsErr());
        entries[1].count = 4;
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsErr());
        std::reverse(entries.begin(), entries.end());
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsErr());
        entries = {BindGroupLayoutEntry{1, type, ShaderStageMask::Fragment, 4},
                   BindGroupLayoutEntry{5, type, ShaderStageMask::Fragment, 3}};
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsOk());
        entries[1].binding = 8;
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsOk());
    }
    const auto last = (std::numeric_limits<std::uint32_t>::max)();
    EXPECT_TRUE(
        Validate(BindGroupLayoutEntry{last, BindingType::UniformBuffer, ShaderStageMask::Vertex, 1})
            .IsOk());
    EXPECT_TRUE(
        Validate(BindGroupLayoutEntry{last, BindingType::UniformBuffer, ShaderStageMask::Vertex, 2})
            .IsErr());
    EXPECT_TRUE(Validate(BindGroupLayoutEntry{1, BindingType::CombinedImageSampler,
                                              ShaderStageMask::Fragment, last})
                    .IsOk());
    EXPECT_TRUE(Validate(BindGroupLayoutEntry{2, BindingType::CombinedImageSampler,
                                              ShaderStageMask::Fragment, last})
                    .IsErr());
}

TEST(RhibindGroups, RegisterOverlapUsesNativeVisibilityAndRegisterNamespaces) {
    using namespace duct::rhi;
    for (const auto type : {BindingType::UniformBuffer, BindingType::CombinedImageSampler}) {
        std::array entries{BindGroupLayoutEntry{1, type, ShaderStageMask::Vertex, 4},
                           BindGroupLayoutEntry{2, type, ShaderStageMask::Fragment, 4}};
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsOk());
        entries[0].stages = ShaderStageMask::Vertex | ShaderStageMask::Fragment;
        entries[1].stages = ShaderStageMask::Compute;
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsErr());
        entries[0].stages = ShaderStageMask::Compute;
        entries[1].stages = ShaderStageMask::Vertex;
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsErr());
        entries[0].type = BindingType::UniformBuffer;
        entries[1].type = BindingType::CombinedImageSampler;
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsOk());
        entries[1].binding = entries[0].binding;
        EXPECT_TRUE(Validate(BindGroupLayoutDesc{entries}).IsErr());
    }
}

TEST(RhibindGroups, UpdateBindGroupRejectsBindingMissingFromLayout) {
    duct::tests::rendering::MockDevice device;
    const duct::rhi::BindGroupLayoutEntry binding{
        .binding = 0,
        .type = duct::rhi::BindingType::UniformBuffer,
        .stages = duct::rhi::ShaderStageMask::Vertex,
    };
    const duct::rhi::BindGroupLayoutDesc layoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(&binding, 1),
    };
    const auto layout = std::move(device.CreateBindGroupLayout(layoutDesc)).Unwrap();
    const auto bindGroup = std::move(device.AllocateBindGroup(layout)).Unwrap();

    const duct::rhi::BufferDesc bufferDesc{
        .size = 16,
        .usage = duct::rhi::BufferUsage::Uniform,
        .memoryUsage = duct::rhi::MemoryUsage::CpuToGpu,
    };
    const auto buffer = std::move(device.CreateBuffer(bufferDesc)).Unwrap();
    const duct::rhi::BindGroupWrite write{
        .bindGroup = bindGroup,
        .binding = 1,
        .type = duct::rhi::BindingType::UniformBuffer,
        .buffer = {.buffer = buffer, .offset = 0, .range = 16},
    };

    const auto result =
        device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&write, 1));
    EXPECT_TRUE(result.IsErr());
}

TEST(RhibindGroups, ArrayWritesRetainElementIdentityAndRejectTheWholeInvalidBatch) {
    using namespace duct::rhi;
    duct::tests::rendering::MockDevice device;
    const BindGroupLayoutEntry entry{1, BindingType::UniformBuffer, ShaderStageMask::Vertex, 2};
    const auto layout = device.CreateBindGroupLayout({std::span{&entry, 1}}).Unwrap();
    const auto group = device.AllocateBindGroup(layout).Unwrap();
    const auto buffer =
        device
            .CreateBuffer(
                {.size = 16, .usage = BufferUsage::Uniform, .memoryUsage = MemoryUsage::CpuToGpu})
            .Unwrap();
    BindGroupWrite write{.bindGroup = group,
                         .binding = 1,
                         .arrayElement = 1,
                         .type = BindingType::UniformBuffer,
                         .buffer = {.buffer = buffer, .range = 16}};
    ASSERT_TRUE(device.UpdateBindGroup(std::span{&write, 1}).IsOk());
    ASSERT_EQ(device.GetBindGroupWrites(group).size(), 1U);
    EXPECT_EQ(device.GetBindGroupWrites(group)[0].arrayElement, 1U);
    std::array batch{write, write};
    batch[0].arrayElement = 0;
    batch[1].arrayElement = 2;
    EXPECT_TRUE(device.UpdateBindGroup(batch).IsErr());
    ASSERT_EQ(device.GetBindGroupWrites(group).size(), 1U);
    EXPECT_EQ(device.GetBindGroupWrites(group)[0].arrayElement, 1U);
}

TEST(RhibindGroups, UpdateBindGroupRejectsLayoutTypeMismatch) {
    duct::tests::rendering::MockDevice device;
    const duct::rhi::BindGroupLayoutEntry binding{
        .binding = 0,
        .type = duct::rhi::BindingType::UniformBuffer,
        .stages = duct::rhi::ShaderStageMask::Vertex,
    };
    const duct::rhi::BindGroupLayoutDesc layoutDesc{
        .bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(&binding, 1),
    };
    const auto layout = std::move(device.CreateBindGroupLayout(layoutDesc)).Unwrap();
    const auto bindGroup = std::move(device.AllocateBindGroup(layout)).Unwrap();

    const duct::rhi::BindGroupWrite write{
        .bindGroup = bindGroup,
        .binding = 0,
        .type = duct::rhi::BindingType::CombinedImageSampler,
    };

    const auto result =
        device.UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite>(&write, 1));
    EXPECT_TRUE(result.IsErr());
}

TEST(RhibindGroups, ViewportDefaults) {
    const duct::rhi::Viewport vp;
    EXPECT_TRUE(vp.x == 0.0f);
    EXPECT_TRUE(vp.y == 0.0f);
    EXPECT_TRUE(vp.width == 0.0f);
    EXPECT_TRUE(vp.height == 0.0f);
    EXPECT_TRUE(vp.minDepth == 0.0f);
    EXPECT_TRUE(vp.maxDepth == 1.0f);
}

TEST(RhibindGroups, ViewportCustom) {
    const duct::rhi::Viewport vp{100.0f, 200.0f, 800.0f, 600.0f, 0.1f, 0.9f};
    EXPECT_TRUE(vp.x == 100.0f);
    EXPECT_TRUE(vp.y == 200.0f);
    EXPECT_TRUE(vp.width == 800.0f);
    EXPECT_TRUE(vp.height == 600.0f);
    EXPECT_TRUE(vp.minDepth == 0.1f);
    EXPECT_TRUE(vp.maxDepth == 0.9f);
}

TEST(RhibindGroups, ScissorRectDefaults) {
    const duct::rhi::ScissorRect rect;
    EXPECT_TRUE(rect.x == 0);
    EXPECT_TRUE(rect.y == 0);
    EXPECT_TRUE(rect.width == 0);
    EXPECT_TRUE(rect.height == 0);
}

TEST(RhibindGroups, ScissorRectCustom) {
    const duct::rhi::ScissorRect rect{10, 20, 800, 600};
    EXPECT_TRUE(rect.x == 10);
    EXPECT_TRUE(rect.y == 20);
    EXPECT_TRUE(rect.width == 800);
    EXPECT_TRUE(rect.height == 600);
}

TEST(RhibindGroups, RenderingInfoDefaults) {
    const duct::rhi::RenderingInfo info;
    EXPECT_TRUE(info.renderWidth == 0);
    EXPECT_TRUE(info.renderHeight == 0);
    EXPECT_TRUE(info.transitionPolicy == duct::rhi::RenderingTransitionPolicy::Automatic);
    EXPECT_TRUE(info.colorAttachment.target.kind ==
                duct::rhi::RenderingAttachmentTargetKind::PresentationTarget);
    EXPECT_TRUE(!info.colorAttachment.target.presentationTarget.IsValid());
    EXPECT_TRUE(!info.colorAttachment.target.texture.IsValid());
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::Undefined);
    EXPECT_TRUE(info.colorAttachment.finalState == duct::rhi::ResourceState::Present);
}

TEST(RhibindGroups, RhiApiVersionIsExplicit) {
    EXPECT_EQ(duct::rhi::kApiVersion, 13U);
}

TEST(RhibindGroups, RenderingInfoCustom) {
    const duct::rhi::RenderingInfo info{
        .colorAttachment =
            {
                .format = duct::rhi::Format::B8G8R8A8_UNorm,
                .clearColor = {0.1f, 0.2f, 0.3f, 1.0f},
            },
        .renderWidth = 1920,
        .renderHeight = 1080,
    };
    EXPECT_TRUE(info.renderWidth == 1920);
    EXPECT_TRUE(info.renderHeight == 1080);
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::B8G8R8A8_UNorm);
}

TEST(RhibindGroups, RenderingInfoTextureTarget) {
    const duct::rhi::TextureHandle texture{4, 1};
    const duct::rhi::RenderingInfo info{
        .colorAttachment =
            {
                .target = {.kind = duct::rhi::RenderingAttachmentTargetKind::Texture,
                           .texture = texture},
                .format = duct::rhi::Format::R16G16B16A16_SFloat,
                .finalState = duct::rhi::ResourceState::ShaderRead,
            },
        .renderWidth = 1280,
        .renderHeight = 720,
    };
    EXPECT_TRUE(info.colorAttachment.target.kind ==
                duct::rhi::RenderingAttachmentTargetKind::Texture);
    EXPECT_TRUE(info.colorAttachment.target.texture == texture);
    EXPECT_TRUE(info.colorAttachment.finalState == duct::rhi::ResourceState::ShaderRead);
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::R16G16B16A16_SFloat);
}

TEST(RhibindGroups, RenderingDepthAttachmentDefaults) {
    const duct::rhi::RenderingDepthAttachment depth;
    EXPECT_TRUE(depth.format == duct::rhi::Format::Undefined);
    EXPECT_TRUE(depth.clearDepth == 1.0f);
    EXPECT_TRUE(depth.loadOp == duct::rhi::LoadOp::Clear);
    EXPECT_TRUE(depth.storeOp == duct::rhi::StoreOp::DontCare);
    EXPECT_TRUE(depth.finalState == duct::rhi::ResourceState::DepthWrite);
}

TEST(RhibindGroups, RenderingInfoHasDepthDefaultsFalse) {
    const duct::rhi::RenderingInfo info;
    EXPECT_TRUE(!info.hasDepth);
    // Existing color defaults preserved.
    EXPECT_TRUE(info.renderWidth == 0);
    EXPECT_TRUE(info.renderHeight == 0);
    EXPECT_TRUE(info.colorAttachment.target.kind ==
                duct::rhi::RenderingAttachmentTargetKind::PresentationTarget);
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::Undefined);
    EXPECT_TRUE(info.colorAttachment.finalState == duct::rhi::ResourceState::Present);
}

TEST(RhibindGroups, StorageBufferRequiresStructuredRangeAndGpuStorage) {
    using namespace duct::rhi;
    BindGroupLayoutEntry entry{.type = BindingType::StorageBuffer,
                               .stages = ShaderStageMask::Compute};
    EXPECT_TRUE(Validate(entry).IsOk());
    entry.stages = ShaderStageMask::Fragment;
    EXPECT_TRUE(Validate(entry).IsErr());
    const BufferInfo info{
        .size = 256, .usage = BufferUsage::Storage, .memoryUsage = MemoryUsage::GpuOnly};
    BufferBinding binding{.buffer = {1, 1}, .offset = 16, .range = 128, .stride = 16};
    EXPECT_TRUE(ValidateStorageBinding(binding, info).IsOk());
    for (const auto stride : {0U, 3U, 2052U}) {
        auto invalid = binding;
        invalid.stride = stride;
        EXPECT_TRUE(ValidateStorageBinding(invalid, info).IsErr());
    }
    auto invalid = binding;
    invalid.offset = (std::numeric_limits<std::uint64_t>::max)();
    EXPECT_TRUE(ValidateStorageBinding(invalid, info).IsErr());
    invalid = binding;
    invalid.range = 256;
    EXPECT_TRUE(ValidateStorageBinding(invalid, info).IsErr());
    auto wrongMemory = info;
    wrongMemory.memoryUsage = MemoryUsage::GpuToCpu;
    EXPECT_TRUE(ValidateStorageBinding(binding, wrongMemory).IsErr());
    auto wrongUsage = info;
    wrongUsage.usage = BufferUsage::Uniform;
    EXPECT_TRUE(ValidateStorageBinding(binding, wrongUsage).IsErr());
}

TEST(RhibindGroups, TypedArraysUseSeparateRegistersAndRequireExclusiveFloat2dPayloads) {
    using namespace duct::rhi;
    constexpr auto fragment = ShaderStageMask::Fragment;
    auto entries =
        std::array{BindGroupLayoutEntry{0, BindingType::ReadOnlyStorageBuffer, fragment, 1},
                   BindGroupLayoutEntry{1, BindingType::SampledTexture, fragment, 4096,
                                        SampledViewClass::Float2D},
                   BindGroupLayoutEntry{2, BindingType::Sampler, fragment, 256}};
    EXPECT_TRUE(
        Validate(BindGroupLayoutDesc{.bindings = entries, .mode = DescriptorLayoutMode::Indexed})
            .IsOk());
    entries[2].type = BindingType::CombinedImageSampler;
    EXPECT_TRUE(
        Validate(BindGroupLayoutDesc{.bindings = entries, .mode = DescriptorLayoutMode::Indexed})
            .IsErr());
    entries[2] = {2, BindingType::ReadOnlyStorageBuffer, fragment, 1};
    EXPECT_TRUE(Validate(BindGroupLayoutDesc{.bindings = entries}).IsErr());

    BindGroupWrite write{.type = BindingType::SampledTexture, .sampledTexture = {{1, 1}}};
    EXPECT_TRUE(ValidatePayload(write).IsOk());
    write.sampler.sampler = {2, 1};
    EXPECT_TRUE(ValidatePayload(write).IsErr());
    write.sampler = {};
    write.sampledTexture.texture = {};
    EXPECT_TRUE(ValidatePayload(write).IsErr());

    const TextureInfo texture{.width = 8,
                              .height = 8,
                              .depth = 1,
                              .mipLevels = 1,
                              .arrayLayers = 1,
                              .format = Format::R8G8B8A8_UNorm,
                              .usage = TextureUsage::Sampled};
    EXPECT_TRUE(ValidateSampledView(texture, SampledViewClass::Float2D).IsOk());
    auto modified = texture;
    modified.samples = 2;
    EXPECT_TRUE(ValidateSampledView(modified, SampledViewClass::Float2D).IsErr());
    modified = texture;
    modified.arrayLayers = 2;
    EXPECT_TRUE(ValidateSampledView(modified, SampledViewClass::Float2D).IsErr());
    modified = texture;
    modified.format = Format::D32_SFloat;
    EXPECT_TRUE(ValidateSampledView(modified, SampledViewClass::Float2D).IsErr());
    modified = texture;
    modified.usage = TextureUsage::Storage;
    EXPECT_TRUE(ValidateSampledView(modified, SampledViewClass::Float2D).IsErr());
}

} // namespace
