#include "engine/rendering/rhi/rhi_barrier_batch.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/rhi/rhi_validation_diagnostics_internal.h"

#include <cmath>
#include <gtest/gtest.h>
#include <memory>
#include <string_view>
#include <vector>

namespace {

TEST(RhiTypes, ClearColorDefaults) {
    const duct::rhi::ClearColor c;
    EXPECT_TRUE(std::fabs(c.r - 0.05f) < 0.001f);
    EXPECT_TRUE(std::fabs(c.g - 0.08f) < 0.001f);
    EXPECT_TRUE(std::fabs(c.b - 0.12f) < 0.001f);
    EXPECT_TRUE(std::fabs(c.a - 1.0f) < 0.001f);
}

TEST(RhiTypes, ClearColorCustom) {
    const duct::rhi::ClearColor c{0.2f, 0.4f, 0.6f, 0.8f};
    EXPECT_TRUE(std::fabs(c.r - 0.2f) < 0.001f);
    EXPECT_TRUE(std::fabs(c.g - 0.4f) < 0.001f);
    EXPECT_TRUE(std::fabs(c.b - 0.6f) < 0.001f);
    EXPECT_TRUE(std::fabs(c.a - 0.8f) < 0.001f);
}

TEST(RhiTypes, RHIConfigDefaults) {
    const duct::rhi::Config cfg;
    EXPECT_EQ(cfg.validationPolicy, duct::rhi::ValidationPolicy::Optional);
    EXPECT_TRUE(cfg.enableGpuBasedValidation);
    EXPECT_TRUE(cfg.enableDebugLabels);
    EXPECT_TRUE(cfg.maxFramesInFlight == 2);
    EXPECT_TRUE(cfg.preferredPresentMode == duct::rhi::PresentMode::Mailbox);
    EXPECT_TRUE(cfg.preferredBackend == duct::rhi::Backend::Vulkan);
    EXPECT_EQ(cfg.descriptorHeapBudget.viewDescriptors, 4096u);
    EXPECT_EQ(cfg.descriptorHeapBudget.samplerDescriptors, 1024u);
}

TEST(RhiTypes, RHIConfigCustom) {
    const duct::rhi::Config cfg{
        .validationPolicy = duct::rhi::ValidationPolicy::Disabled,
        .enableDebugLabels = false,
        .maxFramesInFlight = 3,
        .preferredPresentMode = duct::rhi::PresentMode::Immediate,
        .preferredBackend = duct::rhi::Backend::D3D12,
        .descriptorHeapBudget =
            duct::rhi::DescriptorHeapBudget{
                .viewDescriptors = 64,
                .samplerDescriptors = 16,
            },
    };
    EXPECT_EQ(cfg.validationPolicy, duct::rhi::ValidationPolicy::Disabled);
    EXPECT_TRUE(!cfg.enableDebugLabels);
    EXPECT_TRUE(cfg.maxFramesInFlight == 3);
    EXPECT_TRUE(cfg.preferredPresentMode == duct::rhi::PresentMode::Immediate);
    EXPECT_TRUE(cfg.preferredBackend == duct::rhi::Backend::D3D12);
    EXPECT_EQ(cfg.descriptorHeapBudget.viewDescriptors, 64u);
    EXPECT_EQ(cfg.descriptorHeapBudget.samplerDescriptors, 16u);
}

TEST(RhiTypes, BackendEnum) {
    EXPECT_TRUE(static_cast<int>(duct::rhi::Backend::Vulkan) == 0);
    EXPECT_TRUE(static_cast<int>(duct::rhi::Backend::D3D12) == 1);
}

TEST(RhiTypes, FormatEnum) {
    using duct::rhi::Format;
    EXPECT_TRUE(static_cast<int>(Format::Undefined) == 0);
    EXPECT_TRUE(static_cast<int>(Format::B8G8R8A8_UNorm) == 1);
    EXPECT_TRUE(static_cast<int>(Format::R8G8B8A8_UNorm) == 2);
    EXPECT_TRUE(static_cast<int>(Format::B8G8R8A8_SRGB) == 3);
    EXPECT_TRUE(static_cast<int>(Format::R8G8B8A8_SRGB) == 4);
}

TEST(RhiTypes, IsDepthFormat) {
    using duct::rhi::Format;
    using duct::rhi::IsDepthFormat;
    // Depth formats (both depth-only, no stencil aspect).
    EXPECT_TRUE(IsDepthFormat(Format::D32_SFloat));
    EXPECT_TRUE(IsDepthFormat(Format::D16_UNorm));
    // Color formats are not depth.
    EXPECT_TRUE(!IsDepthFormat(Format::Undefined));
    EXPECT_TRUE(!IsDepthFormat(Format::B8G8R8A8_UNorm));
    EXPECT_TRUE(!IsDepthFormat(Format::R8G8B8A8_UNorm));
    EXPECT_TRUE(!IsDepthFormat(Format::B8G8R8A8_SRGB));
    EXPECT_TRUE(!IsDepthFormat(Format::R8G8B8A8_SRGB));
    EXPECT_TRUE(!IsDepthFormat(Format::R16G16B16A16_SFloat));
}

TEST(RhiTypes, PresentModeEnum) {
    using duct::rhi::PresentMode;
    EXPECT_TRUE(static_cast<int>(PresentMode::Immediate) == 0);
    EXPECT_TRUE(static_cast<int>(PresentMode::Fifo) == 1);
    EXPECT_TRUE(static_cast<int>(PresentMode::Mailbox) == 2);
}

TEST(RhiTypes, BackendName) {
    EXPECT_TRUE(std::string_view(duct::rhi::BackendName(duct::rhi::Backend::Vulkan)) == "Vulkan");
    EXPECT_TRUE(std::string_view(duct::rhi::BackendName(duct::rhi::Backend::D3D12)) == "D3D12");
}

TEST(RhiValidationDiagnostics, CollectorPreservesCountsAndRejectsOverflowAsClean) {
    auto collector = std::make_shared<duct::rhi::detail::ValidationDiagnosticsCollector>(
        duct::rhi::Backend::Vulkan, duct::rhi::ValidationPolicy::Required, 1);
    duct::rhi::ValidationDiagnosticsHandle readOnly = collector;

    collector->SetFacilityActive(duct::rhi::ValidationFacility::VulkanValidationLayer);
    collector->RecordMessage(duct::rhi::ValidationMessageSeverity::Warning, "first");
    collector->RecordMessage(duct::rhi::ValidationMessageSeverity::Error, "second");

    auto live = readOnly->CaptureReport();
    EXPECT_FALSE(live.finalized);
    EXPECT_EQ(live.warningCount, 1U);
    EXPECT_EQ(live.errorCount, 1U);
    EXPECT_EQ(live.droppedMessageCount, 1U);
    EXPECT_TRUE(live.overflowed);
    ASSERT_EQ(live.messages.size(), 1U);
    EXPECT_EQ(live.messages.front().message, "first");
    EXPECT_TRUE(live.HasFacility(duct::rhi::ValidationFacility::VulkanValidationLayer));
    EXPECT_FALSE(live.IsClean());

    collector->Finalize();
    const auto finalized = readOnly->CaptureReport();
    EXPECT_TRUE(finalized.finalized);
    EXPECT_FALSE(finalized.IsClean());
}

TEST(RhiValidationDiagnostics, CleanRequiresFinalizedTeardownSnapshot) {
    auto collector = std::make_shared<duct::rhi::detail::ValidationDiagnosticsCollector>(
        duct::rhi::Backend::Vulkan, duct::rhi::ValidationPolicy::Optional);
    const duct::rhi::ValidationDiagnosticsHandle readOnly = collector;

    EXPECT_FALSE(readOnly->CaptureReport().IsClean());
    collector->Finalize();
    EXPECT_TRUE(readOnly->CaptureReport().IsClean());
}

TEST(RhiValidationDiagnostics, RequiredVulkanPolicyNeedsCompleteBaselineFacilities) {
    auto collector = std::make_shared<duct::rhi::detail::ValidationDiagnosticsCollector>(
        duct::rhi::Backend::Vulkan, duct::rhi::ValidationPolicy::Required);

    collector->SetFacilityActive(duct::rhi::ValidationFacility::VulkanValidationLayer);
    collector->SetFacilityActive(duct::rhi::ValidationFacility::VulkanDebugUtils);
    collector->Finalize();
    EXPECT_FALSE(collector->CaptureReport().IsClean());

    auto complete = std::make_shared<duct::rhi::detail::ValidationDiagnosticsCollector>(
        duct::rhi::Backend::Vulkan, duct::rhi::ValidationPolicy::Required);
    complete->SetFacilityActive(duct::rhi::ValidationFacility::VulkanValidationLayer);
    complete->SetFacilityActive(duct::rhi::ValidationFacility::VulkanDebugUtils);
    complete->SetFacilityActive(duct::rhi::ValidationFacility::VulkanDebugMessenger);
    complete->Finalize();
    EXPECT_TRUE(complete->CaptureReport().IsClean());
}

TEST(RhiValidationDiagnostics, RequiredD3D12PolicyNeedsInfoQueueAndDxgiTeardownFacilities) {
    auto incomplete = std::make_shared<duct::rhi::detail::ValidationDiagnosticsCollector>(
        duct::rhi::Backend::D3D12, duct::rhi::ValidationPolicy::Required);
    incomplete->SetFacilityActive(duct::rhi::ValidationFacility::D3D12DebugLayer);
    incomplete->SetFacilityActive(duct::rhi::ValidationFacility::D3D12InfoQueue);
    incomplete->Finalize();
    EXPECT_FALSE(incomplete->CaptureReport().IsClean());

    auto complete = std::make_shared<duct::rhi::detail::ValidationDiagnosticsCollector>(
        duct::rhi::Backend::D3D12, duct::rhi::ValidationPolicy::Required);
    complete->SetFacilityActive(duct::rhi::ValidationFacility::D3D12DebugLayer);
    complete->SetFacilityActive(duct::rhi::ValidationFacility::D3D12InfoQueue);
    complete->SetFacilityActive(duct::rhi::ValidationFacility::DxgiDebug);
    complete->Finalize();
    EXPECT_TRUE(complete->CaptureReport().IsClean());
}

TEST(RhiValidationDiagnostics, ExplicitNativeQueueDropsInvalidateCleanEvidence) {
    auto collector = std::make_shared<duct::rhi::detail::ValidationDiagnosticsCollector>(
        duct::rhi::Backend::D3D12, duct::rhi::ValidationPolicy::Optional);

    collector->RecordDroppedMessages(3);
    collector->Finalize();

    const auto report = collector->CaptureReport();
    EXPECT_EQ(report.droppedMessageCount, 3U);
    EXPECT_TRUE(report.overflowed);
    EXPECT_FALSE(report.IsClean());
}

// --- RHI Handle tests ---

template <typename Handle> void TestHandleType() {
    // Default-constructed handle is invalid
    const Handle h;
    EXPECT_TRUE(!h.IsValid());
    EXPECT_TRUE(!h);
    EXPECT_TRUE(h.index == Handle::kInvalidIndex);
    EXPECT_TRUE(h.generation == 0);

    // Constructed with index+generation is valid
    const Handle h2(5, 1);
    EXPECT_TRUE(h2.IsValid());
    EXPECT_TRUE(h2);
    EXPECT_TRUE(h2.index == 5);
    EXPECT_TRUE(h2.generation == 1);

    // Two handles with same index+generation are equal
    const Handle h3(5, 1);
    EXPECT_TRUE(h2 == h3);
    EXPECT_TRUE(!(h2 != h3));

    // Two handles with different index are NOT equal
    const Handle h4(6, 1);
    EXPECT_TRUE(h2 != h4);
    EXPECT_TRUE(!(h2 == h4));

    // Two handles with same index but different generation are NOT equal
    const Handle h5(5, 2);
    EXPECT_TRUE(h2 != h5);
    EXPECT_TRUE(!(h2 == h5));

    // Reset() makes handle invalid
    Handle h6(10, 3);
    EXPECT_TRUE(h6.IsValid());
    h6.Reset();
    EXPECT_TRUE(!h6.IsValid());
    EXPECT_TRUE(!h6);
    EXPECT_TRUE(h6.index == Handle::kInvalidIndex);

    // Destroy/recreate scenario: old handle should NOT equal new handle
    const Handle oldHandle(5, 1);
    const Handle newHandle(5, 2); // same index, new generation after destroy+recreate
    EXPECT_TRUE(oldHandle != newHandle);

    // Hash: same handle produces same hash
    const std::size_t hash1 = duct::rhi::Hash(h2);
    const std::size_t hash2 = duct::rhi::Hash(h3);
    EXPECT_TRUE(hash1 == hash2);

    // Hash: different handles produce different hash (basic smoke)
    const std::size_t hash3 = duct::rhi::Hash(h4);
    EXPECT_TRUE(hash1 != hash3);

    // Hash: invalid handles produce consistent hash
    const Handle invalid1;
    const Handle invalid2;
    EXPECT_TRUE(duct::rhi::Hash(invalid1) == duct::rhi::Hash(invalid2));
}

TEST(RhiTypes, BufferHandle) {
    TestHandleType<duct::rhi::BufferHandle>();
}
TEST(RhiTypes, TextureHandle) {
    TestHandleType<duct::rhi::TextureHandle>();
}
TEST(RhiTypes, SamplerHandle) {
    TestHandleType<duct::rhi::SamplerHandle>();
}
TEST(RhiTypes, ShaderHandle) {
    TestHandleType<duct::rhi::ShaderHandle>();
}
TEST(RhiTypes, PipelineHandle) {
    TestHandleType<duct::rhi::PipelineHandle>();
}
TEST(RhiTypes, BindGroupHandle) {
    TestHandleType<duct::rhi::BindGroupHandle>();
}
TEST(RhiTypes, BindGroupLayoutHandle) {
    TestHandleType<duct::rhi::BindGroupLayoutHandle>();
}
TEST(RhiTypes, CommandListHandle) {
    TestHandleType<duct::rhi::CommandListHandle>();
}

TEST(RhiTypes, HandleTypeSafety) {
    // BufferHandle and TextureHandle are distinct types — cannot be compared
    const duct::rhi::BufferHandle buf(1, 0);
    const duct::rhi::TextureHandle tex(1, 0);
    // These are different types; the following would not compile:
    // EXPECT_TRUE(buf == tex); // compile error
    (void)buf;
    (void)tex;
}

TEST(RhiTypes, VertexFormatEnum) {
    using duct::rhi::VertexFormat;
    EXPECT_TRUE(static_cast<int>(VertexFormat::Undefined) == 0);
    EXPECT_TRUE(static_cast<int>(VertexFormat::Float32) == 1);
    EXPECT_TRUE(static_cast<int>(VertexFormat::Float32x2) == 2);
    EXPECT_TRUE(static_cast<int>(VertexFormat::Float32x3) == 3);
    EXPECT_TRUE(static_cast<int>(VertexFormat::Float32x4) == 4);
}

TEST(RhiTypes, PrimitiveTopologyEnum) {
    using duct::rhi::PrimitiveTopology;
    EXPECT_TRUE(static_cast<int>(PrimitiveTopology::TriangleList) == 0);
    EXPECT_TRUE(static_cast<int>(PrimitiveTopology::LineList) == 1);
}

TEST(RhiTypes, LoadOpEnum) {
    using duct::rhi::LoadOp;
    EXPECT_TRUE(static_cast<int>(LoadOp::Load) == 0);
    EXPECT_TRUE(static_cast<int>(LoadOp::Clear) == 1);
    EXPECT_TRUE(static_cast<int>(LoadOp::DontCare) == 2);
}

TEST(RhiTypes, StoreOpEnum) {
    using duct::rhi::StoreOp;
    EXPECT_TRUE(static_cast<int>(StoreOp::Store) == 0);
    EXPECT_TRUE(static_cast<int>(StoreOp::DontCare) == 1);
}

TEST(RhiTypes, ShaderStageEnum) {
    using duct::rhi::ShaderStage;
    EXPECT_TRUE(static_cast<int>(ShaderStage::Vertex) == 0);
    EXPECT_TRUE(static_cast<int>(ShaderStage::Fragment) == 1);
    EXPECT_TRUE(static_cast<int>(ShaderStage::Compute) == 2);
}

TEST(RhiTypes, RenderingColorAttachmentDefaults) {
    const duct::rhi::RenderingColorAttachment a;
    EXPECT_TRUE(a.format == duct::rhi::Format::Undefined);
    EXPECT_TRUE(a.loadOp == duct::rhi::LoadOp::Clear);
    EXPECT_TRUE(a.storeOp == duct::rhi::StoreOp::Store);
}

TEST(RhiTypes, RenderingColorAttachmentCustomLoadStore) {
    duct::rhi::RenderingColorAttachment a;
    a.loadOp = duct::rhi::LoadOp::Load;
    a.storeOp = duct::rhi::StoreOp::DontCare;
    EXPECT_TRUE(a.loadOp == duct::rhi::LoadOp::Load);
    EXPECT_TRUE(a.storeOp == duct::rhi::StoreOp::DontCare);
    // clearColor defaults should still hold
    EXPECT_TRUE(std::fabs(a.clearColor.r - 0.05f) < 0.001f);
}

TEST(RhiBarrierBatch, RepeatedHandleStartsANewSegment) {
    using duct::rhi::BarrierBatchKey;
    using duct::rhi::BarrierBatchKind;
    using duct::rhi::BarrierBatchSegments;

    const BarrierBatchKey imageA{BarrierBatchKind::Image, 1};
    const BarrierBatchKey imageB{BarrierBatchKind::Image, 2};
    const BarrierBatchKey bufferB{BarrierBatchKind::Buffer, 2};

    const auto distinct = BarrierBatchSegments(std::vector{imageA, imageB});
    ASSERT_EQ(distinct.size(), 1U);
    EXPECT_EQ(distinct[0].first, 0U);
    EXPECT_EQ(distinct[0].second, 2U);

    const auto repeated = BarrierBatchSegments(std::vector{imageA, imageA});
    ASSERT_EQ(repeated.size(), 2U);
    EXPECT_EQ(repeated[0].first, 0U);
    EXPECT_EQ(repeated[0].second, 1U);
    EXPECT_EQ(repeated[1].first, 1U);
    EXPECT_EQ(repeated[1].second, 2U);

    const auto mixed = BarrierBatchSegments(std::vector{imageA, bufferB, imageA});
    ASSERT_EQ(mixed.size(), 2U);
    EXPECT_EQ(mixed[0].first, 0U);
    EXPECT_EQ(mixed[0].second, 2U);
    EXPECT_EQ(mixed[1].first, 2U);
    EXPECT_EQ(mixed[1].second, 3U);

    const auto sameAddressDifferentKind = BarrierBatchSegments(std::vector{imageB, bufferB});
    ASSERT_EQ(sameAddressDifferentKind.size(), 1U);
    EXPECT_EQ(sameAddressDifferentKind[0].first, 0U);
    EXPECT_EQ(sameAddressDifferentKind[0].second, 2U);

    const std::vector<duct::rhi::BarrierBatchKey> noKeys;
    EXPECT_TRUE(BarrierBatchSegments(noKeys).empty());
}

} // namespace
