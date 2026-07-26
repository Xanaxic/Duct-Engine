// Integration test: Triangle rendering through the full pipeline.
// Platform -> Window -> RHI Device -> Shader -> Buffer -> Pipeline ->
// CommandList -> Submit -> Present. Renders 3 frames.
//
// Requires a Vulkan-capable GPU. Skips gracefully if none is available.
//
// Returns a structured GPU test outcome so GTest XML distinguishes environment skips from passes.

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"

#include <gtest/gtest.h>

#include <array>

#include <cstddef>

#include <cstdio>

#include <cstdlib>

#include <cstring>

#include <fstream>

#include <span>

#include <string>

#include <string_view>

#include <utility>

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
    float posX = 0.0F;
    float posY = 0.0F;
    float posZ = 0.0F;
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
};

static_assert(sizeof(TriangleVertex) == 24);
static_assert(offsetof(TriangleVertex, posX) == 0);
static_assert(offsetof(TriangleVertex, r) == 12);

static constexpr std::array<TriangleVertex, 3> kTriangleVertices{{
    {.posX = 0.0F, .posY = -0.5F, .posZ = 0.0F, .r = 1.0F, .g = 0.0F, .b = 0.0F},
    {.posX = 0.5F, .posY = 0.5F, .posZ = 0.0F, .r = 0.0F, .g = 1.0F, .b = 0.0F},
    {.posX = -0.5F, .posY = 0.5F, .posZ = 0.0F, .r = 0.0F, .g = 0.0F, .b = 1.0F},
}};

static constexpr std::uint32_t kVertexCount = static_cast<std::uint32_t>(kTriangleVertices.size());

// ── SPIR-V file reader ────────────────────────────────────────────────

static auto ReadSpirvFile(const char* path) -> duct::Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::FileNotFound, std::string("Could not open SPIR-V file: ") + path,
            duct::ErrorSubsystem::Rendering);
    }
    auto size = file.tellg();
    if (size <= 0) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::FileCorrupted, std::string("SPIR-V file is empty: ") + path,
            duct::ErrorSubsystem::Rendering);
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::FileCorrupted, std::string("Could not read SPIR-V file: ") + path,
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

// ── GPU availability check (same as test_vulkan_clear.cpp) ────────────

using PFN_vkCreateInstance_Proxy = VkResult(VKAPI_PTR*)(const VkInstanceCreateInfo*,
                                                        const VkAllocationCallbacks*, VkInstance*);
using PFN_vkDestroyInstance_Proxy = void(VKAPI_PTR*)(VkInstance, const VkAllocationCallbacks*);
using PFN_vkEnumeratePhysicalDevices_Proxy = VkResult(VKAPI_PTR*)(VkInstance, std::uint32_t*,
                                                                  VkPhysicalDevice*);
using PFN_vkEnumerateInstanceExtensionProperties_Proxy =
    VkResult(VKAPI_PTR*)(const char*, std::uint32_t*, VkExtensionProperties*);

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
VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn, const VkInstanceCreateInfo* createInfo,
                            VkInstance* pInstance) {
    __try {
        return fn(createInfo, nullptr, pInstance);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        return static_cast<VkResult>(0x7FFFFFFF);
    }
}

LONG WINAPI VulkanCrashHandler(EXCEPTION_POINTERS* /*info*/) {
    std::fprintf(stderr, "[FAIL] Vulkan integration test crashed (access violation).\n");
    std::fflush(stderr);
    std::exit(1);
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
    VkResult enumResult = loader.enumeratePhysicalDevices_(instance, &deviceCount, nullptr);
    if (enumResult != VK_SUCCESS) {
        std::printf("[INFO] HasVulkanCapableGPU: vkEnumeratePhysicalDevices failed with "
                    "VkResult=%d\n",
                    static_cast<int>(enumResult));
        loader.destroyInstance_(instance, nullptr);
        return false;
    }
    std::printf("[INFO] HasVulkanCapableGPU: Found %u physical device(s).\n", deviceCount);

    loader.destroyInstance_(instance, nullptr);
    return deviceCount > 0;
}

// ── Result error printer ──────────────────────────────────────────────

void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    auto code = result.GetError().Code();
    auto msg = result.GetError().Message();
    DUCT_LOG_ERROR(duct::log::Category{"Test"}, "%s failed: ErrorCode=%u message=%.*s", step.data(),
                   static_cast<unsigned>(code), static_cast<int>(msg.size()), msg.data());
    std::printf("[FAIL] %s: ErrorCode=%u message=%.*s\n", step.data(), static_cast<unsigned>(code),
                static_cast<int>(msg.size()), msg.data());
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    auto code = result.GetError().Code();
    auto msg = result.GetError().Message();
    DUCT_LOG_ERROR(duct::log::Category{"Test"}, "%s failed: ErrorCode=%u message=%.*s", step.data(),
                   static_cast<unsigned>(code), static_cast<int>(msg.size()), msg.data());
    std::printf("[FAIL] %s: ErrorCode=%u message=%.*s\n", step.data(), static_cast<unsigned>(code),
                static_cast<int>(msg.size()), msg.data());
}

} // namespace

auto RunTriangleFrameGraphIntegration() -> duct::tests::rendering::GpuTestOutcome {
    // ── Install crash handler (Windows) ─────────────────────────────
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_triangle_frame_graph starting.\n");

    // ── Check GPU availability ──────────────────────────────────────
    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return duct::tests::rendering::GpuTestOutcome::Skipped("No Vulkan-capable GPU found");
    }

    std::printf("[INFO] Vulkan GPU detected. Starting triangle integration test...\n");

    // ── Read SPIR-V shaders ─────────────────────────────────────────
    const char* vertPath = DUCT_SHADER_DIR "/triangle/triangle.vert.spv";
    const char* fragPath = DUCT_SHADER_DIR "/triangle/triangle.frag.spv";

    auto vertSpirvResult = ReadSpirvFile(vertPath);
    if (vertSpirvResult.IsErr()) {
        std::fprintf(stderr, "[FAIL] %.*s\n",
                     static_cast<int>(vertSpirvResult.GetError().Message().size()),
                     vertSpirvResult.GetError().Message().data());
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Vertex shader bytecode could not be loaded");
    }

    auto fragSpirvResult = ReadSpirvFile(fragPath);
    if (fragSpirvResult.IsErr()) {
        std::fprintf(stderr, "[FAIL] %.*s\n",
                     static_cast<int>(fragSpirvResult.GetError().Message().size()),
                     fragSpirvResult.GetError().Message().data());
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Fragment shader bytecode could not be loaded");
    }

    auto vertSpirv = std::move(vertSpirvResult).Unwrap();
    auto fragSpirv = std::move(fragSpirvResult).Unwrap();

    std::printf("[INFO] SPIR-V loaded: vert=%zu bytes frag=%zu bytes\n", vertSpirv.size(),
                fragSpirv.size());

    // ── Initialize logging ──────────────────────────────────────────
    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return duct::tests::rendering::GpuTestOutcome::Failed("log::Init failed");
    }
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
                    sdlDriver ? sdlDriver : "(null)", sdlError ? sdlError : "(null)");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped(
            "Platform::Create failed: no usable display");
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
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped("CreateWindow failed");
    }

    auto window = std::move(windowResult).Unwrap();

    std::printf("[INFO] Platform and window created.\n");

    // ── Create RHI device ───────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.validationPolicy = duct::rhi::RHIValidationPolicy::Optional;
    rhiConfig.maxFramesInFlight = 2; // default

    auto adapterSelection = duct::tests::rendering::SelectGpuTestAdapter(rhiConfig, window);
    if (adapterSelection.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped(std::string(adapterSelection.step) +
                                                               ": " + adapterSelection.message);
    }
    if (adapterSelection.status != duct::tests::rendering::GpuWindowSetupStatus::Ready) {
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(std::string(adapterSelection.step) +
                                                              ": " + adapterSelection.message);
    }

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, *adapterSelection.adapter, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("CreateRHIDevice failed");
    }

    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    const auto primaryTarget = created.primaryPresentationTarget;

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] RHI device backend is not Vulkan.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("RHI device backend is not Vulkan");
    }

    std::printf("[INFO] RHI device created (backend=Vulkan).\n");

    // ── Query primary presentation-target properties ────────────────
    auto targetInfoResult = device->GetPresentationTargetInfo(primaryTarget);
    if (targetInfoResult.IsErr()) {
        std::printf("[FAIL] Presentation target query failed: %.*s\n",
                    static_cast<int>(targetInfoResult.GetError().Message().size()),
                    targetInfoResult.GetError().Message().data());
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("Presentation target query failed");
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    const duct::rhi::Format presentationFormat = targetInfo.colorFormat;
    std::printf("[INFO] Presentation target: %ux%u format=%d\n", targetInfo.width,
                targetInfo.height, static_cast<int>(presentationFormat));

    // ── Create shader modules (RHI API) ─────────────────────────────
    duct::rhi::ShaderModuleDesc vertDesc;
    vertDesc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    vertDesc.stage = duct::rhi::ShaderStage::Vertex;
    vertDesc.bytecode = std::span<const std::byte>(vertSpirv);
    vertDesc.debugName = "triangle_vert";
    auto vertShaderResult = device->CreateShaderModule(vertDesc);
    if (vertShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (vertex)", vertShaderResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Vertex shader module creation failed");
    }
    auto vertShader = vertShaderResult.Unwrap();

    duct::rhi::ShaderModuleDesc fragDesc;
    fragDesc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    fragDesc.stage = duct::rhi::ShaderStage::Fragment;
    fragDesc.bytecode = std::span<const std::byte>(fragSpirv);
    fragDesc.debugName = "triangle_frag";
    auto fragShaderResult = device->CreateShaderModule(fragDesc);
    if (fragShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (fragment)", fragShaderResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Fragment shader module creation failed");
    }
    auto fragShader = fragShaderResult.Unwrap();

    std::printf("[INFO] Shader modules created via RHI API.\n");

    // ── Create pipeline layout (RHI API) ─────────────────────────────
    duct::rhi::PipelineLayoutDesc layoutDesc;
    layoutDesc.debugName = "triangle_layout";
    auto layoutResult = device->CreatePipelineLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        PrintResultError("CreatePipelineLayout", layoutResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("Pipeline layout creation failed");
    }
    auto layoutHandle = layoutResult.Unwrap();

    // ── Create graphics pipeline (RHI API) ───────────────────────────
    // Triangle vertex layout: binding 0, stride 24, location 0 pos (Float32x3),
    // location 1 color (Float32x3)
    duct::rhi::VertexAttributeDesc triangleAttrs[]{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
    };
    duct::rhi::VertexBufferLayoutDesc triangleLayout{
        .binding = 0,
        .stride = 24,
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(triangleAttrs, 2),
    };

    duct::rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = vertShader;
    pipelineDesc.fragmentShader = fragShader;
    pipelineDesc.pipelineLayout = layoutHandle;
    pipelineDesc.colorAttachmentFormat = presentationFormat;
    pipelineDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers =
        std::span<const duct::rhi::VertexBufferLayoutDesc>(&triangleLayout, 1);
    pipelineDesc.debugName = "triangle_pipeline";

    auto pipelineResult = device->CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        PrintResultError("CreateGraphicsPipeline", pipelineResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("Graphics pipeline creation failed");
    }
    auto pipelineHandle = pipelineResult.Unwrap();

    std::printf("[INFO] Graphics pipeline created via RHI API.\n");

    // ── Create vertex buffer (CPU-visible) ───────────────────────────
    duct::rhi::BufferDesc vbDesc;
    const auto vertexBytes = std::as_bytes(std::span{kTriangleVertices});

    vbDesc.size = vertexBytes.size();
    vbDesc.usage = duct::rhi::BufferUsage::Vertex;
    vbDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    vbDesc.debugName = "triangle_vb";

    auto vbResult = device->CreateBuffer(vbDesc);
    if (vbResult.IsErr()) {
        PrintResultError("CreateBuffer (vertex)", vbResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("Vertex buffer creation failed");
    }
    auto vbHandle = vbResult.Unwrap();

    // ── Upload vertex data via RHI WriteBuffer ───────────────────────
    auto writeResult = device->WriteBuffer(vbHandle, 0, vertexBytes);
    if (writeResult.IsErr()) {
        PrintResultError("WriteBuffer", writeResult);
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed("Vertex buffer upload failed");
    }

    std::printf("[INFO] Vertex buffer uploaded via RHI WriteBuffer: %zu bytes\n",
                vertexBytes.size());

    // ── Render loop: fixed frame count for automated GPU runs ──────
    int framesRendered = 0;
    std::string skipReason;
    constexpr int kTargetFrames = 3;

    while (framesRendered < kTargetFrames) {
        // Pump events (so window can be closed).
        (void)platform.PollEvents(); // errors are non-fatal in smoke tests
        for (const auto& event : platform.GetEvents()) {
            if (event.type == duct::platform::EventType::WindowClose) {
                std::printf("[SKIP] Window closed before completing GPU frames.\n");
                skipReason = "Window closed before completing GPU frames";
                break;
            }
        }

        if (!skipReason.empty())
            break;
        std::printf("[INFO] Frame %d\n", framesRendered + 1);

        // Begin an explicit presentation batch and acquire the primary target.
        auto beginResult = duct::tests::rendering::BeginPresentationFrame(*device, primaryTarget);
        if (beginResult.IsErr()) {
            std::printf("[SKIP] BeginPresentationFrame (frame %d) failed: %.*s\n",
                        framesRendered + 1,
                        static_cast<int>(beginResult.GetError().Message().size()),
                        beginResult.GetError().Message().data());
            skipReason = "Presentation target became unavailable before completing GPU frames";
            break;
        }
        auto active = std::move(beginResult).Unwrap();
        if (active.acquired.size() != 1U) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            std::printf("[FAIL] Primary presentation batch did not acquire exactly one target.\n");
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Primary presentation batch did not acquire exactly one target");
        }
        const auto acquired = active.acquired.front();
        const std::uint32_t fbWidth = acquired.info.width;
        const std::uint32_t fbHeight = acquired.info.height;

        // Create command list.
        auto cmdListResult = device->BeginCommandList();
        if (cmdListResult.IsErr()) {
            PrintResultError("BeginCommandList", cmdListResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("Command list creation failed");
        }
        auto* cmdList = cmdListResult.Unwrap();

        // Begin recording.
        auto recBegin = cmdList->Begin();
        if (recBegin.IsErr()) {
            PrintResultError("CommandList::Begin", recBegin);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Command list recording could not begin");
        }

        duct::frame_graph::FrameGraph graph;
        auto presentationResource = graph.GetBuilder().ImportPresentationTarget(
            "triangle_primary_presentation", acquired.target, acquired.info, active.frame);
        if (presentationResource.IsErr()) {
            PrintResultError("FrameGraphBuilder::ImportPresentationTarget", presentationResource);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "FrameGraph presentation-target import failed");
        }
        auto passResult = graph.GetBuilder().BeginPass(
            "triangle", duct::frame_graph::PassType::Graphics,
            [&](duct::frame_graph::ExecuteContext& ctx) -> duct::Result<void> {
                duct::rhi::RenderingInfo renderingInfo;
                renderingInfo.colorAttachment.target.kind =
                    duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
                renderingInfo.colorAttachment.target.presentationTarget = acquired.target;
                renderingInfo.colorAttachment.format = acquired.info.colorFormat;
                renderingInfo.colorAttachment.clearColor = {0.1f, 0.1f, 0.1f, 1.0f};
                renderingInfo.renderWidth = fbWidth;
                renderingInfo.renderHeight = fbHeight;

                auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
                if (renderBegin.IsErr())
                    return renderBegin;

                auto pipelineSet = ctx.commandList.SetPipeline(pipelineHandle);
                if (pipelineSet.IsErr())
                    return pipelineSet;

                duct::rhi::Viewport viewport{
                    0.0f, 0.0f, static_cast<float>(fbWidth), static_cast<float>(fbHeight),
                    0.0f, 1.0f};
                auto vpSet = ctx.commandList.SetViewport(viewport);
                if (vpSet.IsErr())
                    return vpSet;

                duct::rhi::ScissorRect scissor{0, 0, fbWidth, fbHeight};
                auto scSet = ctx.commandList.SetScissor(scissor);
                if (scSet.IsErr())
                    return scSet;

                auto vbSet = ctx.commandList.SetVertexBuffer(vbHandle);
                if (vbSet.IsErr())
                    return vbSet;

                auto drawResult = ctx.commandList.Draw(kVertexCount);
                if (drawResult.IsErr())
                    return drawResult;

                return ctx.commandList.EndRendering();
            });
        if (passResult.IsOk()) {
            passResult = graph.GetBuilder().SetColorAttachment(
                presentationResource.Unwrap(), duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
        }
        if (passResult.IsErr()) {
            PrintResultError("FrameGraphBuilder::BeginPass", passResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "FrameGraph triangle pass construction failed");
        }

        auto compileResult = graph.Compile();
        if (compileResult.IsErr()) {
            PrintResultError("FrameGraph::Compile", compileResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("FrameGraph compilation failed");
        }

        auto executeResult = graph.Execute(*device, *cmdList, {});
        if (executeResult.IsErr()) {
            PrintResultError("FrameGraph::Execute", executeResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("FrameGraph execution failed");
        }

        // End recording.
        auto recEnd = cmdList->End();
        if (recEnd.IsErr()) {
            PrintResultError("CommandList::End", recEnd);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed(
                "Command list recording could not end");
        }

        // Submit and present (RHI API).
        auto submitResult = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
            device->SubmitAndPresent(std::move(active.batch), *cmdList));
        if (submitResult.IsErr()) {
            PrintResultError("SubmitAndPresent", submitResult);
            (void)duct::log::Shutdown();
            return duct::tests::rendering::GpuTestOutcome::Failed("SubmitAndPresent failed");
        }

        ++framesRendered;
        std::printf("[PASS] Frame %d: draw path executed via RHI API.\n", framesRendered);
    }

    // ── Cleanup ─────────────────────────────────────────────────────
    device->WaitIdle();

    // Destroy resources in reverse creation order.
    device->DestroyBuffer(vbHandle);
    device->DestroyGraphicsPipeline(pipelineHandle);
    device->DestroyPipelineLayout(layoutHandle);
    device->DestroyShaderModule(fragShader);
    device->DestroyShaderModule(vertShader);

    device.reset();
    // Window and Platform destructors handle cleanup.

    (void)duct::log::Shutdown();

    if (!skipReason.empty()) {
        std::printf("[SKIP] Triangle rendered %d/%d frames before environment stopped rendering.\n",
                    framesRendered, kTargetFrames);
        return duct::tests::rendering::GpuTestOutcome::Skipped(std::move(skipReason));
    }

    std::printf("[OK] Triangle rendered %d frames through FrameGraph.\n", framesRendered);
    return duct::tests::rendering::GpuTestOutcome::Passed();
}

TEST(TriangleFrameGraphIntegration, RendersTriangleFrames) {
    const auto outcome = RunTriangleFrameGraphIntegration();
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}
