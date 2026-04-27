#pragma once

#include "engine/core/error/result.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"

#include <vulkan/vulkan.h>

#include <optional>
#include <string>

namespace duct {
namespace rhi {
namespace vulkan {

// Convert VkResult to Result-compatible ErrorCode.
[[nodiscard]] inline auto VkResultToErrorCode(VkResult result) -> ErrorCode {
    switch (result) {
        case VK_ERROR_OUT_OF_HOST_MEMORY:
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:
            return ErrorCode::OutOfGPUMemory;
        case VK_ERROR_DEVICE_LOST:
            return ErrorCode::DeviceLost;
        default:
            return ErrorCode::Unknown;
    }
}

// Build an error message for a failed Vulkan call.
[[nodiscard]] inline auto BuildVkErrorMessage(const char* operation, VkResult result)
    -> std::string {
    return std::string("[Vulkan] ") + operation + " failed: VkResult=" +
           std::to_string(static_cast<int>(result));
}

// Check a VkResult and return an ErrorInfo on failure.
// Callers construct their own Result<T>::Err from this.
[[nodiscard]] inline auto CheckVkResult(VkResult result, const char* operation)
    -> std::optional<ErrorInfo> {
    if (result != VK_SUCCESS) {
        return ErrorInfo{
            VkResultToErrorCode(result),
            BuildVkErrorMessage(operation, result)
        };
    }
    return std::nullopt;
}

} // namespace vulkan
} // namespace rhi
} // namespace duct

// DUCT_VK_CHECK: for functions returning Result<void>.
// Returns Result<void>::Err on Vulkan error.
#define DUCT_VK_CHECK(operation)                                                                   \
    do {                                                                                           \
        const VkResult _vkResult = (operation);                                                    \
        if (_vkResult != VK_SUCCESS) {                                                             \
            return ::duct::Result<void>::Err(                                                      \
                ::duct::rhi::vulkan::VkResultToErrorCode(_vkResult),                               \
                ::duct::rhi::vulkan::BuildVkErrorMessage(#operation, _vkResult));                  \
        }                                                                                          \
    } while (false)

// DUCT_VK_CHECK_RET: for functions returning Result<T> (non-void).
// Usage: DUCT_VK_CHECK_RET(vkCall(), MyType);
// Returns Result<MyType>::Err on Vulkan error.
#define DUCT_VK_CHECK_RET(operation, ReturnType)                                                   \
    do {                                                                                           \
        const VkResult _vkResult = (operation);                                                    \
        if (_vkResult != VK_SUCCESS) {                                                             \
            return ::duct::Result<ReturnType>::Err(                                                \
                ::duct::rhi::vulkan::VkResultToErrorCode(_vkResult),                               \
                ::duct::rhi::vulkan::BuildVkErrorMessage(#operation, _vkResult));                  \
        }                                                                                          \
    } while (false)
