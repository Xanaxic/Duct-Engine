// Unit tests for ImGuiTextureRegistry (spec §E1 "UiTextureHandle registry").
//
// Covered:
//   - stable UiTextureHandle from Register
//   - resize/update refreshes only the current safe slot's descriptor
//   - in-flight resize safety: other slots refreshed lazily, never the in-flight one
//   - stale id / generation mismatch -> explicit Err
//   - pack/unpack round-trip and invalid (0) reservation

#include "engine/ui/imgui_backend/imgui_texture_registry.h"

#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <limits>

namespace duct::imgui_backend::detail {

struct ImGuiTextureRegistryTestAccess {
    static void SetNextGeneration(ImGuiTextureRegistry& registry, std::uint64_t generation) {
        registry.nextGeneration_ = generation;
    }
};

} // namespace duct::imgui_backend::detail

namespace {

using duct::imgui_backend::ImGuiTextureRegistry;
using duct::tests::rendering::MockDevice;
using duct::ui_runtime::UiTextureHandle;

// Helper: create a valid texture + sampler pair on the mock device.
struct TexPair {
    duct::rhi::TextureHandle texture;
    duct::rhi::SamplerHandle sampler;
};

auto MakeTexPair(MockDevice& device) -> TexPair {
    duct::rhi::TextureDesc texDesc{};
    texDesc.width = 4;
    texDesc.height = 4;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto tex = device.CreateTexture(texDesc);
    EXPECT_TRUE(tex.IsOk());

    duct::rhi::SamplerDesc samplerDesc{};
    auto sampler = device.CreateSampler(samplerDesc);
    EXPECT_TRUE(sampler.IsOk());

    return {tex.Unwrap(), sampler.Unwrap()};
}

TEST(ImGuiTextureRegistry, PackUnpackRoundTrip) {
    const UiTextureHandle id{3, 7};
    const std::uint64_t packed = id.Pack();
    const UiTextureHandle back = UiTextureHandle::Unpack(packed);
    EXPECT_EQ(back.index, 3u);
    EXPECT_EQ(back.generation, 7u);
    EXPECT_TRUE(back.IsValid());
}

TEST(ImGuiTextureRegistry, InvalidIdPacksToZero) {
    const UiTextureHandle invalid{};
    EXPECT_FALSE(invalid.IsValid());
    EXPECT_EQ(invalid.Pack(), 0u);
    // ImTextureID_Invalid is 0; a valid id must never pack to 0.
    const UiTextureHandle valid{1, 0};
    EXPECT_NE(valid.Pack(), 0u);
}

TEST(ImGuiTextureRegistry, RegisterReturnsStableId) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    auto pair = MakeTexPair(device);
    auto idResult = registry.Register(pair.texture, pair.sampler);
    ASSERT_TRUE(idResult.IsOk());
    const UiTextureHandle id = idResult.Unwrap();
    EXPECT_TRUE(id.IsValid());

    // Resolving for each frame slot returns a valid bind group.
    for (std::uint32_t slot = 0; slot < 2; ++slot) {
        auto resolved = registry.ResolveForFrame(id, slot, slot + 1);
        ASSERT_TRUE(resolved.IsOk()) << "slot " << slot;
        EXPECT_TRUE(resolved.Unwrap().IsValid());
    }
}

TEST(ImGuiTextureRegistry, RegisterAllocatesOneDescriptorPerFrame) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/3, /*maxTextures=*/2).IsOk());

    auto pair = MakeTexPair(device);
    auto id = registry.Register(pair.texture, pair.sampler);
    ASSERT_TRUE(id.IsOk());

    // Three distinct bind groups, each written once at registration.
    auto s0 = registry.ResolveForFrame(id.Unwrap(), 0, 1);
    auto s1 = registry.ResolveForFrame(id.Unwrap(), 1, 2);
    auto s2 = registry.ResolveForFrame(id.Unwrap(), 2, 3);
    ASSERT_TRUE(s0.IsOk() && s1.IsOk() && s2.IsOk());
    EXPECT_NE(s0.Unwrap().index, s1.Unwrap().index);
    EXPECT_NE(s1.Unwrap().index, s2.Unwrap().index);

    // Each bind group received exactly one write pointing at the registered texture.
    EXPECT_EQ(device.GetBindGroupWrites(s0.Unwrap()).size(), 1u);
    EXPECT_EQ(device.GetBindGroupWrites(s0.Unwrap())[0].image.texture.index, pair.texture.index);
}

TEST(ImGuiTextureRegistry, UpdateRefreshesOnlyCurrentSlot) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    auto first = MakeTexPair(device);
    auto idResult = registry.Register(first.texture, first.sampler);
    ASSERT_TRUE(idResult.IsOk());
    const UiTextureHandle id = idResult.Unwrap();

    const auto bindGroupSlot0 = registry.ResolveForFrame(id, 0, 1).Unwrap();
    const auto bindGroupSlot1 = registry.ResolveForFrame(id, 1, 2).Unwrap();

    // Update while frame slot 0 is the current safe slot.  Slot 1's descriptor
    // may still be referenced by an in-flight command list, so it must NOT be
    // rewritten now.
    auto second = MakeTexPair(device);
    ASSERT_TRUE(registry.Update(id, second.texture, second.sampler, /*currentFrameSlot=*/0).IsOk());

    // Slot 0: rewritten -> now points at the new texture (2 writes total).
    const auto writes0 = device.GetBindGroupWrites(bindGroupSlot0);
    ASSERT_EQ(writes0.size(), 2u);
    EXPECT_EQ(writes0.back().image.texture.index, second.texture.index);

    // Slot 1: untouched -> still 1 write, still old texture.
    const auto writes1 = device.GetBindGroupWrites(bindGroupSlot1);
    ASSERT_EQ(writes1.size(), 1u);
    EXPECT_EQ(writes1.back().image.texture.index, first.texture.index);
    // And the in-flight bind group was never freed.
    EXPECT_FALSE(device.GetBindGroupFreed(bindGroupSlot1.index));
}

TEST(ImGuiTextureRegistry, InFlightSlotRefreshedLazilyOnNextResolve) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    auto first = MakeTexPair(device);
    const UiTextureHandle id = registry.Register(first.texture, first.sampler).Unwrap();
    const auto bindGroupSlot1 = registry.ResolveForFrame(id, 1, 1).Unwrap();

    auto second = MakeTexPair(device);
    ASSERT_TRUE(registry.Update(id, second.texture, second.sampler, /*currentFrameSlot=*/0).IsOk());

    // Slot 1 still old until it next becomes current.
    EXPECT_EQ(device.GetBindGroupWrites(bindGroupSlot1).back().image.texture.index,
              first.texture.index);

    // Now slot 1 becomes the current slot: resolving refreshes it lazily.
    auto resolved = registry.ResolveForFrame(id, 1, 2);
    ASSERT_TRUE(resolved.IsOk());
    EXPECT_EQ(resolved.Unwrap().index,
              bindGroupSlot1.index); // same bind group, reused in place
    const auto writes1 = device.GetBindGroupWrites(bindGroupSlot1);
    ASSERT_EQ(writes1.size(), 2u);
    EXPECT_EQ(writes1.back().image.texture.index, second.texture.index);
}

TEST(ImGuiTextureRegistry, StaleGenerationReturnsError) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    auto pair = MakeTexPair(device);
    const UiTextureHandle id = registry.Register(pair.texture, pair.sampler).Unwrap();

    // Forge an id with a mismatched generation.
    const UiTextureHandle stale{id.index, id.generation + 100};
    EXPECT_TRUE(registry.ResolveForFrame(stale, 0, 1).IsErr());
    EXPECT_TRUE(registry.Update(stale, pair.texture, pair.sampler, 0).IsErr());
}

TEST(ImGuiTextureRegistry, ReinitializeDoesNotResurrectPreviousGenerationHandles) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/1).IsOk());

    const auto first = MakeTexPair(device);
    const UiTextureHandle oldHandle = registry.Register(first.texture, first.sampler).Unwrap();
    registry.Shutdown();

    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/1).IsOk());
    const auto second = MakeTexPair(device);
    const UiTextureHandle currentHandle =
        registry.Register(second.texture, second.sampler).Unwrap();

    EXPECT_EQ(currentHandle.index, oldHandle.index);
    EXPECT_NE(currentHandle.generation, oldHandle.generation);
    EXPECT_TRUE(registry.ResolveForFrame(oldHandle, 0, 1).IsErr());
    EXPECT_TRUE(registry.Update(oldHandle, second.texture, second.sampler, 0).IsErr());
    EXPECT_TRUE(registry.RequestUnregister(oldHandle).IsErr());
    EXPECT_TRUE(registry.ResolveForFrame(currentHandle, 0, 1).IsOk());
}

TEST(ImGuiTextureRegistry, GenerationExhaustionFailsInsteadOfAliasingStaleHandles) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/1, /*maxTextures=*/1).IsOk());
    duct::imgui_backend::detail::ImGuiTextureRegistryTestAccess::SetNextGeneration(
        registry, std::numeric_limits<std::uint32_t>::max());

    const auto lastPair = MakeTexPair(device);
    auto lastHandle = registry.Register(lastPair.texture, lastPair.sampler);
    ASSERT_TRUE(lastHandle.IsOk()) << lastHandle.GetError().Message();
    EXPECT_EQ(lastHandle.Unwrap().generation, std::numeric_limits<std::uint32_t>::max());
    ASSERT_TRUE(registry.RequestUnregister(lastHandle.Unwrap()).IsOk());

    const auto exhaustedPair = MakeTexPair(device);
    auto exhausted = registry.Register(exhaustedPair.texture, exhaustedPair.sampler);
    ASSERT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError().Code(), duct::ErrorCode::PoolExhausted);
}

TEST(ImGuiTextureRegistry, OutOfRangeIdReturnsError) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    EXPECT_TRUE(registry.ResolveForFrame(UiTextureHandle{}, 0, 1).IsErr()); // invalid (index 0)
    EXPECT_TRUE(registry.ResolveForFrame(UiTextureHandle{99, 1}, 0, 1).IsErr()); // out of range
}

TEST(ImGuiTextureRegistry, ResolveRejectsOutOfRangeFrameSlot) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    auto pair = MakeTexPair(device);
    const UiTextureHandle id = registry.Register(pair.texture, pair.sampler).Unwrap();
    EXPECT_TRUE(registry.ResolveForFrame(id, 2, 1).IsErr()); // slot >= framesInFlight
}

TEST(ImGuiTextureRegistry, RejectsInvalidHandlesOnRegister) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    EXPECT_TRUE(registry.Register(duct::rhi::TextureHandle{}, duct::rhi::SamplerHandle{}).IsErr());
}

TEST(ImGuiTextureRegistry, DefaultE7BudgetRejectsFourthTexture) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    // Default backend budget remains E7: font + viewport + icon atlas == 3 live textures.
    ASSERT_TRUE(
        registry
            .Initialize(device, /*framesInFlight=*/2, ImGuiTextureRegistry::kEditorTextureBudget)
            .IsOk());

    auto a = MakeTexPair(device);
    auto b = MakeTexPair(device);
    auto c = MakeTexPair(device);
    auto d = MakeTexPair(device);
    ASSERT_TRUE(registry.Register(a.texture, a.sampler).IsOk()); // 1: font
    ASSERT_TRUE(registry.Register(b.texture, b.sampler).IsOk()); // 2: viewport
    ASSERT_TRUE(registry.Register(c.texture, c.sampler).IsOk()); // 3: icon atlas

    // Fourth registration must be rejected — no silent pool growth.
    auto fourth = registry.Register(d.texture, d.sampler);
    ASSERT_TRUE(fourth.IsErr());
    EXPECT_EQ(fourth.GetError().Code(), duct::ErrorCode::DescriptorPoolExhausted);
}

TEST(ImGuiTextureRegistry, CustomBudgetAllowsConfiguredTextureCountOnly) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/5).IsOk());

    auto a = MakeTexPair(device);
    auto b = MakeTexPair(device);
    auto c = MakeTexPair(device);
    auto d = MakeTexPair(device);
    auto e = MakeTexPair(device);
    auto f = MakeTexPair(device);
    ASSERT_TRUE(registry.Register(a.texture, a.sampler).IsOk()); // 1: font
    ASSERT_TRUE(registry.Register(b.texture, b.sampler).IsOk()); // 2: viewport
    ASSERT_TRUE(registry.Register(c.texture, c.sampler).IsOk()); // 3: icon atlas
    ASSERT_TRUE(registry.Register(d.texture, d.sampler).IsOk()); // 4: extra DGUI texture
    ASSERT_TRUE(registry.Register(e.texture, e.sampler).IsOk()); // 5: extra DGUI texture

    auto sixth = registry.Register(f.texture, f.sampler);
    ASSERT_TRUE(sixth.IsErr());
    EXPECT_EQ(sixth.GetError().Code(), duct::ErrorCode::DescriptorPoolExhausted);
}

TEST(ImGuiTextureRegistry, ZeroMaxTexturesRejected) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    EXPECT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/0).IsErr());
}

TEST(ImGuiTextureRegistry, ResolveRejectsZeroRenderSerial) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    const auto pair = MakeTexPair(device);
    const UiTextureHandle id = registry.Register(pair.texture, pair.sampler).Unwrap();

    auto result = registry.ResolveForFrame(id, /*currentFrameSlot=*/0, /*renderFrameSerial=*/0);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ImGuiTextureRegistry, UnregisterWaitsForLastRealDrawRetirement) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    const auto pair = MakeTexPair(device);
    const UiTextureHandle id = registry.Register(pair.texture, pair.sampler).Unwrap();
    const auto bindGroup = registry
                               .ResolveForFrame(id, /*currentFrameSlot=*/0,
                                                /*renderFrameSerial=*/7)
                               .Unwrap();

    ASSERT_TRUE(registry.RequestUnregister(id).IsOk());
    EXPECT_TRUE(registry.ResolveForFrame(id, 0, 8).IsErr());
    EXPECT_FALSE(device.GetBindGroupFreed(bindGroup.index));

    registry.NotifyRenderFrameRetired(7);
    EXPECT_TRUE(device.GetBindGroupFreed(bindGroup.index));
}

TEST(ImGuiTextureRegistry, RetiredBeforeUnregisterReclaimsImmediatelyAndReusesSlot) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/1).IsOk());

    const auto first = MakeTexPair(device);
    const UiTextureHandle firstId = registry.Register(first.texture, first.sampler).Unwrap();
    const auto firstBindGroup = registry
                                    .ResolveForFrame(firstId, /*currentFrameSlot=*/0,
                                                     /*renderFrameSerial=*/3)
                                    .Unwrap();
    registry.NotifyRenderFrameRetired(3);

    ASSERT_TRUE(registry.RequestUnregister(firstId).IsOk());
    EXPECT_TRUE(device.GetBindGroupFreed(firstBindGroup.index));
    EXPECT_TRUE(registry.ResolveForFrame(firstId, 0, 4).IsErr());

    const auto second = MakeTexPair(device);
    const UiTextureHandle secondId = registry.Register(second.texture, second.sampler).Unwrap();
    EXPECT_EQ(secondId.index, firstId.index);
    EXPECT_NE(secondId.generation, firstId.generation);
}

TEST(ImGuiTextureRegistry, RetirementFrontierCollectsEveryEligiblePendingEntry) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    const auto first = MakeTexPair(device);
    const auto second = MakeTexPair(device);
    const UiTextureHandle firstId = registry.Register(first.texture, first.sampler).Unwrap();
    const UiTextureHandle secondId = registry.Register(second.texture, second.sampler).Unwrap();
    const auto firstBindGroup = registry.ResolveForFrame(firstId, 0, 4).Unwrap();
    const auto secondBindGroup = registry.ResolveForFrame(secondId, 1, 5).Unwrap();

    ASSERT_TRUE(registry.RequestUnregister(firstId).IsOk());
    ASSERT_TRUE(registry.RequestUnregister(secondId).IsOk());
    EXPECT_FALSE(device.GetBindGroupFreed(firstBindGroup.index));
    EXPECT_FALSE(device.GetBindGroupFreed(secondBindGroup.index));

    registry.NotifyRenderFrameRetired(5);
    EXPECT_TRUE(device.GetBindGroupFreed(firstBindGroup.index));
    EXPECT_TRUE(device.GetBindGroupFreed(secondBindGroup.index));
}

TEST(ImGuiTextureRegistry, CancellationRemovesOnlyExactSerialReference) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/1).IsOk());

    const auto pair = MakeTexPair(device);
    const UiTextureHandle id = registry.Register(pair.texture, pair.sampler).Unwrap();
    const auto bindGroup = registry.ResolveForFrame(id, 0, 1).Unwrap();
    ASSERT_TRUE(registry.ResolveForFrame(id, 1, 2).IsOk());
    ASSERT_TRUE(registry.RequestUnregister(id).IsOk());

    registry.NotifyRenderFrameCanceled(2);
    EXPECT_FALSE(device.GetBindGroupFreed(bindGroup.index));

    registry.NotifyRenderFrameRetired(1);
    EXPECT_TRUE(device.GetBindGroupFreed(bindGroup.index));
}

TEST(ImGuiTextureRegistry, ReplaceAllSlotsAfterDrainRefreshesEveryDescriptor) {
    MockDevice device;
    ImGuiTextureRegistry registry;
    ASSERT_TRUE(registry.Initialize(device, /*framesInFlight=*/2, /*maxTextures=*/2).IsOk());

    const auto first = MakeTexPair(device);
    const UiTextureHandle id = registry.Register(first.texture, first.sampler).Unwrap();
    const auto bindGroup0 = registry.ResolveForFrame(id, 0, 1).Unwrap();
    const auto bindGroup1 = registry.ResolveForFrame(id, 1, 2).Unwrap();
    const auto second = MakeTexPair(device);

    ASSERT_TRUE(registry.ReplaceAllSlotsAfterDrain(id, second.texture, second.sampler).IsOk());
    EXPECT_EQ(device.GetBindGroupWrites(bindGroup0).back().image.texture.index,
              second.texture.index);
    EXPECT_EQ(device.GetBindGroupWrites(bindGroup1).back().image.texture.index,
              second.texture.index);
}

} // namespace
