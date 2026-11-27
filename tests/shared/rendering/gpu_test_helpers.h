#pragma once

#include "engine/core/error/error_code.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_adapter.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <vulkan/vulkan.h>

#ifdef DUCT_PLATFORM_WINDOWS
#include <windows.h>
#undef GetMessage
#undef CreateWindow
#endif

namespace duct::tests::rendering {

enum class GpuTestOutcomeStatus : std::uint8_t {
    Passed,
    Skipped,
    Failed,
};

class GpuTestOutcome {
  public:
    [[nodiscard]] static auto Passed() -> GpuTestOutcome {
        return GpuTestOutcome(GpuTestOutcomeStatus::Passed, {});
    }

    [[nodiscard]] static auto Skipped(std::string reason) -> GpuTestOutcome {
        return GpuTestOutcome(GpuTestOutcomeStatus::Skipped, std::move(reason));
    }

    [[nodiscard]] static auto Failed(std::string reason) -> GpuTestOutcome {
        return GpuTestOutcome(GpuTestOutcomeStatus::Failed, std::move(reason));
    }

    [[nodiscard]] auto Status() const noexcept -> GpuTestOutcomeStatus { return status_; }
    [[nodiscard]] auto Reason() const noexcept -> const std::string& { return reason_; }

  private:
    GpuTestOutcome(GpuTestOutcomeStatus status, std::string reason)
        : status_(status), reason_(std::move(reason)) {}

    GpuTestOutcomeStatus status_ = GpuTestOutcomeStatus::Failed;
    std::string reason_;
};

using PFN_vkCreateInstance_Proxy = VkResult(VKAPI_PTR*)(const VkInstanceCreateInfo*,
                                                        const VkAllocationCallbacks*, VkInstance*);
using PFN_vkDestroyInstance_Proxy = void(VKAPI_PTR*)(VkInstance, const VkAllocationCallbacks*);
using PFN_vkEnumeratePhysicalDevices_Proxy = VkResult(VKAPI_PTR*)(VkInstance, std::uint32_t*,
                                                                  VkPhysicalDevice*);

struct VulkanLoader {
    VulkanLoader() = default;
    ~VulkanLoader() {
        if (module_ != nullptr) {
#ifdef DUCT_PLATFORM_WINDOWS
            FreeLibrary(static_cast<HMODULE>(module_));
#endif
            module_ = nullptr;
        }
    }

    VulkanLoader(const VulkanLoader&) = delete;
    auto operator=(const VulkanLoader&) -> VulkanLoader& = delete;

    [[nodiscard]] bool Load() {
#ifdef DUCT_PLATFORM_WINDOWS
        module_ = static_cast<void*>(LoadLibraryA("vulkan-1.dll"));
        if (module_ == nullptr) {
            return false;
        }

        auto getProc = [this](const char* name) -> void* {
            return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module_), name));
        };
        createInstance_ = reinterpret_cast<PFN_vkCreateInstance_Proxy>(getProc("vkCreateInstance"));
        destroyInstance_ =
            reinterpret_cast<PFN_vkDestroyInstance_Proxy>(getProc("vkDestroyInstance"));
        enumeratePhysicalDevices_ = reinterpret_cast<PFN_vkEnumeratePhysicalDevices_Proxy>(
            getProc("vkEnumeratePhysicalDevices"));
        return createInstance_ != nullptr && destroyInstance_ != nullptr &&
               enumeratePhysicalDevices_ != nullptr;
#else
        createInstance_ = &vkCreateInstance;
        destroyInstance_ = &vkDestroyInstance;
        enumeratePhysicalDevices_ = &vkEnumeratePhysicalDevices;
        return true;
#endif
    }

    void* module_ = nullptr;
    PFN_vkCreateInstance_Proxy createInstance_ = nullptr;
    PFN_vkDestroyInstance_Proxy destroyInstance_ = nullptr;
    PFN_vkEnumeratePhysicalDevices_Proxy enumeratePhysicalDevices_ = nullptr;
};

#ifdef DUCT_PLATFORM_WINDOWS
inline VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn,
                                   const VkInstanceCreateInfo* createInfo, VkInstance* instance) {
    __try {
        return fn(createInfo, nullptr, instance);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        return static_cast<VkResult>(0x7FFFFFFF);
    }
}

inline LONG WINAPI GpuTestCrashHandler(EXCEPTION_POINTERS*) {
    std::fprintf(stderr, "[FAIL] GPU rendering E2E test crashed.\n");
    std::fflush(stderr);
    std::exit(1);
}

inline void InstallGpuTestCrashHandler() {
    SetUnhandledExceptionFilter(GpuTestCrashHandler);
}
#else
inline void InstallGpuTestCrashHandler() {}
#endif

[[nodiscard]] inline bool HasVulkanCapableGPU(const char* applicationName) {
    VulkanLoader loader;
    if (!loader.Load()) {
        std::printf("[INFO] Vulkan loader unavailable.\n");
        return false;
    }

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = applicationName;
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    VkInstance instance = VK_NULL_HANDLE;
#ifdef DUCT_PLATFORM_WINDOWS
    const VkResult instanceResult =
        SafeCreateInstance(loader.createInstance_, &createInfo, &instance);
    if (instanceResult == static_cast<VkResult>(0x7FFFFFFF)) {
        return false;
    }
#else
    const VkResult instanceResult = loader.createInstance_(&createInfo, nullptr, &instance);
#endif
    if (instanceResult != VK_SUCCESS) {
        return false;
    }

    std::uint32_t deviceCount = 0;
    const VkResult enumResult = loader.enumeratePhysicalDevices_(instance, &deviceCount, nullptr);
    loader.destroyInstance_(instance, nullptr);
    return enumResult == VK_SUCCESS && deviceCount > 0;
}

enum class GpuWindowSetupStatus : std::uint8_t {
    Ready,
    Skip,
    Fail,
};

struct GpuWindowTestContextDesc {
    const char* appName = "Duct GPU Test";
    const char* probeAppName = "Duct GPU Test - Probe";
    const char* windowTitle = "Duct GPU Test";
    std::uint32_t width = 800;
    std::uint32_t height = 600;
    bool resizable = true;
    duct::rhi::ValidationPolicy validationPolicy = duct::rhi::ValidationPolicy::Optional;
    std::uint32_t maxFramesInFlight = 2;
    duct::rhi::Backend preferredBackend = duct::rhi::Backend::Vulkan;
    duct::platform::WindowSurfaceIntent surfaceIntent =
        duct::platform::WindowSurfaceIntent::VulkanSurface;
    duct::platform::VsyncMode vsync = duct::platform::VsyncMode::Mailbox;
    bool enableGpuBasedValidation = true;
    duct::gpu_runtime::MemoryPressureLevel deterministicPressureLevel =
        duct::gpu_runtime::MemoryPressureLevel::Normal;
    std::optional<duct::rhi::IndexedTableReservation> indexedTable;
};

struct GpuWindowTestContext {
    std::optional<duct::platform::Platform> platform;
    std::optional<duct::platform::Window> window;
    std::optional<duct::rhi::AdapterInfo> adapter;
    std::unique_ptr<duct::rhi::Device> device;
    duct::rhi::PresentationTargetHandle primaryPresentationTarget{};
    std::unique_ptr<duct::gpu_runtime::Runtime> gpuRuntime;
};

struct GpuWindowSetupResult {
    GpuWindowSetupStatus status = GpuWindowSetupStatus::Fail;
    duct::ErrorCode error = duct::ErrorCode::Unknown;
    const char* step = "";
    std::string message;
    GpuWindowTestContext context;
};

struct GpuAdapterSelectionResult {
    GpuWindowSetupStatus status = GpuWindowSetupStatus::Fail;
    duct::ErrorCode error = duct::ErrorCode::Unknown;
    const char* step = "";
    std::string message;
    std::optional<duct::rhi::AdapterInfo> adapter;
};

[[nodiscard]] inline auto SelectGpuTestAdapter(const duct::rhi::Config& config,
                                               const duct::platform::Window& window)
    -> GpuAdapterSelectionResult {
    GpuAdapterSelectionResult result;
    auto adaptersResult = duct::rhi::EnumerateAdapters(config);
    if (adaptersResult.IsErr()) {
        result.status = GpuWindowSetupStatus::Skip;
        result.error = adaptersResult.GetError().Code();
        result.step = "EnumerateAdapters";
        result.message = adaptersResult.GetError().Message();
        return result;
    }

    std::vector<duct::rhi::AdapterInfo> presentCapableAdapters;
    for (const auto& adapter : adaptersResult.Unwrap()) {
        if (!adapter.supportsRequiredFeatures) {
            continue;
        }
        auto presentResult = duct::rhi::AdapterSupportsPresentation(adapter, window);
        if (presentResult.IsErr()) {
            result.status = GpuWindowSetupStatus::Fail;
            result.error = presentResult.GetError().Code();
            result.step = "AdapterSupportsPresentation";
            result.message = presentResult.GetError().Message();
            return result;
        }
        if (presentResult.Unwrap()) {
            presentCapableAdapters.push_back(adapter);
        }
    }
    if (presentCapableAdapters.empty()) {
        result.status = GpuWindowSetupStatus::Skip;
        result.error = duct::ErrorCode::InvalidData;
        result.step = "AdapterSupportsPresentation";
        result.message = "No adapter supports the required features and presentation";
        return result;
    }

    auto selectedAdapter = duct::rhi::SelectDefaultAdapter(presentCapableAdapters);
    if (selectedAdapter.IsErr()) {
        result.status = GpuWindowSetupStatus::Fail;
        result.error = selectedAdapter.GetError().Code();
        result.step = "SelectDefaultAdapter";
        result.message = selectedAdapter.GetError().Message();
        return result;
    }

    result.status = GpuWindowSetupStatus::Ready;
    result.step = "SelectGpuTestAdapter";
    result.adapter.emplace(std::move(selectedAdapter).Unwrap());
    return result;
}

[[nodiscard]] inline auto CreateGpuWindowTestContext(const GpuWindowTestContextDesc& desc)
    -> GpuWindowSetupResult {
    GpuWindowSetupResult result;

    if (desc.preferredBackend == duct::rhi::Backend::Vulkan &&
        !HasVulkanCapableGPU(desc.probeAppName)) {
        result.status = GpuWindowSetupStatus::Skip;
        result.step = "HasVulkanCapableGPU";
        result.message = "No Vulkan-capable GPU found";
        return result;
    }

    duct::platform::InitDesc platformDesc;
    platformDesc.appName = desc.appName;
    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        result.status = GpuWindowSetupStatus::Skip;
        result.error = platformResult.GetError().Code();
        result.step = "Platform::Create";
        result.message = platformResult.GetError().Message();
        return result;
    }
    result.context.platform.emplace(std::move(platformResult).Unwrap());

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = desc.windowTitle;
    windowDesc.width = desc.width;
    windowDesc.height = desc.height;
    windowDesc.resizable = desc.resizable;
    windowDesc.surfaceIntent = desc.surfaceIntent;
    windowDesc.vsync = desc.vsync;
    auto windowResult = result.context.platform->CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        result.status = GpuWindowSetupStatus::Skip;
        result.error = windowResult.GetError().Code();
        result.step = "Platform::CreateWindow";
        result.message = windowResult.GetError().Message();
        return result;
    }
    result.context.window.emplace(std::move(windowResult).Unwrap());

    duct::rhi::Config rhiConfig;
    rhiConfig.validationPolicy = desc.validationPolicy;
    rhiConfig.enableGpuBasedValidation = desc.enableGpuBasedValidation;
    rhiConfig.maxFramesInFlight = desc.maxFramesInFlight;
    rhiConfig.preferredBackend = desc.preferredBackend;
    rhiConfig.indexedTable = desc.indexedTable;

    auto adapterSelection = SelectGpuTestAdapter(rhiConfig, *result.context.window);
    if (adapterSelection.status != GpuWindowSetupStatus::Ready) {
        result.status = adapterSelection.status;
        result.error = adapterSelection.error;
        result.step = adapterSelection.step;
        result.message = std::move(adapterSelection.message);
        return result;
    }
    result.context.adapter = *adapterSelection.adapter;

    auto deviceResult =
        duct::rhi::CreateDevice(rhiConfig, *adapterSelection.adapter, *result.context.window);
    if (deviceResult.IsErr()) {
        result.status = GpuWindowSetupStatus::Fail;
        result.error = deviceResult.GetError().Code();
        result.step = "CreateRHIDevice";
        result.message = deviceResult.GetError().Message();
        return result;
    }
    auto created = std::move(deviceResult).Unwrap();
    result.context.device = std::move(created.device);
    result.context.primaryPresentationTarget = created.primaryPresentationTarget;

    if (result.context.device->GetBackend() != desc.preferredBackend) {
        result.status = GpuWindowSetupStatus::Fail;
        result.error = duct::ErrorCode::InvalidData;
        result.step = "CreateRHIDevice";
        result.message = "RHI device backend does not match the requested backend";
        return result;
    }

    auto runtimeResult = duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{
        .device = result.context.device.get(),
        .deterministicPressureLevel = desc.deterministicPressureLevel,
    });
    if (runtimeResult.IsErr()) {
        result.status = GpuWindowSetupStatus::Fail;
        result.error = runtimeResult.GetError().Code();
        result.step = "GpuRuntime::Create";
        result.message = runtimeResult.GetError().Message();
        return result;
    }
    result.context.gpuRuntime =
        std::make_unique<duct::gpu_runtime::Runtime>(std::move(runtimeResult).Unwrap());
    result.status = GpuWindowSetupStatus::Ready;
    result.step = "CreateGpuWindowTestContext";
    return result;
}

} // namespace duct::tests::rendering
