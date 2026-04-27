#include "vk_shader.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <cstring>
#include <string>

namespace duct {
namespace rhi {
namespace vulkan {

// ── Helpers ──────────────────────────────────────────────────────

static constexpr std::uint32_t kSpirvMagicNumber = 0x07230203;

[[nodiscard]] static auto ValidateSpirv(std::span<const std::byte> spirvBytes) -> Result<void> {
    if (spirvBytes.size() < 4) {
        return Result<void>::Err(ErrorCode::InvalidData, "SPIR-V data too small (< 4 bytes)");
    }
    std::uint32_t magic = 0;
    std::memcpy(&magic, spirvBytes.data(), sizeof(std::uint32_t));
    if (magic != kSpirvMagicNumber) {
        return Result<void>::Err(ErrorCode::InvalidData, "Invalid SPIR-V magic number");
    }
    if (spirvBytes.size() % 4 != 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "SPIR-V data not 4-byte aligned");
    }
    return Result<void>::Ok();
}

static void SetShaderDebugName(VkDevice device, VkShaderModule module, const char* name) noexcept {
    if (!name || !device || module == VK_NULL_HANDLE) return;

    auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
    if (!func) return;

    VkDebugUtilsObjectNameInfoEXT nameInfo{};
    nameInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    nameInfo.objectType = VK_OBJECT_TYPE_SHADER_MODULE;
    nameInfo.objectHandle = reinterpret_cast<std::uint64_t>(module);
    nameInfo.pObjectName = name;
    func(device, &nameInfo);
}

// ── VulkanShaderModule ───────────────────────────────────────────

VulkanShaderModule::VulkanShaderModule(VkDevice device,
                                       VkShaderModule module,
                                       VkShaderStageFlagBits stage)
    : device_(device)
    , module_(module)
    , stage_(stage) {}

VulkanShaderModule::~VulkanShaderModule() {
    Destroy();
}

VulkanShaderModule::VulkanShaderModule(VulkanShaderModule&& other) noexcept
    : device_(other.device_)
    , module_(other.module_)
    , stage_(other.stage_) {
    other.device_ = VK_NULL_HANDLE;
    other.module_ = VK_NULL_HANDLE;
    other.stage_ = {};
}

auto VulkanShaderModule::operator=(VulkanShaderModule&& other) noexcept -> VulkanShaderModule& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        module_ = other.module_;
        stage_ = other.stage_;
        other.device_ = VK_NULL_HANDLE;
        other.module_ = VK_NULL_HANDLE;
        other.stage_ = {};
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanShaderModule::Create(VkDevice device,
                                VkShaderStageFlagBits stage,
                                std::span<const std::byte> spirvBytes,
                                const char* debugName) -> Result<VulkanShaderModule> {
    // 1. Validate SPIR-V
    auto validateResult = ValidateSpirv(spirvBytes);
    if (validateResult.IsErr()) {
        return Result<VulkanShaderModule>::Err(
            validateResult.GetError(),
            std::string(validateResult.GetMessage()));
    }

    // 2. Create VkShaderModule
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = spirvBytes.size();
    createInfo.pCode = reinterpret_cast<const std::uint32_t*>(spirvBytes.data());

    VkShaderModule module = VK_NULL_HANDLE;
    const VkResult result = vkCreateShaderModule(device, &createInfo, nullptr, &module);
    if (result != VK_SUCCESS) {
        return Result<VulkanShaderModule>::Err(
            VkResultToErrorCode(result),
            BuildVkErrorMessage("vkCreateShaderModule", result));
    }

    // 3. Debug naming (best-effort)
    if (debugName) {
        SetShaderDebugName(device, module, debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"},
        "Shader module created: stage=%u, name=%s",
        static_cast<std::uint32_t>(stage),
        debugName ? debugName : "(unnamed)");

    return Result<VulkanShaderModule>::Ok(
        VulkanShaderModule(device, module, stage));
}

// ── Destroy ──────────────────────────────────────────────────────

void VulkanShaderModule::Destroy() noexcept {
    if (module_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, module_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    module_ = VK_NULL_HANDLE;
    stage_ = {};
}

} // namespace vulkan
} // namespace rhi
} // namespace duct
