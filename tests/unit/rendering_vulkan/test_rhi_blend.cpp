#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/vulkan/vk_common.h"

#include <gtest/gtest.h>

namespace {

using duct::rhi::BlendFactor;
using duct::rhi::BlendOp;
using duct::rhi::ColorBlendState;
using duct::rhi::vulkan::ToVkColorBlendAttachment;

// ── ColorBlendState struct defaults ─────────────────────────────────

// Default-constructed ColorBlendState must have blendEnable = false.
// Existing pipelines that were created without explicit blend config must be unaffected.
TEST(RhiBlend, DefaultBlendDisabled) {
    const ColorBlendState state{};
    EXPECT_FALSE(state.blendEnable);
}

TEST(RhiBlend, DefaultBlendFactorsAreOneZero) {
    const ColorBlendState state{};
    EXPECT_EQ(state.srcColorBlendFactor, BlendFactor::One);
    EXPECT_EQ(state.dstColorBlendFactor, BlendFactor::Zero);
    EXPECT_EQ(state.colorBlendOp, BlendOp::Add);
    EXPECT_EQ(state.srcAlphaBlendFactor, BlendFactor::One);
    EXPECT_EQ(state.dstAlphaBlendFactor, BlendFactor::Zero);
    EXPECT_EQ(state.alphaBlendOp, BlendOp::Add);
}

// ── AlphaBlend() preset ──────────────────────────────────────────────

TEST(RhiBlend, AlphaBlendPresetEnablesBlend) {
    const ColorBlendState state = ColorBlendState::AlphaBlend();
    EXPECT_TRUE(state.blendEnable);
}

TEST(RhiBlend, AlphaBlendPresetColorFactors) {
    const ColorBlendState state = ColorBlendState::AlphaBlend();
    EXPECT_EQ(state.srcColorBlendFactor, BlendFactor::SrcAlpha);
    EXPECT_EQ(state.dstColorBlendFactor, BlendFactor::OneMinusSrcAlpha);
    EXPECT_EQ(state.colorBlendOp, BlendOp::Add);
}

TEST(RhiBlend, AlphaBlendPresetAlphaFactors) {
    const ColorBlendState state = ColorBlendState::AlphaBlend();
    EXPECT_EQ(state.srcAlphaBlendFactor, BlendFactor::One);
    EXPECT_EQ(state.dstAlphaBlendFactor, BlendFactor::OneMinusSrcAlpha);
    EXPECT_EQ(state.alphaBlendOp, BlendOp::Add);
}

// ── Vulkan mapping: default (disabled) ──────────────────────────────

TEST(RhiBlend, DefaultMapsToVkBlendDisabled) {
    const ColorBlendState state{};
    const VkPipelineColorBlendAttachmentState vk = ToVkColorBlendAttachment(state);
    EXPECT_EQ(vk.blendEnable, VK_FALSE);
}

TEST(RhiBlend, DefaultMapsToFullColorWriteMask) {
    const ColorBlendState state{};
    const VkPipelineColorBlendAttachmentState vk = ToVkColorBlendAttachment(state);
    const VkColorComponentFlags expectedMask = VK_COLOR_COMPONENT_R_BIT |
                                               VK_COLOR_COMPONENT_G_BIT |
                                               VK_COLOR_COMPONENT_B_BIT |
                                               VK_COLOR_COMPONENT_A_BIT;
    EXPECT_EQ(vk.colorWriteMask, expectedMask);
}

// ── Vulkan mapping: AlphaBlend preset ───────────────────────────────

TEST(RhiBlend, AlphaBlendPresetMapsToVkBlendEnabled) {
    const ColorBlendState state = ColorBlendState::AlphaBlend();
    const VkPipelineColorBlendAttachmentState vk = ToVkColorBlendAttachment(state);
    EXPECT_EQ(vk.blendEnable, VK_TRUE);
}

TEST(RhiBlend, AlphaBlendPresetMapsColorFactors) {
    const ColorBlendState state = ColorBlendState::AlphaBlend();
    const VkPipelineColorBlendAttachmentState vk = ToVkColorBlendAttachment(state);
    EXPECT_EQ(vk.srcColorBlendFactor, VK_BLEND_FACTOR_SRC_ALPHA);
    EXPECT_EQ(vk.dstColorBlendFactor, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    EXPECT_EQ(vk.colorBlendOp, VK_BLEND_OP_ADD);
}

TEST(RhiBlend, AlphaBlendPresetMapsAlphaFactors) {
    const ColorBlendState state = ColorBlendState::AlphaBlend();
    const VkPipelineColorBlendAttachmentState vk = ToVkColorBlendAttachment(state);
    EXPECT_EQ(vk.srcAlphaBlendFactor, VK_BLEND_FACTOR_ONE);
    EXPECT_EQ(vk.dstAlphaBlendFactor, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
    EXPECT_EQ(vk.alphaBlendOp, VK_BLEND_OP_ADD);
}

} // namespace
