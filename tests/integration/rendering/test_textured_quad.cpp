// Integration test: Textured quad rendering through the full pipeline.
// Platform -> Window -> RHI Device -> Shader -> Texture -> Sampler ->
// Descriptor -> Pipeline -> CommandList -> Submit -> Present. Renders 3 frames.
//
// Requires a Vulkan-capable GPU. Skips gracefully if none is available.
//
// Returns a structured GPU test outcome so GTest XML distinguishes environment skips from passes.

#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/platform/platform.h"
#include "engine/platform/vulkan_surface.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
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
        std::printf("[INFO] HasVulkanCapableGPU: vkEnumeratePhysicalDevices failed "
                    "with VkResult=%d\n",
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

using GpuTestOutcome = duct::tests::rendering::GpuTestOutcome;
using GpuTestOutcomeStatus = duct::tests::rendering::GpuTestOutcomeStatus;

auto RunTexturedQuadIntegration() -> GpuTestOutcome {
    // ── Install crash handler (Windows) ─────────────────────────────
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_textured_quad starting.\n");

    // ── Check GPU availability ──────────────────────────────────────
    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return GpuTestOutcome::Skipped("No Vulkan-capable GPU found");
    }

    std::printf("[INFO] Vulkan GPU detected. Starting textured quad integration test...\n");

    // ── Read SPIR-V shaders ─────────────────────────────────────────
    const char* vertPath = DUCT_SHADER_DIR "/textured_quad/textured_quad.vert.spv";
    const char* fragPath = DUCT_SHADER_DIR "/textured_quad/textured_quad.frag.spv";

    auto vertSpirvResult = ReadSpirvFile(vertPath);
    if (vertSpirvResult.IsErr()) {
        std::fprintf(stderr, "[FAIL] %.*s\n",
                     static_cast<int>(vertSpirvResult.GetError().Message().size()),
                     vertSpirvResult.GetError().Message().data());
        return GpuTestOutcome::Failed("Vertex shader bytecode could not be loaded");
    }

    auto fragSpirvResult = ReadSpirvFile(fragPath);
    if (fragSpirvResult.IsErr()) {
        std::fprintf(stderr, "[FAIL] %.*s\n",
                     static_cast<int>(fragSpirvResult.GetError().Message().size()),
                     fragSpirvResult.GetError().Message().data());
        return GpuTestOutcome::Failed("Fragment shader bytecode could not be loaded");
    }

    auto vertSpirv = std::move(vertSpirvResult).Unwrap();
    auto fragSpirv = std::move(fragSpirvResult).Unwrap();

    std::printf("[INFO] SPIR-V loaded: vert=%zu bytes frag=%zu bytes\n", vertSpirv.size(),
                fragSpirv.size());

    // ── Initialize logging ──────────────────────────────────────────
    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return GpuTestOutcome::Failed("log::Init failed");
    }
    duct::log::SetLevel(duct::log::Level::Info);
    DUCT_LOG_INFO(duct::log::Category{"Test"}, "Textured quad integration test starting...");

    // ── Create platform and window ──────────────────────────────────
    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Textured Quad";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        const char* sdlDriver = SDL_GetCurrentVideoDriver();
        const char* sdlError = SDL_GetError();
        std::printf("[SKIP] Platform::Create failed. SDL video driver=%s SDL_GetError=%s\n",
                    sdlDriver ? sdlDriver : "(null)", sdlError ? sdlError : "(null)");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Skipped("Platform::Create failed: no usable display");
    }

    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Textured Quad Test";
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
        return GpuTestOutcome::Skipped("CreateWindow failed");
    }

    auto window = std::move(windowResult).Unwrap();

    std::printf("[INFO] Platform and window created.\n");

    // ── Create RHI device ───────────────────────────────────────────
    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.validationPolicy = duct::rhi::RHIValidationPolicy::Optional;
    rhiConfig.maxFramesInFlight = 2;

    auto adapterSelection = duct::tests::rendering::SelectGpuTestAdapter(rhiConfig, window);
    if (adapterSelection.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Skipped(std::string(adapterSelection.step) + ": " +
                                       adapterSelection.message);
    }
    if (adapterSelection.status != duct::tests::rendering::GpuWindowSetupStatus::Ready) {
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed(std::string(adapterSelection.step) + ": " +
                                      adapterSelection.message);
    }

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, *adapterSelection.adapter, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("CreateRHIDevice failed");
    }

    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    const auto primaryTarget = created.primaryPresentationTarget;

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] RHI device backend is not Vulkan.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("RHI device backend is not Vulkan");
    }

    std::printf("[INFO] RHI device created (backend=Vulkan).\n");

    // ── Query primary presentation-target properties ────────────────
    auto targetInfoResult = device->GetPresentationTargetInfo(primaryTarget);
    if (targetInfoResult.IsErr()) {
        std::printf("[FAIL] Presentation target query failed: %.*s\n",
                    static_cast<int>(targetInfoResult.GetError().Message().size()),
                    targetInfoResult.GetError().Message().data());
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Presentation target query failed");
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
    vertDesc.debugName = "textured_quad_vert";
    auto vertShaderResult = device->CreateShaderModule(vertDesc);
    if (vertShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (vertex)", vertShaderResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Vertex shader module creation failed");
    }
    auto vertShader = vertShaderResult.Unwrap();

    duct::rhi::ShaderModuleDesc fragDesc;
    fragDesc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    fragDesc.stage = duct::rhi::ShaderStage::Fragment;
    fragDesc.bytecode = std::span<const std::byte>(fragSpirv);
    fragDesc.debugName = "textured_quad_frag";
    auto fragShaderResult = device->CreateShaderModule(fragDesc);
    if (fragShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (fragment)", fragShaderResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Fragment shader module creation failed");
    }
    auto fragShader = fragShaderResult.Unwrap();

    std::printf("[INFO] Shader modules created via RHI API.\n");

    // ── Create GPU Runtime ──────────────────────────────────────────
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = device.get()});
    if (runtimeResult.IsErr()) {
        PrintResultError("GpuRuntime::Create", runtimeResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("GpuRuntime::Create failed");
    }
    auto gpuRuntime = std::move(runtimeResult).Unwrap();

    std::printf("[INFO] GpuRuntime created.\n");

    // ── Create checkerboard texture data ────────────────────────────
    // 2x2 checkerboard: each cell is 2x2 pixels, RGBA8 (white/red)
    constexpr std::uint32_t kTexWidth = 4;
    constexpr std::uint32_t kTexHeight = 4;
    std::byte checkerData[kTexWidth * kTexHeight * 4];

    for (std::uint32_t y = 0; y < kTexHeight; ++y) {
        for (std::uint32_t x = 0; x < kTexWidth; ++x) {
            const bool isWhite = ((x / 2) + (y / 2)) % 2 == 0;
            const std::uint32_t idx = (y * kTexWidth + x) * 4;
            checkerData[idx + 0] = static_cast<std::byte>(255);               // R
            checkerData[idx + 1] = static_cast<std::byte>(isWhite ? 255 : 0); // G
            checkerData[idx + 2] = static_cast<std::byte>(isWhite ? 255 : 0); // B
            checkerData[idx + 3] = static_cast<std::byte>(255);               // A
        }
    }

    // ── Create texture ──────────────────────────────────────────────
    duct::rhi::TextureDesc texDesc{};
    texDesc.width = kTexWidth;
    texDesc.height = kTexHeight;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    texDesc.debugName = "CheckerTexture";

    auto texResult = device->CreateTexture(texDesc);
    if (texResult.IsErr()) {
        PrintResultError("CreateTexture", texResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Texture creation failed");
    }
    auto textureHandle = texResult.Unwrap();

    std::printf("[INFO] Texture created: %ux%u RGBA8\n", kTexWidth, kTexHeight);

    // ── Upload texture via GpuRuntime ───────────────────────────────
    duct::gpu_runtime::GpuTextureUploadRequest uploadReq{};
    uploadReq.dst = textureHandle;
    uploadReq.width = kTexWidth;
    uploadReq.height = kTexHeight;
    uploadReq.format = duct::rhi::Format::R8G8B8A8_UNorm;
    uploadReq.data = {checkerData, sizeof(checkerData)};

    auto uploadResult = gpuRuntime.UploadTexture2D(uploadReq);
    if (uploadResult.IsErr()) {
        PrintResultError("UploadTexture2D", uploadResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Texture upload failed");
    }
    auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        PrintResultError("ConsumeUpload", consumeResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Texture upload completion failed");
    }

    std::printf("[INFO] Texture uploaded via GpuRuntime: %zu bytes\n", sizeof(checkerData));

    // ── Create sampler ──────────────────────────────────────────────
    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = duct::rhi::FilterMode::Nearest;
    samplerDesc.magFilter = duct::rhi::FilterMode::Nearest;
    samplerDesc.addressU = duct::rhi::AddressMode::Repeat;
    samplerDesc.addressV = duct::rhi::AddressMode::Repeat;
    samplerDesc.debugName = "CheckerSampler";

    auto samplerResult = device->CreateSampler(samplerDesc);
    if (samplerResult.IsErr()) {
        PrintResultError("CreateSampler", samplerResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Sampler creation failed");
    }
    auto samplerHandle = samplerResult.Unwrap();

    std::printf("[INFO] Sampler created.\n");

    // ── Create bind group layout ─────────────────────────────────────
    duct::rhi::BindGroupLayoutEntry binding{};
    binding.binding = 0;
    binding.type = duct::rhi::BindingType::CombinedImageSampler;
    binding.stages = duct::rhi::ShaderStageMask::Fragment;
    binding.count = 1;

    duct::rhi::BindGroupLayoutDesc layoutDesc{};
    layoutDesc.bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(&binding, 1);
    layoutDesc.debugName = "TexturedQuadLayout";

    auto layoutResult = device->CreateBindGroupLayout(layoutDesc);
    if (layoutResult.IsErr()) {
        PrintResultError("CreateBindGroupLayout", layoutResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Bind-group layout creation failed");
    }
    auto bindGroupLayoutHandle = layoutResult.Unwrap();

    std::printf("[INFO] Bind group layout created.\n");

    // ── Allocate bind group ─────────────────────────────────────
    auto bindGroupResult = device->AllocateBindGroup(bindGroupLayoutHandle);
    if (bindGroupResult.IsErr()) {
        PrintResultError("AllocateBindGroup", bindGroupResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Bind-group allocation failed");
    }
    auto bindGroupHandle = bindGroupResult.Unwrap();

    std::printf("[INFO] Bind group allocated.\n");

    // ── Update bind group ───────────────────────────────────────
    duct::rhi::BindGroupWrite write{};
    write.bindGroup = bindGroupHandle;
    write.binding = 0;
    write.type = duct::rhi::BindingType::CombinedImageSampler;
    write.image.texture = textureHandle;
    write.image.sampler = samplerHandle;

    std::array<duct::rhi::BindGroupWrite, 1> writes{write};
    auto updateResult = device->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        PrintResultError("UpdateBindGroup", updateResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Bind-group update failed");
    }

    std::printf("[INFO] Bind group updated (texture + sampler bound).\n");

    // ── Create pipeline layout with descriptor ─────────────────────
    duct::rhi::PipelineLayoutDesc pipelineLayoutDesc{};
    pipelineLayoutDesc.bindGroupLayouts =
        std::span<const duct::rhi::BindGroupLayoutHandle>(&bindGroupLayoutHandle, 1);
    pipelineLayoutDesc.debugName = "TexturedQuadPipelineLayout";

    auto pipelineLayoutResult = device->CreatePipelineLayout(pipelineLayoutDesc);
    if (pipelineLayoutResult.IsErr()) {
        PrintResultError("CreatePipelineLayout", pipelineLayoutResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Pipeline layout creation failed");
    }
    auto pipelineLayoutHandle = pipelineLayoutResult.Unwrap();

    std::printf("[INFO] Pipeline layout created (with bind group layout).\n");

    // ── Create graphics pipeline ────────────────────────────────────
    // Vertex layout: binding 0, stride 16 (float2 pos + float2 uv),
    // location 0: Float32x2 (position), location 1: Float32x2 (uv)
    duct::rhi::VertexAttributeDesc posAttr{};
    posAttr.location = 0;
    posAttr.format = duct::rhi::VertexFormat::Float32x2;
    posAttr.offset = 0;

    duct::rhi::VertexAttributeDesc uvAttr{};
    uvAttr.location = 1;
    uvAttr.format = duct::rhi::VertexFormat::Float32x2;
    uvAttr.offset = sizeof(float) * 2; // after position

    std::array<duct::rhi::VertexAttributeDesc, 2> attrs{posAttr, uvAttr};

    duct::rhi::VertexBufferLayoutDesc vbLayout{};
    vbLayout.binding = 0;
    vbLayout.stride = sizeof(float) * 4; // position.xy + uv.xy
    vbLayout.attributes = attrs;

    duct::rhi::GraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.vertexShader = vertShader;
    pipelineDesc.fragmentShader = fragShader;
    pipelineDesc.pipelineLayout = pipelineLayoutHandle;
    pipelineDesc.colorAttachmentFormat = presentationFormat;
    pipelineDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.debugName = "TexturedQuadPipeline";

    auto pipelineResult = device->CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        PrintResultError("CreateGraphicsPipeline", pipelineResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Graphics pipeline creation failed");
    }
    auto pipelineHandle = pipelineResult.Unwrap();

    std::printf("[INFO] Graphics pipeline created via RHI API.\n");

    // ── Create vertex buffer (fullscreen quad, 6 vertices) ──────────
    // Two triangles forming a quad covering NDC: position.xy + uv.xy
    // Vulkan NDC: Y-down, (-1,1) is top-left, (1,-1) is bottom-right
    constexpr std::array<float, 24> quadVertices{
        // pos(x,y)     uv(u,v)
        -1.0f, 1.0f,  0.0f, 0.0f, // top-left
        1.0f,  1.0f,  1.0f, 0.0f, // top-right
        1.0f,  -1.0f, 1.0f, 1.0f, // bottom-right
        -1.0f, 1.0f,  0.0f, 0.0f, // top-left
        1.0f,  -1.0f, 1.0f, 1.0f, // bottom-right
        -1.0f, -1.0f, 0.0f, 1.0f  // bottom-left
    };
    constexpr std::uint32_t kVertexCount = 6;

    duct::rhi::BufferDesc vbDesc{};
    const auto vertexBytes = std::as_bytes(std::span{quadVertices});

    vbDesc.size = vertexBytes.size();
    vbDesc.usage = duct::rhi::BufferUsage::Vertex;
    vbDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    vbDesc.debugName = "QuadVertexBuffer";

    auto vbResult = device->CreateBuffer(vbDesc);
    if (vbResult.IsErr()) {
        PrintResultError("CreateBuffer (vertex)", vbResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Vertex buffer creation failed");
    }
    auto vbHandle = vbResult.Unwrap();

    // Upload vertex data via RHI WriteBuffer
    auto writeVBResult = device->WriteBuffer(vbHandle, 0, vertexBytes);
    if (writeVBResult.IsErr()) {
        PrintResultError("WriteBuffer (vertex)", writeVBResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Vertex buffer upload failed");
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
            return GpuTestOutcome::Failed(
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
            return GpuTestOutcome::Failed("Command list creation failed");
        }
        auto* cmdList = cmdListResult.Unwrap();

        // Begin recording.
        auto recBegin = cmdList->Begin();
        if (recBegin.IsErr()) {
            PrintResultError("CommandList::Begin", recBegin);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return GpuTestOutcome::Failed("Command list recording could not begin");
        }

        duct::frame_graph::FrameGraph graph;
        auto presentationResource = graph.GetBuilder().ImportPresentationTarget(
            "textured_quad_primary_presentation", acquired.target, acquired.info, active.frame);
        if (presentationResource.IsErr()) {
            PrintResultError("FrameGraphBuilder::ImportPresentationTarget", presentationResource);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return GpuTestOutcome::Failed("FrameGraph presentation-target import failed");
        }
        auto passResult = graph.GetBuilder().BeginPass(
            "textured_quad", duct::frame_graph::PassType::Graphics,
            [&](duct::frame_graph::ExecuteContext& ctx) -> duct::Result<void> {
                duct::rhi::RenderingInfo renderingInfo{};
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

                auto bindDescriptorResult =
                    ctx.commandList.SetBindGroup(0, pipelineLayoutHandle, bindGroupHandle);
                if (bindDescriptorResult.IsErr())
                    return bindDescriptorResult;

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
            return GpuTestOutcome::Failed("FrameGraph textured-quad pass construction failed");
        }

        auto compileResult = graph.Compile();
        if (compileResult.IsErr()) {
            PrintResultError("FrameGraph::Compile", compileResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return GpuTestOutcome::Failed("FrameGraph compilation failed");
        }

        auto executeResult = graph.Execute(*device, *cmdList, {});
        if (executeResult.IsErr()) {
            PrintResultError("FrameGraph::Execute", executeResult);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return GpuTestOutcome::Failed("FrameGraph execution failed");
        }

        // End recording.
        auto recEnd = cmdList->End();
        if (recEnd.IsErr()) {
            PrintResultError("CommandList::End", recEnd);
            (void)device->AbortPresentationBatch(std::move(active.batch));
            (void)duct::log::Shutdown();
            return GpuTestOutcome::Failed("Command list recording could not end");
        }

        // Submit and present (RHI API).
        auto submitResult = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
            device->SubmitAndPresent(std::move(active.batch), *cmdList));
        if (submitResult.IsErr()) {
            PrintResultError("SubmitAndPresent", submitResult);
            (void)duct::log::Shutdown();
            return GpuTestOutcome::Failed("SubmitAndPresent failed");
        }

        ++framesRendered;
        std::printf("[PASS] Frame %d: draw path executed via RHI API.\n", framesRendered);
    }

    // ── Cleanup ─────────────────────────────────────────────────────
    device->WaitIdle();

    // Destroy resources in reverse creation order.
    device->DestroyGraphicsPipeline(pipelineHandle);
    device->DestroyPipelineLayout(pipelineLayoutHandle);
    device->FreeBindGroup(bindGroupHandle);
    device->DestroyBindGroupLayout(bindGroupLayoutHandle);
    device->DestroySampler(samplerHandle);
    device->DestroyTexture(textureHandle);
    device->DestroyBuffer(vbHandle);
    device->DestroyShaderModule(fragShader);
    device->DestroyShaderModule(vertShader);

    device.reset();
    // Window and Platform destructors handle cleanup.

    (void)duct::log::Shutdown();

    if (!skipReason.empty()) {
        std::printf("[SKIP] Textured quad rendered %d/%d frames before environment "
                    "stopped rendering.\n",
                    framesRendered, kTargetFrames);
        return GpuTestOutcome::Skipped(std::move(skipReason));
    }

    std::printf("[OK] Textured quad rendered %d frames through FrameGraph.\n", framesRendered);
    return GpuTestOutcome::Passed();
}

TEST(TexturedQuadIntegration, RendersTexturedQuad) {
    const auto outcome = RunTexturedQuadIntegration();
    if (outcome.Status() == GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), GpuTestOutcomeStatus::Passed) << outcome.Reason();
}

auto RunGpuRetirementIntegration() -> GpuTestOutcome {
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_gpu_retirement starting.\n");

    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Retirement integration test skipped.\n");
        return GpuTestOutcome::Skipped("No Vulkan-capable GPU found");
    }

    const char* vertPath = DUCT_SHADER_DIR "/textured_quad/textured_quad.vert.spv";
    const char* fragPath = DUCT_SHADER_DIR "/textured_quad/textured_quad.frag.spv";

    auto vertSpirvResult = ReadSpirvFile(vertPath);
    if (vertSpirvResult.IsErr()) {
        std::fprintf(stderr, "[FAIL] %.*s\n",
                     static_cast<int>(vertSpirvResult.GetError().Message().size()),
                     vertSpirvResult.GetError().Message().data());
        return GpuTestOutcome::Failed("Vertex shader bytecode could not be loaded");
    }

    auto fragSpirvResult = ReadSpirvFile(fragPath);
    if (fragSpirvResult.IsErr()) {
        std::fprintf(stderr, "[FAIL] %.*s\n",
                     static_cast<int>(fragSpirvResult.GetError().Message().size()),
                     fragSpirvResult.GetError().Message().data());
        return GpuTestOutcome::Failed("Fragment shader bytecode could not be loaded");
    }

    auto vertSpirv = std::move(vertSpirvResult).Unwrap();
    auto fragSpirv = std::move(fragSpirvResult).Unwrap();

    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return GpuTestOutcome::Failed("log::Init failed");
    }
    duct::log::SetLevel(duct::log::Level::Info);

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - GPU Retirement";

    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Skipped("Platform::Create failed: no usable display");
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "GPU Retirement Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;

    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Skipped("CreateWindow failed");
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.validationPolicy = duct::rhi::RHIValidationPolicy::Optional;
    rhiConfig.maxFramesInFlight = 2;

    auto adapterSelection = duct::tests::rendering::SelectGpuTestAdapter(rhiConfig, window);
    if (adapterSelection.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Skipped(std::string(adapterSelection.step) + ": " +
                                       adapterSelection.message);
    }
    if (adapterSelection.status != duct::tests::rendering::GpuWindowSetupStatus::Ready) {
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed(std::string(adapterSelection.step) + ": " +
                                      adapterSelection.message);
    }

    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, *adapterSelection.adapter, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("CreateRHIDevice failed");
    }
    auto created = std::move(deviceResult).Unwrap();
    auto device = std::move(created.device);
    const auto primaryTarget = created.primaryPresentationTarget;

    auto targetInfoResult = device->GetPresentationTargetInfo(primaryTarget);
    if (targetInfoResult.IsErr()) {
        PrintResultError("GetPresentationTargetInfo", targetInfoResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Presentation target query failed");
    }
    const duct::rhi::Format presentationFormat = targetInfoResult.Unwrap().colorFormat;

    duct::rhi::ShaderModuleDesc vertDesc;
    vertDesc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    vertDesc.stage = duct::rhi::ShaderStage::Vertex;
    vertDesc.bytecode = std::span<const std::byte>(vertSpirv);
    vertDesc.debugName = "retirement_vert";
    auto vertShaderResult = device->CreateShaderModule(vertDesc);
    if (vertShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (vertex)", vertShaderResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Vertex shader module creation failed");
    }
    auto vertShader = vertShaderResult.Unwrap();

    duct::rhi::ShaderModuleDesc fragDesc;
    fragDesc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
    fragDesc.stage = duct::rhi::ShaderStage::Fragment;
    fragDesc.bytecode = std::span<const std::byte>(fragSpirv);
    fragDesc.debugName = "retirement_frag";
    auto fragShaderResult = device->CreateShaderModule(fragDesc);
    if (fragShaderResult.IsErr()) {
        PrintResultError("CreateShaderModule (fragment)", fragShaderResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Fragment shader module creation failed");
    }
    auto fragShader = fragShaderResult.Unwrap();

    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = device.get()});
    if (runtimeResult.IsErr()) {
        PrintResultError("GpuRuntime::Create", runtimeResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("GpuRuntime::Create failed");
    }
    auto gpuRuntime = std::move(runtimeResult).Unwrap();

    constexpr std::uint32_t kTexWidth = 4;
    constexpr std::uint32_t kTexHeight = 4;
    std::byte checkerData[kTexWidth * kTexHeight * 4];
    for (std::uint32_t y = 0; y < kTexHeight; ++y) {
        for (std::uint32_t x = 0; x < kTexWidth; ++x) {
            const bool isWhite = ((x / 2) + (y / 2)) % 2 == 0;
            const std::uint32_t idx = (y * kTexWidth + x) * 4;
            checkerData[idx + 0] = static_cast<std::byte>(255);
            checkerData[idx + 1] = static_cast<std::byte>(isWhite ? 255 : 0);
            checkerData[idx + 2] = static_cast<std::byte>(isWhite ? 255 : 0);
            checkerData[idx + 3] = static_cast<std::byte>(255);
        }
    }

    duct::rhi::TextureDesc texDesc{};
    texDesc.width = kTexWidth;
    texDesc.height = kTexHeight;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.dimension = duct::rhi::TextureDimension::Texture2D;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    texDesc.debugName = "RetirementTexture";

    auto textureAResult = device->CreateTexture(texDesc);
    if (textureAResult.IsErr()) {
        PrintResultError("CreateTexture (A)", textureAResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial texture creation failed");
    }
    auto textureA = textureAResult.Unwrap();

    duct::gpu_runtime::GpuTextureUploadRequest uploadReq{};
    uploadReq.dst = textureA;
    uploadReq.width = kTexWidth;
    uploadReq.height = kTexHeight;
    uploadReq.format = duct::rhi::Format::R8G8B8A8_UNorm;
    uploadReq.data = {checkerData, sizeof(checkerData)};
    auto uploadResult = gpuRuntime.UploadTexture2D(uploadReq);
    if (uploadResult.IsErr()) {
        PrintResultError("UploadTexture2D (A)", uploadResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial texture upload failed");
    }
    auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        PrintResultError("ConsumeUpload (A)", consumeResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial texture upload completion failed");
    }

    duct::rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = duct::rhi::FilterMode::Nearest;
    samplerDesc.magFilter = duct::rhi::FilterMode::Nearest;
    samplerDesc.addressU = duct::rhi::AddressMode::Repeat;
    samplerDesc.addressV = duct::rhi::AddressMode::Repeat;
    samplerDesc.debugName = "RetirementSampler";

    auto samplerAResult = device->CreateSampler(samplerDesc);
    if (samplerAResult.IsErr()) {
        PrintResultError("CreateSampler (A)", samplerAResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial sampler creation failed");
    }
    auto samplerA = samplerAResult.Unwrap();

    duct::rhi::BindGroupLayoutEntry binding{};
    binding.binding = 0;
    binding.type = duct::rhi::BindingType::CombinedImageSampler;
    binding.stages = duct::rhi::ShaderStageMask::Fragment;
    binding.count = 1;

    duct::rhi::BindGroupLayoutDesc layoutDesc{};
    layoutDesc.bindings = std::span<const duct::rhi::BindGroupLayoutEntry>(&binding, 1);
    layoutDesc.debugName = "RetirementLayout";

    auto bindGroupLayoutResult = device->CreateBindGroupLayout(layoutDesc);
    if (bindGroupLayoutResult.IsErr()) {
        PrintResultError("CreateBindGroupLayout", bindGroupLayoutResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Bind-group layout creation failed");
    }
    auto bindGroupLayout = bindGroupLayoutResult.Unwrap();

    auto bindGroupResult = device->AllocateBindGroup(bindGroupLayout);
    if (bindGroupResult.IsErr()) {
        PrintResultError("AllocateBindGroup", bindGroupResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Bind-group allocation failed");
    }
    auto bindGroup = bindGroupResult.Unwrap();

    duct::rhi::BindGroupWrite write{};
    write.bindGroup = bindGroup;
    write.binding = 0;
    write.type = duct::rhi::BindingType::CombinedImageSampler;
    write.image.texture = textureA;
    write.image.sampler = samplerA;
    std::array<duct::rhi::BindGroupWrite, 1> writes{write};
    auto updateResult = device->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        PrintResultError("UpdateBindGroup (A)", updateResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial bind-group update failed");
    }

    duct::rhi::PipelineLayoutDesc pipelineLayoutDesc{};
    pipelineLayoutDesc.bindGroupLayouts =
        std::span<const duct::rhi::BindGroupLayoutHandle>(&bindGroupLayout, 1);
    pipelineLayoutDesc.debugName = "RetirementPipelineLayout";
    auto pipelineLayoutResult = device->CreatePipelineLayout(pipelineLayoutDesc);
    if (pipelineLayoutResult.IsErr()) {
        PrintResultError("CreatePipelineLayout", pipelineLayoutResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Pipeline layout creation failed");
    }
    auto pipelineLayout = pipelineLayoutResult.Unwrap();

    duct::rhi::VertexAttributeDesc posAttr{};
    posAttr.location = 0;
    posAttr.format = duct::rhi::VertexFormat::Float32x2;
    posAttr.offset = 0;

    duct::rhi::VertexAttributeDesc uvAttr{};
    uvAttr.location = 1;
    uvAttr.format = duct::rhi::VertexFormat::Float32x2;
    uvAttr.offset = sizeof(float) * 2;

    std::array<duct::rhi::VertexAttributeDesc, 2> attrs{posAttr, uvAttr};

    duct::rhi::VertexBufferLayoutDesc vbLayout{};
    vbLayout.binding = 0;
    vbLayout.stride = sizeof(float) * 4;
    vbLayout.attributes = attrs;

    duct::rhi::GraphicsPipelineDesc pipelineDesc{};
    pipelineDesc.vertexShader = vertShader;
    pipelineDesc.fragmentShader = fragShader;
    pipelineDesc.pipelineLayout = pipelineLayout;
    pipelineDesc.colorAttachmentFormat = presentationFormat;
    pipelineDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers = std::span<const duct::rhi::VertexBufferLayoutDesc>(&vbLayout, 1);
    pipelineDesc.debugName = "RetirementPipeline";

    auto pipelineResult = device->CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        PrintResultError("CreateGraphicsPipeline", pipelineResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Graphics pipeline creation failed");
    }
    auto pipelineHandle = pipelineResult.Unwrap();

    constexpr std::array<float, 24> quadVertices{
        -1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f,  1.0f, 0.0f, 1.0f,  -1.0f, 1.0f, 1.0f,
        -1.0f, 1.0f, 0.0f, 0.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f, 0.0f, 1.0f,
    };

    duct::rhi::BufferDesc vbDesc{};
    const auto vertexBytes = std::as_bytes(std::span{quadVertices});
    vbDesc.size = vertexBytes.size();
    vbDesc.usage = duct::rhi::BufferUsage::Vertex;
    vbDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    vbDesc.debugName = "RetirementVertexBuffer";

    auto vbAResult = device->CreateBuffer(vbDesc);
    if (vbAResult.IsErr()) {
        PrintResultError("CreateBuffer (A)", vbAResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial vertex buffer creation failed");
    }
    auto vbA = vbAResult.Unwrap();

    auto writeVBResult = device->WriteBuffer(vbA, 0, vertexBytes);
    if (writeVBResult.IsErr()) {
        PrintResultError("WriteBuffer (A)", writeVBResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial vertex buffer upload failed");
    }

    auto renderTexturedFrame = [&]() -> duct::Result<void> {
        auto beginResult = duct::tests::rendering::BeginPresentationFrame(*device, primaryTarget);
        if (beginResult.IsErr()) {
            return duct::Result<void>::Err(std::move(beginResult).TakeError());
        }
        auto active = std::move(beginResult).Unwrap();
        if (active.acquired.size() != 1U) {
            auto abort = device->AbortPresentationBatch(std::move(active.batch));
            if (abort.IsErr()) {
                return abort;
            }
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Retirement frame did not acquire exactly one presentation target",
                duct::ErrorSubsystem::Rendering);
        }
        const auto acquired = active.acquired.front();
        const std::uint32_t fbWidth = acquired.info.width;
        const std::uint32_t fbHeight = acquired.info.height;

        auto cmdListResult = device->BeginCommandList();
        if (cmdListResult.IsErr()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            return duct::Result<void>::Err(std::move(cmdListResult).TakeError());
        }
        auto* cmdList = cmdListResult.Unwrap();

        auto recBegin = cmdList->Begin();
        if (recBegin.IsErr()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            return recBegin;
        }

        duct::frame_graph::FrameGraph graph;
        auto presentationResource = graph.GetBuilder().ImportPresentationTarget(
            "retirement_primary_presentation", acquired.target, acquired.info, active.frame);
        if (presentationResource.IsErr()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            return duct::Result<void>::Err(std::move(presentationResource).TakeError());
        }
        auto passResult = graph.GetBuilder().BeginPass(
            "retirement_textured_quad", duct::frame_graph::PassType::Graphics,
            [&](duct::frame_graph::ExecuteContext& ctx) -> duct::Result<void> {
                duct::rhi::RenderingInfo renderingInfo{};
                renderingInfo.colorAttachment.target.kind =
                    duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
                renderingInfo.colorAttachment.target.presentationTarget = acquired.target;
                renderingInfo.colorAttachment.format = acquired.info.colorFormat;
                renderingInfo.colorAttachment.clearColor = {0.1f, 0.1f, 0.1f, 1.0f};
                renderingInfo.renderWidth = fbWidth;
                renderingInfo.renderHeight = fbHeight;

                auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
                if (renderBegin.IsErr()) {
                    return renderBegin;
                }

                auto pipelineSet = ctx.commandList.SetPipeline(pipelineHandle);
                if (pipelineSet.IsErr()) {
                    return pipelineSet;
                }

                auto bindDescriptorResult =
                    ctx.commandList.SetBindGroup(0, pipelineLayout, bindGroup);
                if (bindDescriptorResult.IsErr()) {
                    return bindDescriptorResult;
                }

                duct::rhi::Viewport viewport{
                    0.0f, 0.0f, static_cast<float>(fbWidth), static_cast<float>(fbHeight),
                    0.0f, 1.0f};
                auto vpSet = ctx.commandList.SetViewport(viewport);
                if (vpSet.IsErr()) {
                    return vpSet;
                }

                duct::rhi::ScissorRect scissor{0, 0, fbWidth, fbHeight};
                auto scSet = ctx.commandList.SetScissor(scissor);
                if (scSet.IsErr()) {
                    return scSet;
                }

                auto vbSet = ctx.commandList.SetVertexBuffer(vbA);
                if (vbSet.IsErr()) {
                    return vbSet;
                }

                auto drawResult = ctx.commandList.Draw(6);
                if (drawResult.IsErr()) {
                    return drawResult;
                }

                return ctx.commandList.EndRendering();
            });
        if (passResult.IsOk()) {
            passResult = graph.GetBuilder().SetColorAttachment(
                presentationResource.Unwrap(), duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
        }
        if (passResult.IsErr()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            return passResult;
        }

        auto compileResult = graph.Compile();
        if (compileResult.IsErr()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            return compileResult;
        }

        auto executeResult = graph.Execute(*device, *cmdList, {});
        if (executeResult.IsErr()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            return executeResult;
        }

        auto recEnd = cmdList->End();
        if (recEnd.IsErr()) {
            (void)device->AbortPresentationBatch(std::move(active.batch));
            return recEnd;
        }

        return duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
            device->SubmitAndPresent(std::move(active.batch), *cmdList));
    };

    auto clearFrame = [&](const duct::rhi::ClearColor& color) -> duct::Result<void> {
        return duct::tests::rendering::SubmitPresentationClearFrame(*device, primaryTarget, color);
    };

    auto frameOneResult = renderTexturedFrame();
    if (frameOneResult.IsErr()) {
        PrintResultError("Render frame 1", frameOneResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Initial textured frame failed");
    }

    const std::uint32_t retiredBufferIndex = vbA.index;
    const std::uint32_t retiredTextureIndex = textureA.index;
    const std::uint32_t retiredSamplerIndex = samplerA.index;

    device->DestroyBuffer(vbA);
    device->DestroyTexture(textureA);
    device->DestroySampler(samplerA);

    auto oldBufferInfo = device->GetBufferInfo(vbA);
    if (oldBufferInfo.IsOk()) {
        std::printf("[FAIL] DestroyBuffer did not invalidate the old handle immediately.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Destroyed buffer handle remained valid before retirement");
    }

    auto oldTextureInfo = device->GetTextureInfo(textureA);
    if (oldTextureInfo.IsOk()) {
        std::printf("[FAIL] DestroyTexture did not invalidate the old handle immediately.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Destroyed texture handle remained valid before retirement");
    }

    auto vbBResult = device->CreateBuffer(vbDesc);
    if (vbBResult.IsErr()) {
        PrintResultError("CreateBuffer (B)", vbBResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Replacement vertex buffer creation failed");
    }
    auto vbB = vbBResult.Unwrap();
    if (vbB.index == retiredBufferIndex) {
        std::printf("[FAIL] Buffer index was reused before fence retirement.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Buffer index was reused before fence retirement");
    }

    auto textureBResult = device->CreateTexture(texDesc);
    if (textureBResult.IsErr()) {
        PrintResultError("CreateTexture (B)", textureBResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Replacement texture creation failed");
    }
    auto textureB = textureBResult.Unwrap();
    if (textureB.index == retiredTextureIndex) {
        std::printf("[FAIL] Texture index was reused before fence retirement.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Texture index was reused before fence retirement");
    }

    auto samplerBResult = device->CreateSampler(samplerDesc);
    if (samplerBResult.IsErr()) {
        PrintResultError("CreateSampler (B)", samplerBResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Replacement sampler creation failed");
    }
    auto samplerB = samplerBResult.Unwrap();
    if (samplerB.index == retiredSamplerIndex) {
        std::printf("[FAIL] Sampler index was reused before fence retirement.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Sampler index was reused before fence retirement");
    }

    duct::rhi::BindGroupWrite invalidSamplerWrite{};
    invalidSamplerWrite.bindGroup = bindGroup;
    invalidSamplerWrite.binding = 0;
    invalidSamplerWrite.type = duct::rhi::BindingType::CombinedImageSampler;
    invalidSamplerWrite.image.texture = textureB;
    invalidSamplerWrite.image.sampler = samplerA;
    std::array<duct::rhi::BindGroupWrite, 1> invalidWrites{invalidSamplerWrite};
    auto invalidSamplerUpdate = device->UpdateBindGroup(invalidWrites);
    if (invalidSamplerUpdate.IsOk()) {
        std::printf("[FAIL] DestroySampler did not invalidate the old handle immediately.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Destroyed sampler handle remained valid before retirement");
    }

    auto frameTwoResult = clearFrame({0.0f, 0.0f, 0.2f, 1.0f});
    if (frameTwoResult.IsErr()) {
        PrintResultError("Clear frame 2", frameTwoResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Retirement progress frame failed");
    }

    auto beginFrameThree = duct::tests::rendering::BeginPresentationFrame(*device, primaryTarget);
    if (beginFrameThree.IsErr()) {
        PrintResultError("BeginPresentationFrame (frame 3)", beginFrameThree);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Retirement verification frame could not begin");
    }
    auto activeFrameThree = std::move(beginFrameThree).Unwrap();

    auto vbCResult = device->CreateBuffer(vbDesc);
    if (vbCResult.IsErr()) {
        PrintResultError("CreateBuffer (C)", vbCResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Post-retirement vertex buffer creation failed");
    }
    auto vbC = vbCResult.Unwrap();
    if (vbC.index != retiredBufferIndex) {
        std::printf(
            "[FAIL] Retired buffer index was not returned to the free list after fence flush.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed(
            "Retired buffer index was not reclaimed after fence completion");
    }

    auto textureCResult = device->CreateTexture(texDesc);
    if (textureCResult.IsErr()) {
        PrintResultError("CreateTexture (C)", textureCResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Post-retirement texture creation failed");
    }
    auto textureC = textureCResult.Unwrap();
    if (textureC.index != retiredTextureIndex) {
        std::printf(
            "[FAIL] Retired texture index was not returned to the free list after fence flush.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed(
            "Retired texture index was not reclaimed after fence completion");
    }

    auto samplerCResult = device->CreateSampler(samplerDesc);
    if (samplerCResult.IsErr()) {
        PrintResultError("CreateSampler (C)", samplerCResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Post-retirement sampler creation failed");
    }
    auto samplerC = samplerCResult.Unwrap();
    if (samplerC.index != retiredSamplerIndex) {
        std::printf(
            "[FAIL] Retired sampler index was not returned to the free list after fence flush.\n");
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed(
            "Retired sampler index was not reclaimed after fence completion");
    }

    auto frameThreeResult = duct::tests::rendering::SubmitActivePresentationClearFrame(
        *device, std::move(activeFrameThree), {0.0f, 0.2f, 0.0f, 1.0f});
    if (frameThreeResult.IsErr()) {
        PrintResultError("Clear frame 3", frameThreeResult);
        (void)duct::log::Shutdown();
        return GpuTestOutcome::Failed("Post-retirement verification frame failed");
    }

    device->WaitIdle();
    device.reset();
    (void)duct::log::Shutdown();

    std::printf("[OK] GPU retirement integration test passed.\n");
    return GpuTestOutcome::Passed();
}

TEST(TexturedQuadIntegration, RetiresGpuResourcesAfterFence) {
    const auto outcome = RunGpuRetirementIntegration();
    if (outcome.Status() == GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), GpuTestOutcomeStatus::Passed) << outcome.Reason();
}
