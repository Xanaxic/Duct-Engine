#include "vk_shader.h"

#include "vk_common.h"

#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <cstring>
#include <string>
#include <utility>

namespace duct::rhi::vulkan {

// ── Helpers ──────────────────────────────────────────────────────

static constexpr std::uint32_t kSpirvMagicNumber = 0x07230203;

[[nodiscard]] static auto ValidateSpirv(std::span<const std::byte> spirvBytes) -> Result<void> {
    if (spirvBytes.size() < 4) {
        return Result<void>::Err(ErrorCode::InvalidData, "SPIR-V data too small (< 4 bytes)",
                                 duct::ErrorSubsystem::Rendering);
    }
    std::uint32_t magic = 0;
    std::memcpy(&magic, spirvBytes.data(), sizeof(std::uint32_t));
    if (magic != kSpirvMagicNumber) {
        return Result<void>::Err(ErrorCode::InvalidData, "Invalid SPIR-V magic number",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (spirvBytes.size() % 4 != 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "SPIR-V data not 4-byte aligned",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

// ── VulkanShaderModule ───────────────────────────────────────────

VulkanShaderModule::VulkanShaderModule(VkDevice device, VkShaderModule module,
                                       VkShaderStageFlagBits stage, std::string entryPoint)
    : device_(device), module_(module), stage_(stage), entryPoint_(std::move(entryPoint)) {}

VulkanShaderModule::~VulkanShaderModule() {
    Destroy();
}

VulkanShaderModule::VulkanShaderModule(VulkanShaderModule&& other) noexcept
    : device_(other.device_), module_(other.module_), stage_(other.stage_),
      entryPoint_(std::move(other.entryPoint_)) {
    other.device_ = VK_NULL_HANDLE;
    other.module_ = VK_NULL_HANDLE;
    other.stage_ = {};
    other.entryPoint_ = "main";
}

auto VulkanShaderModule::operator=(VulkanShaderModule&& other) noexcept -> VulkanShaderModule& {
    if (this != &other) {
        Destroy();
        device_ = other.device_;
        module_ = other.module_;
        stage_ = other.stage_;
        entryPoint_ = std::move(other.entryPoint_);
        other.device_ = VK_NULL_HANDLE;
        other.module_ = VK_NULL_HANDLE;
        other.stage_ = {};
        other.entryPoint_ = "main";
    }
    return *this;
}

// ── Create ───────────────────────────────────────────────────────

auto VulkanShaderModule::Create(VkDevice device, VkShaderStageFlagBits stage,
                                std::span<const std::byte> spirvBytes, const char* entryPoint,
                                const char* debugName) -> Result<VulkanShaderModule> {
    if (entryPoint == nullptr || entryPoint[0] == '\0') {
        return Result<VulkanShaderModule>::Err(
            ErrorCode::InvalidData, "VulkanShaderModule::Create: entryPoint must not be empty",
            duct::ErrorSubsystem::Rendering);
    }
    // 1. Validate SPIR-V
    auto validateResult = ValidateSpirv(spirvBytes);
    if (validateResult.IsErr()) {
        return Result<VulkanShaderModule>::Err(std::move(validateResult).TakeError());
    }

    // 2. Create VkShaderModule
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = spirvBytes.size();
    createInfo.pCode = reinterpret_cast<const std::uint32_t*>(spirvBytes.data());

    VkShaderModule module = VK_NULL_HANDLE;
    const VkResult result = vkCreateShaderModule(device, &createInfo, nullptr, &module);
    if (result != VK_SUCCESS) {
        return Result<VulkanShaderModule>::Err(MakeVkError("vkCreateShaderModule", result));
    }

    // 3. Debug naming (best-effort)
    if (debugName) {
        SetDebugObjectName(device, VK_OBJECT_TYPE_SHADER_MODULE,
                           reinterpret_cast<std::uint64_t>(module), debugName);
    }

    DUCT_LOG_DEBUG(log::Category{"Vulkan"}, "Shader module created: stage=%u, entry=%s, name=%s",
                   static_cast<std::uint32_t>(stage), entryPoint,
                   debugName ? debugName : "(unnamed)");

    return Result<VulkanShaderModule>::Ok(VulkanShaderModule(device, module, stage, entryPoint));
}

// ── Destroy ──────────────────────────────────────────────────────

void VulkanShaderModule::Destroy() noexcept {
    if (module_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, module_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    module_ = VK_NULL_HANDLE;
    stage_ = {};
    entryPoint_ = "main";
}

} // namespace duct::rhi::vulkan
