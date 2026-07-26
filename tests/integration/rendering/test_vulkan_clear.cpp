// Integration test: Vulkan clear color rendering.
// Requires a Vulkan-capable GPU. Skips gracefully if none is available.
//
// Return semantics (plan 2.5.5):
//   0 + SKIP:  environment missing (no GPU, no display, minimized window)
//   0 + OK:    all passed
//   1 + FAIL:  engine logic failure

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/presentation_clear_frame.h"

#include <gtest/gtest.h>

#include <cstdio>

#include <cstdlib>

#include <string>

#include <string_view>

#include <vector>

#include <SDL3/SDL.h>

#include <vulkan/vulkan.h>

#ifdef DUCT_PLATFORM_WINDOWS
#define VK_USE_PLATFORM_WIN32
#include <windows.h>
// Windows.h defines macros that conflict with our method names.
#undef GetMessage
#undef CreateWindow
#endif

namespace {

// Dynamically loaded Vulkan function pointer types.
using PFN_vkCreateInstance_Proxy = VkResult(VKAPI_PTR*)(const VkInstanceCreateInfo*,
                                                        const VkAllocationCallbacks*, VkInstance*);
using PFN_vkDestroyInstance_Proxy = void(VKAPI_PTR*)(VkInstance, const VkAllocationCallbacks*);
using PFN_vkEnumeratePhysicalDevices_Proxy = VkResult(VKAPI_PTR*)(VkInstance, std::uint32_t*,
                                                                  VkPhysicalDevice*);
using PFN_vkEnumerateInstanceExtensionProperties_Proxy =
    VkResult(VKAPI_PTR*)(const char*, std::uint32_t*, VkExtensionProperties*);

// RAII wrapper for dynamically loaded vulkan-1.dll.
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
    VulkanLoader& operator=(const VulkanLoader&) = delete;

    bool Load() {
#ifdef DUCT_PLATFORM_WINDOWS
        module_ = static_cast<void*>(LoadLibraryA("vulkan-1.dll"));
        if (module_ == nullptr) {
            std::printf("[INFO] VulkanLoader: vulkan-1.dll not found (LoadLibraryA failed).\n");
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
        enumerateInstanceExtensionProperties_ =
            reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties_Proxy>(
                getProc("vkEnumerateInstanceExtensionProperties"));

        if (createInstance_ == nullptr || destroyInstance_ == nullptr ||
            enumeratePhysicalDevices_ == nullptr ||
            enumerateInstanceExtensionProperties_ == nullptr) {
            std::printf("[INFO] VulkanLoader: One or more Vulkan entry points not found.\n");
            return false;
        }

        return true;
#else
        createInstance_ = &vkCreateInstance;
        destroyInstance_ = &vkDestroyInstance;
        enumeratePhysicalDevices_ = &vkEnumeratePhysicalDevices;
        enumerateInstanceExtensionProperties_ = &vkEnumerateInstanceExtensionProperties;
        return true;
#endif
    }

    void* module_ = nullptr;
    PFN_vkCreateInstance_Proxy createInstance_ = nullptr;
    PFN_vkDestroyInstance_Proxy destroyInstance_ = nullptr;
    PFN_vkEnumeratePhysicalDevices_Proxy enumeratePhysicalDevices_ = nullptr;
    PFN_vkEnumerateInstanceExtensionProperties_Proxy enumerateInstanceExtensionProperties_ =
        nullptr;
};

#ifdef DUCT_PLATFORM_WINDOWS
// SEH guard for vkCreateInstance — must be in a function with no C++
// objects that have destructors (requirement for __try/__except).
// Returns VK_SUCCESS on success, or a sentinel value on access violation.
VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn, const VkInstanceCreateInfo* createInfo,
                            VkInstance* pInstance) {
    __try {
        return fn(createInfo, nullptr, pInstance);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        return static_cast<VkResult>(0x7FFFFFFF); // sentinel: access violation
    }
}

// Global crash handler — installed at program start so access violations
// produce a readable failure instead of a modal crash dialog.
LONG WINAPI VulkanCrashHandler(EXCEPTION_POINTERS* /*info*/) {
    std::fprintf(stderr, "[FAIL] Vulkan integration test crashed (access violation).\n");
    std::fflush(stderr);
    std::exit(1);
}
#endif

// Staged Vulkan capability check with diagnostic output at each step.
// Returns true only if a Vulkan 1.3 capable GPU with surface support is found.
// Uses dynamic loading + SEH to avoid crashing when no GPU/display is present.
bool HasVulkanCapableGPU() {
    // ── Step 1: Vulkan loader presence ──────────────────────────────
    std::printf("[INFO] HasVulkanCapableGPU: Loading Vulkan loader...\n");
    std::fflush(stdout);
    VulkanLoader loader;
    if (!loader.Load()) {
        std::printf("[INFO] HasVulkanCapableGPU: Vulkan loader not available.\n");
        return false;
    }

    std::printf("[INFO] HasVulkanCapableGPU: Vulkan loader loaded successfully.\n");

    // ── Step 2: Try to create a Vulkan instance ─────────────────────
    std::printf("[INFO] HasVulkanCapableGPU: Creating Vulkan instance...\n");
    std::fflush(stdout);
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Duct Test - GPU Probe";
    appInfo.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;

    VkInstance instance = VK_NULL_HANDLE;
    VkResult instanceResult = VK_ERROR_UNKNOWN;

#ifdef DUCT_PLATFORM_WINDOWS
    instanceResult = SafeCreateInstance(loader.createInstance_, &createInfo, &instance);
    if (instanceResult == static_cast<VkResult>(0x7FFFFFFF)) {
        std::printf("[INFO] HasVulkanCapableGPU: vkCreateInstance caused access violation "
                    "(no usable GPU driver or display).\n");
        return false;
    }
#else
    instanceResult = loader.createInstance_(&createInfo, nullptr, &instance);
#endif

    if (instanceResult == VK_ERROR_INCOMPATIBLE_DRIVER) {
        std::printf(
            "[INFO] HasVulkanCapableGPU: Vulkan loader found, but no ICD supports Vulkan 1.3.\n");
        return false;
    }

    if (instanceResult == VK_ERROR_LAYER_NOT_PRESENT ||
        instanceResult == VK_ERROR_EXTENSION_NOT_PRESENT) {
        std::printf(
            "[INFO] HasVulkanCapableGPU: Instance creation failed (layer/extension missing): %d\n",
            static_cast<int>(instanceResult));
        return false;
    }

    if (instanceResult != VK_SUCCESS) {
        std::printf("[INFO] HasVulkanCapableGPU: vkCreateInstance failed with VkResult=%d\n",
                    static_cast<int>(instanceResult));
        return false;
    }

    std::printf("[INFO] HasVulkanCapableGPU: Vulkan instance created successfully.\n");

    // ── Step 3: Enumerate physical devices ──────────────────────────
    std::uint32_t deviceCount = 0;
    VkResult enumResult = loader.enumeratePhysicalDevices_(instance, &deviceCount, nullptr);

    if (enumResult != VK_SUCCESS) {
        std::printf(
            "[INFO] HasVulkanCapableGPU: vkEnumeratePhysicalDevices failed with VkResult=%d\n",
            static_cast<int>(enumResult));
        loader.destroyInstance_(instance, nullptr);
        return false;
    }

    std::printf("[INFO] HasVulkanCapableGPU: Found %u physical device(s).\n", deviceCount);

    if (deviceCount == 0) {
        loader.destroyInstance_(instance, nullptr);
        return false;
    }

    // ── Step 4: Check surface extension support ─────────────────────
    std::uint32_t extensionCount = 0;
    VkResult extensionResult =
        loader.enumerateInstanceExtensionProperties_(nullptr, &extensionCount, nullptr);
    if (extensionResult != VK_SUCCESS) {
        std::printf("[INFO] HasVulkanCapableGPU: vkEnumerateInstanceExtensionProperties "
                    "count query failed with VkResult=%d\n",
                    static_cast<int>(extensionResult));
        loader.destroyInstance_(instance, nullptr);
        return false;
    }

    std::vector<VkExtensionProperties> extensions(extensionCount);
    extensionResult =
        loader.enumerateInstanceExtensionProperties_(nullptr, &extensionCount, extensions.data());
    if (extensionResult != VK_SUCCESS) {
        std::printf("[INFO] HasVulkanCapableGPU: vkEnumerateInstanceExtensionProperties "
                    "data query failed with VkResult=%d\n",
                    static_cast<int>(extensionResult));
        loader.destroyInstance_(instance, nullptr);
        return false;
    }

    bool hasSurfaceExtension = false;
    for (const auto& ext : extensions) {
        if (std::string_view(ext.extensionName) == VK_KHR_SURFACE_EXTENSION_NAME) {
            hasSurfaceExtension = true;
            break;
        }
    }

    if (!hasSurfaceExtension) {
        std::printf("[INFO] HasVulkanCapableGPU: VK_KHR_surface extension not available.\n");
        loader.destroyInstance_(instance, nullptr);
        return false;
    }

    std::printf("[INFO] HasVulkanCapableGPU: VK_KHR_surface extension available.\n");
    loader.destroyInstance_(instance, nullptr);
    return true;
}

// Helper: print a Result error to both the log system and stdout.
void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    auto code = result.GetError().Code();
    auto msg = result.GetError().Message();
    DUCT_LOG_ERROR(duct::log::Category{"Test"}, "%s failed: ErrorCode=%u message=%.*s", step.data(),
                   static_cast<unsigned>(code), static_cast<int>(msg.size()), msg.data());
    std::printf("[FAIL] %s: ErrorCode=%u message=%.*s\n", step.data(), static_cast<unsigned>(code),
                static_cast<int>(msg.size()), msg.data());
}

// Overload for Result<T> — same idea, different type.
template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    auto code = result.GetError().Code();
    auto msg = result.GetError().Message();
    DUCT_LOG_ERROR(duct::log::Category{"Test"}, "%s failed: ErrorCode=%u message=%.*s", step.data(),
                   static_cast<unsigned>(code), static_cast<int>(msg.size()), msg.data());
    std::printf("[FAIL] %s: ErrorCode=%u message=%.*s\n", step.data(), static_cast<unsigned>(code),
                static_cast<int>(msg.size()), msg.data());
}

} // namespace

TEST(VulkanClearIntegration, ClearsMultipleFramesAndHandlesResize) {
    // ── Install crash handler (Windows) ─────────────────────────────
    // Must be the very first thing — before any Vulkan calls that might
    // crash in a driver thread during ICD loading.
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    // ── Print environment info ──────────────────────────────────────
    std::printf("[INFO] test_vulkan_clear starting.\n");

    // SDL environment (before SDL_Init — will show "none" if not yet initialized).
    const char* preInitDriver = SDL_GetCurrentVideoDriver();
    std::printf("[INFO] SDL video driver (pre-init): %s\n", preInitDriver ? preInitDriver : "none");
    if (!preInitDriver) {
        const char* sdlErr = SDL_GetError();
        std::printf("[INFO] SDL error (pre-init): %s\n",
                    (sdlErr && sdlErr[0] != '\0') ? sdlErr : "(none)");
    }
    std::fflush(stdout);

    // ── Check GPU availability ──────────────────────────────────────
    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        GTEST_SKIP() << "No Vulkan-capable GPU found.";
    }

    std::printf("[INFO] Vulkan GPU detected. Starting integration test...\n");

    // ── Initialize logging ──────────────────────────────────────────
    ASSERT_TRUE(duct::log::Init().IsOk());
    duct::log::SetLevel(duct::log::Level::Info);
    DUCT_LOG_INFO(duct::log::Category{"Test"}, "Vulkan GPU detected. Starting integration test...");

    // ── Create platform and window ──────────────────────────────────
    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Vulkan Clear";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        // Platform init failure is an environment issue (no display, no SDL).
        const char* sdlDriver = SDL_GetCurrentVideoDriver();
        const char* sdlError = SDL_GetError();
        std::printf("[SKIP] Platform::Create failed. SDL video driver=%s SDL_GetError=%s\n",
                    sdlDriver ? sdlDriver : "(null)", sdlError ? sdlError : "(null)");
        (void)duct::log::Shutdown();
        GTEST_SKIP() << "Platform::Create failed.";
    }

    auto platform = std::move(platformResult).Unwrap();

    // Print SDL environment info now that SDL is initialized.
    {
        const char* sdlDriver = SDL_GetCurrentVideoDriver();
        const char* sdlError = SDL_GetError();
        std::printf("[INFO] SDL video driver: %s  SDL_GetError: %s\n",
                    sdlDriver ? sdlDriver : "(null)",
                    (sdlError && sdlError[0] != '\0') ? sdlError : "(none)");
    }
    DUCT_LOG_INFO(duct::log::Category{"Test"}, "Platform created successfully.");

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Vulkan Clear Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        const char* sdlError = SDL_GetError();
        std::printf("[SKIP] CreateWindow failed. SDL_GetError=%s\n",
                    sdlError ? sdlError : "(null)");
        (void)duct::log::Shutdown();
        GTEST_SKIP() << "Platform::CreateWindow failed.";
    }

    auto window = std::move(windowResult).Unwrap();

    std::printf("[INFO] Platform and window created.\n");
    DUCT_LOG_INFO(duct::log::Category{"Test"}, "Window created successfully.");

    // ── Create RHI device ───────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.validationPolicy = duct::rhi::RHIValidationPolicy::Optional;
    rhiConfig.maxFramesInFlight = 2;

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        // CreateRHIDevice failure is a real engine failure, not an
        // environment skip — we already confirmed Vulkan is available.
        (void)duct::log::Shutdown();
        FAIL() << "CreateRHIDevice failed.";
    }

    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    const auto primaryTarget = created.primaryPresentationTarget;

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] RHI device backend is not Vulkan.\n");
        DUCT_LOG_ERROR(duct::log::Category{"Test"}, "RHI device backend is not Vulkan");
        (void)duct::log::Shutdown();
        FAIL() << "RHI device backend is not Vulkan.";
    }

    std::printf("[INFO] RHI device created (backend=Vulkan).\n");
    DUCT_LOG_INFO(duct::log::Category{"Test"}, "RHI device created (backend=Vulkan).");

    // ── Frame 1: Dark blue ──────────────────────────────────────────
    {
        const duct::rhi::ClearColor color1{0.0f, 0.0f, 0.3f, 1.0f};
        bool frameStarted = false;
        auto presentResult = duct::tests::rendering::SubmitPresentationClearFrame(
            *device, primaryTarget, color1, &frameStarted);
        if (presentResult.IsErr()) {
            PrintResultError(frameStarted ? "SubmitPresentationClearFrame (frame 1)"
                                          : "BeginFrame (frame 1)",
                             presentResult);
            // Minimized window → skip, not failure.
            if (!frameStarted) {
                DUCT_LOG_WARN(duct::log::Category{"Test"},
                              "BeginFrame failed — window may be minimized");
                std::printf("[WARN] BeginFrame (frame 1) failed (window may be minimized).\n");
                (void)duct::log::Shutdown();
                GTEST_SKIP() << "BeginFrame failed; window may be minimized.";
            }
            (void)duct::log::Shutdown();
            FAIL() << "SubmitPresentationClearFrame failed for frame 1.";
        }
        std::printf("[PASS] Frame 1 cleared (dark blue).\n");
    }

    // ── Frame 2: Dark red ───────────────────────────────────────────
    {
        const duct::rhi::ClearColor color2{0.3f, 0.0f, 0.0f, 1.0f};
        bool frameStarted = false;
        auto presentResult = duct::tests::rendering::SubmitPresentationClearFrame(
            *device, primaryTarget, color2, &frameStarted);
        if (presentResult.IsErr()) {
            PrintResultError(frameStarted ? "SubmitPresentationClearFrame (frame 2)"
                                          : "BeginFrame (frame 2)",
                             presentResult);
            if (!frameStarted) {
                DUCT_LOG_WARN(duct::log::Category{"Test"},
                              "BeginFrame failed — window may be minimized");
                std::printf("[WARN] BeginFrame (frame 2) failed (window may be minimized).\n");
                (void)duct::log::Shutdown();
                GTEST_SKIP() << "BeginFrame failed; window may be minimized.";
            }
            (void)duct::log::Shutdown();
            FAIL() << "SubmitPresentationClearFrame failed for frame 2.";
        }
        std::printf("[PASS] Frame 2 cleared (dark red).\n");
    }

    // ── Frame 3: Dark green ─────────────────────────────────────────
    {
        const duct::rhi::ClearColor color3{0.0f, 0.3f, 0.0f, 1.0f};
        bool frameStarted = false;
        auto presentResult = duct::tests::rendering::SubmitPresentationClearFrame(
            *device, primaryTarget, color3, &frameStarted);
        if (presentResult.IsErr()) {
            PrintResultError(frameStarted ? "SubmitPresentationClearFrame (frame 3)"
                                          : "BeginFrame (frame 3)",
                             presentResult);
            if (!frameStarted) {
                DUCT_LOG_WARN(duct::log::Category{"Test"},
                              "BeginFrame failed — window may be minimized");
                std::printf("[WARN] BeginFrame (frame 3) failed (window may be minimized).\n");
                (void)duct::log::Shutdown();
                GTEST_SKIP() << "BeginFrame failed; window may be minimized.";
            }
            (void)duct::log::Shutdown();
            FAIL() << "SubmitPresentationClearFrame failed for frame 3.";
        }
        std::printf("[PASS] Frame 3 cleared (dark green).\n");
    }

    // ── Simulate presentation-target resize ────────────────────────
    {
        auto resize = device->NotifyPresentationTargetExtentChanged(primaryTarget, 1024, 768);
        ASSERT_TRUE(resize.IsOk()) << resize.GetError().Message();
        std::printf("[INFO] Resize requested (1024x768).\n");

        const duct::rhi::ClearColor color4{0.1f, 0.1f, 0.1f, 1.0f};
        bool frameStarted = false;
        auto presentResult = duct::tests::rendering::SubmitPresentationClearFrame(
            *device, primaryTarget, color4, &frameStarted);
        if (presentResult.IsOk()) {
            std::printf("[PASS] Frame after resize cleared.\n");
        } else if (!frameStarted) {
            PrintResultError("BeginFrame (resize frame)", presentResult);
            DUCT_LOG_WARN(duct::log::Category{"Test"},
                          "BeginFrame after resize failed — window may be minimized");
            std::printf("[WARN] BeginFrame after resize failed (may be expected).\n");
        } else {
            PrintResultError("SubmitPresentationClearFrame (resize frame)", presentResult);
            (void)duct::log::Shutdown();
            FAIL() << "SubmitPresentationClearFrame failed for resize frame.";
        }
    }

    // ── Cleanup ─────────────────────────────────────────────────────
    device->WaitIdle();
    device.reset();
    // Window and Platform destructors handle cleanup.

    std::printf("[OK] All Vulkan clear tests passed.\n");
    DUCT_LOG_INFO(duct::log::Category{"Test"}, "All Vulkan clear tests passed.");
    (void)duct::log::Shutdown();
}
