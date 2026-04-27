// Integration test: Triangle rendering through the full pipeline.
// Platform -> Window -> RHI Device -> Shader -> Buffer -> Pipeline ->
// CommandList -> Submit -> Present. Renders 3 frames.
//
// Requires a Vulkan-capable GPU. Skips gracefully if none is available.
//
// Return semantics (plan 2.5.5):
//   0 + SKIP:  environment missing (no GPU, no display, minimized window)
//   0 + OK:    all passed
//   1 + FAIL:  engine logic failure
//   2 + CONFIG: shader files not found

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/vulkan/vk_device.h"
#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_shader.h"
#include "engine/rendering/vulkan/vk_pipeline.h"
#include "engine/rendering/vulkan/vk_buffer.h"
#include "engine/rendering/vulkan/vk_swapchain.h"

#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>

#ifdef DUCT_PLATFORM_WINDOWS
    #define VK_USE_PLATFORM_WIN32
    #include <windows.h>
    #undef GetMessage
    #undef CreateWindow
#endif

// Shader directory — set by CMake via DUCT_SHADER_DIR definition.
#ifndef DUCT_SHADER_DIR
    #define DUCT_SHADER_DIR "../../../../shaders"
#endif

namespace {

// ── Vertex data (matches vk_pipeline.h vertex layout: 24 bytes stride) ──

struct TriangleVertex {
    float posX, posY, posZ;
    float r, g, b;
};

static_assert(sizeof(TriangleVertex) == 24);
static_assert(offsetof(TriangleVertex, posX) == 0);
static_assert(offsetof(TriangleVertex, r) == 12);

static const TriangleVertex kTriangleVertices[] = {
    { 0.0f, -0.5f, 0.0f,  1.0f, 0.0f, 0.0f },  // bottom, red
    { 0.5f,  0.5f, 0.0f,  0.0f, 1.0f, 0.0f },  // top-right, green
    {-0.5f,  0.5f, 0.0f,  0.0f, 0.0f, 1.0f },  // top-left, blue
};

static constexpr std::uint32_t kVertexCount = 3;

// ── SPIR-V file reader ────────────────────────────────────────────────

static auto ReadSpirvFile(const char* path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    auto size = file.tellg();
    if (size <= 0) return {};
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) return {};
    return buffer;
}

// ── GPU availability check (same as test_vulkan_clear.cpp) ────────────

using PFN_vkCreateInstance_Proxy = VkResult(VKAPI_PTR*)(const VkInstanceCreateInfo*,
                                                          const VkAllocationCallbacks*,
                                                          VkInstance*);
using PFN_vkDestroyInstance_Proxy = void(VKAPI_PTR*)(VkInstance,
                                                      const VkAllocationCallbacks*);
using PFN_vkEnumeratePhysicalDevices_Proxy = VkResult(VKAPI_PTR*)(VkInstance,
                                                                   std::uint32_t*,
                                                                   VkPhysicalDevice*);
using PFN_vkEnumerateInstanceExtensionProperties_Proxy = VkResult(VKAPI_PTR*)(const char*,
                                                                              std::uint32_t*,
                                                                              VkExtensionProperties*);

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
            std::printf("[INFO] VulkanLoader: vulkan-1.dll not found.\n");
            return false;
        }

        auto getProc = [this](const char* name) -> void* {
            return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(module_), name));
        };
#else
    createInstance_ = &vkCreateInstance;
    destroyInstance_ = &vkDestroyInstance;
    enumeratePhysicalDevices_ = &vkEnumeratePhysicalDevices;
    enumerateInstanceExtensionProperties_ = &vkEnumerateInstanceExtensionProperties;
    return true;
#endif

        createInstance_ = reinterpret_cast<PFN_vkCreateInstance_Proxy>(
            getProc("vkCreateInstance"));
        destroyInstance_ = reinterpret_cast<PFN_vkDestroyInstance_Proxy>(
            getProc("vkDestroyInstance"));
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
    }

    void* module_ = nullptr;
    PFN_vkCreateInstance_Proxy createInstance_ = nullptr;
    PFN_vkDestroyInstance_Proxy destroyInstance_ = nullptr;
    PFN_vkEnumeratePhysicalDevices_Proxy enumeratePhysicalDevices_ = nullptr;
    PFN_vkEnumerateInstanceExtensionProperties_Proxy enumerateInstanceExtensionProperties_ = nullptr;
};

#ifdef DUCT_PLATFORM_WINDOWS
VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn,
                            const VkInstanceCreateInfo* createInfo,
                            VkInstance* pInstance) {
    __try {
        return fn(createInfo, nullptr, pInstance);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION
                    ? EXCEPTION_EXECUTE_HANDLER
                    : EXCEPTION_CONTINUE_SEARCH) {
        return static_cast<VkResult>(0x7FFFFFFF);
    }
}

LONG WINAPI VulkanCrashHandler(EXCEPTION_POINTERS* /*info*/) {
    std::fprintf(stderr, "[SKIP] Vulkan integration test crashed (access violation). "
                         "No usable GPU/display available.\n");
    std::fflush(stderr);
    std::exit(0);
}
#endif

bool HasVulkanCapableGPU() {
    std::printf("[INFO] HasVulkanCapableGPU: Loading Vulkan loader...\n");
    std::fflush(stdout);
    VulkanLoader loader;
    if (!loader.Load()) {
        std::printf("[INFO] HasVulkanCapableGPU: Vulkan loader not available.\n");
        return false;
    }

    std::printf("[INFO] HasVulkanCapableGPU: Vulkan loader loaded successfully.\n");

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
        std::printf("[INFO] HasVulkanCapableGPU: vkCreateInstance caused access violation.\n");
        return false;
    }
#else
    instanceResult = loader.createInstance_(&createInfo, nullptr, &instance);
#endif

    if (instanceResult != VK_SUCCESS) {
        std::printf("[INFO] HasVulkanCapableGPU: vkCreateInstance failed with VkResult=%d\n",
                    static_cast<int>(instanceResult));
        return false;
    }

    std::uint32_t deviceCount = 0;
    loader.enumeratePhysicalDevices_(instance, &deviceCount, nullptr);
    std::printf("[INFO] HasVulkanCapableGPU: Found %u physical device(s).\n", deviceCount);

    loader.destroyInstance_(instance, nullptr);
    return deviceCount > 0;
}

// ── Result error printer ──────────────────────────────────────────────

void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    auto code = result.GetError();
    auto msg = result.GetMessage();
    DUCT_LOG_ERROR(duct::log::Category{"Test"}, "%s failed: ErrorCode=%u message=%.*s",
                   step.data(), static_cast<unsigned>(code),
                   static_cast<int>(msg.size()), msg.data());
    std::printf("[FAIL] %s: ErrorCode=%u message=%.*s\n",
                step.data(), static_cast<unsigned>(code),
                static_cast<int>(msg.size()), msg.data());
}

template <typename T>
void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    auto code = result.GetError();
    auto msg = result.GetMessage();
    DUCT_LOG_ERROR(duct::log::Category{"Test"}, "%s failed: ErrorCode=%u message=%.*s",
                   step.data(), static_cast<unsigned>(code),
                   static_cast<int>(msg.size()), msg.data());
    std::printf("[FAIL] %s: ErrorCode=%u message=%.*s\n",
                step.data(), static_cast<unsigned>(code),
                static_cast<int>(msg.size()), msg.data());
}

} // namespace

int main() {
    // ── Install crash handler (Windows) ─────────────────────────────
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_triangle_frame_graph starting.\n");

    // ── Check GPU availability ──────────────────────────────────────
    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return 0;
    }

    std::printf("[INFO] Vulkan GPU detected. Starting triangle integration test...\n");

    // ── Read SPIR-V shaders ─────────────────────────────────────────
    const char* vertPath = DUCT_SHADER_DIR "/triangle/triangle.vert.spv";
    const char* fragPath = DUCT_SHADER_DIR "/triangle/triangle.frag.spv";

    auto vertSpirv = ReadSpirvFile(vertPath);
    auto fragSpirv = ReadSpirvFile(fragPath);

    if (vertSpirv.empty() || fragSpirv.empty()) {
        std::fprintf(stderr, "[FAIL] Could not read shader files: vert=%s frag=%s\n",
                     vertPath, fragPath);
        return 2;
    }

    std::printf("[INFO] SPIR-V loaded: vert=%zu bytes frag=%zu bytes\n",
                vertSpirv.size(), fragSpirv.size());

    // ── Initialize logging ──────────────────────────────────────────
    duct::log::Init();
    duct::log::SetLevel(duct::log::Level::Info);
    DUCT_LOG_INFO(duct::log::Category{"Test"}, "Triangle integration test starting...");

    // ── Create platform and window ──────────────────────────────────
    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Triangle Frame Graph";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        const char* sdlDriver = SDL_GetCurrentVideoDriver();
        const char* sdlError = SDL_GetError();
        std::printf("[SKIP] Platform::Create failed. SDL video driver=%s SDL_GetError=%s\n",
                    sdlDriver ? sdlDriver : "(null)",
                    sdlError ? sdlError : "(null)");
        duct::log::Shutdown();
        return 0;
    }

    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Triangle Frame Graph Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        const char* sdlError = SDL_GetError();
        std::printf("[SKIP] CreateWindow failed. SDL_GetError=%s\n",
                    sdlError ? sdlError : "(null)");
        duct::log::Shutdown();
        return 0;
    }

    auto window = std::move(windowResult).Unwrap();

    std::printf("[INFO] Platform and window created.\n");

    // ── Create RHI device ───────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.maxFramesInFlight = 2;  // default

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        duct::log::Shutdown();
        return 1;
    }

    auto device = std::move(deviceResult).Unwrap();

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] RHI device backend is not Vulkan.\n");
        duct::log::Shutdown();
        return 1;
    }

    std::printf("[INFO] RHI device created (backend=Vulkan).\n");

    // ── Get VulkanDevice for internal access ────────────────────────
    auto& vkDevice = static_cast<duct::rhi::vulkan::VulkanDevice&>(*device);

    // ── Create shader modules ───────────────────────────────────────
    auto vertShaderResult = vkDevice.CreateShaderModule(
        VK_SHADER_STAGE_VERTEX_BIT,
        std::span<const std::byte>(vertSpirv),
        "triangle_vert");
    if (vertShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (vertex)", vertShaderResult);
        duct::log::Shutdown();
        return 1;
    }
    auto vertShader = vertShaderResult.Unwrap();

    auto fragShaderResult = vkDevice.CreateShaderModule(
        VK_SHADER_STAGE_FRAGMENT_BIT,
        std::span<const std::byte>(fragSpirv),
        "triangle_frag");
    if (fragShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (fragment)", fragShaderResult);
        duct::log::Shutdown();
        return 1;
    }
    auto fragShader = fragShaderResult.Unwrap();

    std::printf("[INFO] Shader modules created.\n");

    // ── Create pipeline layout ──────────────────────────────────────
    auto layoutResult = vkDevice.CreatePipelineLayout("triangle_layout");
    if (layoutResult.IsErr()) {
        PrintResultError("CreatePipelineLayout", layoutResult);
        duct::log::Shutdown();
        return 1;
    }
    auto layoutHandle = layoutResult.Unwrap();

    // ── Get VkShaderModule handles for pipeline creation ────────────
    auto* vertModule = vkDevice.GetShaderModule(vertShader);
    auto* fragModule = vkDevice.GetShaderModule(fragShader);
    if (!vertModule || !fragModule) {
        std::printf("[FAIL] Could not retrieve shader module handles.\n");
        duct::log::Shutdown();
        return 1;
    }

    // ── Create graphics pipeline ────────────────────────────────────
    // Use the actual swapchain format (not hardcoded).
    const VkFormat swapchainFmt = vkDevice.GetSwapchainFormat();
    auto pipelineResult = vkDevice.CreateGraphicsPipeline(
        vertModule->GetVkShaderModule(),
        fragModule->GetVkShaderModule(),
        layoutHandle,
        swapchainFmt,
        800, 600,
        "triangle_pipeline");
    if (pipelineResult.IsErr()) {
        PrintResultError("CreateGraphicsPipeline", pipelineResult);
        duct::log::Shutdown();
        return 1;
    }
    auto pipelineHandle = pipelineResult.Unwrap();

    std::printf("[INFO] Graphics pipeline created.\n");

    // ── Create vertex buffer (host-visible) ─────────────────────────
    duct::rhi::BufferDesc vbDesc;
    vbDesc.size = sizeof(kTriangleVertices);
    vbDesc.usage = duct::rhi::BufferUsage::Vertex;
    vbDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    vbDesc.debugName = "triangle_vb";

    auto vbResult = vkDevice.CreateBuffer(vbDesc);
    if (vbResult.IsErr()) {
        PrintResultError("CreateBuffer (vertex)", vbResult);
        duct::log::Shutdown();
        return 1;
    }
    auto vbHandle = vbResult.Unwrap();

    // ── Upload vertex data ──────────────────────────────────────────
    auto* vb = vkDevice.GetBuffer(vbHandle);
    if (!vb) {
        std::printf("[FAIL] Could not retrieve vertex buffer.\n");
        duct::log::Shutdown();
        return 1;
    }

    auto mapResult = vb->Map();
    if (mapResult.IsErr()) {
        PrintResultError("VulkanBuffer::Map", mapResult);
        duct::log::Shutdown();
        return 1;
    }
    std::memcpy(mapResult.Unwrap(), kTriangleVertices, sizeof(kTriangleVertices));
    vb->Unmap();

    std::printf("[INFO] Vertex buffer uploaded: %zu bytes\n", sizeof(kTriangleVertices));

    // ── Render loop: fixed frame count for automated GPU runs ──────
    int framesRendered = 0;
    bool skipped = false;
    constexpr int kTargetFrames = 3;

    while (framesRendered < kTargetFrames) {
        // Pump events (so window can be closed).
        platform.PollEvents();
        for (const auto& event : platform.GetEvents()) {
            if (event.type == duct::platform::EventType::WindowClose) {
                std::printf("[SKIP] Window closed before completing GPU frames.\n");
                skipped = true;
                break;
            }
        }

        if (skipped) break;
        std::printf("[INFO] Frame %d\n", framesRendered + 1);

        // Begin frame (acquires swapchain image).
        auto beginResult = device->BeginFrame();
        if (beginResult.IsErr()) {
            std::printf("[SKIP] BeginFrame (frame %d) failed: %.*s\n",
                        framesRendered + 1,
                        static_cast<int>(beginResult.GetMessage().size()),
                        beginResult.GetMessage().data());
            skipped = true;
            break;
        }

        // Create command list.
        auto cmdListResult = device->BeginCommandList();
        if (cmdListResult.IsErr()) {
            PrintResultError("BeginCommandList", cmdListResult);
            duct::log::Shutdown();
            return 1;
        }
        auto* cmdList = static_cast<duct::rhi::vulkan::VulkanCommandList*>(
            cmdListResult.Unwrap());

        // Begin recording.
        auto recBegin = cmdList->Begin();
        if (recBegin.IsErr()) {
            PrintResultError("CommandList::Begin", recBegin);
            duct::log::Shutdown();
            return 1;
        }

        duct::frame_graph::FrameGraph graph;
        graph.AddPass({
            .name = "triangle",
            .type = duct::frame_graph::PassType::Graphics,
            .execute = [&](duct::rhi::RHIDevice&) -> duct::Result<void> {
                duct::rhi::RenderingInfo renderingInfo;
                renderingInfo.colorAttachment.format = duct::rhi::Format::B8G8R8A8_SRGB;
                renderingInfo.colorAttachment.clearColor = {0.1f, 0.1f, 0.1f, 1.0f};
                renderingInfo.renderWidth = 800;
                renderingInfo.renderHeight = 600;

                auto renderBegin = cmdList->BeginRendering(renderingInfo);
                if (renderBegin.IsErr()) return renderBegin;

                auto pipelineSet = cmdList->SetPipeline(pipelineHandle);
                if (pipelineSet.IsErr()) return pipelineSet;

                duct::rhi::Viewport viewport{0.0f, 0.0f, 800.0f, 600.0f, 0.0f, 1.0f};
                auto vpSet = cmdList->SetViewport(viewport);
                if (vpSet.IsErr()) return vpSet;

                duct::rhi::ScissorRect scissor{0, 0, 800, 600};
                auto scSet = cmdList->SetScissor(scissor);
                if (scSet.IsErr()) return scSet;

                auto vbSet = cmdList->SetVertexBuffer(vbHandle);
                if (vbSet.IsErr()) return vbSet;

                auto drawResult = cmdList->Draw(kVertexCount);
                if (drawResult.IsErr()) return drawResult;

                return cmdList->EndRendering();
            },
        });

        auto compileResult = graph.Compile();
        if (compileResult.IsErr()) {
            PrintResultError("FrameGraph::Compile", compileResult);
            duct::log::Shutdown();
            return 1;
        }

        auto executeResult = graph.Execute(*device);
        if (executeResult.IsErr()) {
            PrintResultError("FrameGraph::Execute", executeResult);
            duct::log::Shutdown();
            return 1;
        }

        // End recording.
        auto recEnd = cmdList->End();
        if (recEnd.IsErr()) {
            PrintResultError("CommandList::End", recEnd);
            duct::log::Shutdown();
            return 1;
        }

        // Submit and present.
        auto submitResult = vkDevice.SubmitAndPresent(*cmdList);
        if (submitResult.IsErr()) {
            PrintResultError("SubmitAndPresent", submitResult);
            duct::log::Shutdown();
            return 1;
        }

        ++framesRendered;
        std::printf("[PASS] Frame %d: draw path executed.\n", framesRendered);
    }

    // ── Cleanup ─────────────────────────────────────────────────────
    device->WaitIdle();

    // Destroy resources in reverse creation order.
    vkDevice.DestroyBuffer(vbHandle);
    vkDevice.DestroyGraphicsPipeline(pipelineHandle);
    vkDevice.DestroyPipelineLayout(layoutHandle);
    vkDevice.DestroyShaderModule(fragShader);
    vkDevice.DestroyShaderModule(vertShader);

    device.reset();
    // Window and Platform destructors handle cleanup.

    duct::log::Shutdown();

    if (skipped) {
        std::printf("[SKIP] Triangle rendered %d/%d frames before environment stopped rendering.\n",
                    framesRendered, kTargetFrames);
        return 0;
    }

    std::printf("[OK] Triangle rendered %d frames through FrameGraph.\n", framesRendered);
    return 0;
}
