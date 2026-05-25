#include "engine/rendering/vulkan/vk_command_list.h"

#include <cassert>
#include <utility>
#include <vector>

namespace {

using duct::rhi::TextureHandle;
using duct::rhi::vulkan::detail::FindLatestPendingTextureLayout;

void TestPendingLayoutLookupReturnsEmptyWhenTextureIsAbsent() {
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {TextureHandle{1, 1}, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, TextureHandle{2, 1});
    assert(!result.has_value());
}

void TestPendingLayoutLookupReturnsNewestLayoutForTexture() {
    const TextureHandle texture{7, 1};
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {texture, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {TextureHandle{8, 1}, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, texture);
    assert(result.has_value());
    assert(*result == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void TestPendingLayoutLookupRespectsHandleGeneration() {
    const TextureHandle texture{4, 2};
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {TextureHandle{4, 1}, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, texture);
    assert(!result.has_value());
}

} // namespace

int main() {
    TestPendingLayoutLookupReturnsEmptyWhenTextureIsAbsent();
    TestPendingLayoutLookupReturnsNewestLayoutForTexture();
    TestPendingLayoutLookupRespectsHandleGeneration();
    return 0;
}
