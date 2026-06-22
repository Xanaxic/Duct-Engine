// Integration test: Real-content rendering E2E — import a downloaded glTF model
// through the asset importer, round-trip it as .ductmesh via ResourceRegistry,
// upload to a real Vulkan GPU, feed into SceneRenderer, verify draw commands,
// and present the imported model to the swapchain.
//
// This is the first test that runs real 3D content (not hand-built triangles)
// through importer -> resource -> GPU upload -> SceneRenderer -> present. It
// validates geometry and presentation only; full material/texture e2e assertions
// are a later phase.
//
// Requires a Vulkan-capable GPU, a display, AND the optional glTF sample assets
// (configure with -DDUCT_FETCH_TEST_ASSETS=ON and build duct_fetch_gltf_samples).
// Skips gracefully if any are missing.
//
// Return semantics:
//   0 + SKIP:  environment missing (no GPU, no display, or model not fetched)
//   0 + OK:    all passed
//   1 + FAIL:  engine logic failure

#include "engine/application/engine_resources.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/draw_command.h"
#include "engine/rendering/scene_renderer/gpu_environment_cache.h"
#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_mesh_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"
#include "engine/rendering/scene_renderer/loaded_mesh_resolver.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/scene_renderer/render_environment_system.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/rendering/scene_renderer/render_metrics.h"
#include "engine/rendering/scene_renderer/scene_frame_uniforms.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_importer/mesh_import.h"

#include <gtest/gtest.h>

#include <algorithm>

#include <array>

#include <chrono>

#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <filesystem>

#include <fstream>

#include <memory>

#include <string>

#include <string_view>

#include <span>

#include <thread>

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

#ifdef _WIN32

#include <process.h>
#else

#include <unistd.h>
#endif

#ifndef DUCT_GLTF_SAMPLE_ASSETS_DIR
#define DUCT_GLTF_SAMPLE_ASSETS_DIR ""
#endif

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR ""
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR ""
#endif

namespace {

using duct::ErrorCode;
using duct::resource::MeshResource;

// ── Vulkan loader / GPU probe (mirrors test_scene_renderer_e2e) ─────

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
VkResult SafeCreateInstance(PFN_vkCreateInstance_Proxy fn, const VkInstanceCreateInfo* createInfo,
                            VkInstance* instance) {
    __try {
        return fn(createInfo, nullptr, instance);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        return static_cast<VkResult>(0x7FFFFFFF);
    }
}

LONG WINAPI VulkanCrashHandler(EXCEPTION_POINTERS*) {
    std::fprintf(stderr, "[FAIL] Real-model E2E test crashed.\n");
    std::fflush(stderr);
    std::exit(1);
}
#endif

[[nodiscard]] bool HasVulkanCapableGPU() {
    VulkanLoader loader;
    if (!loader.Load()) {
        std::printf("[INFO] Vulkan loader unavailable.\n");
        return false;
    }

    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Duct Test - Real Model E2E GPU Probe";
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

// ── Error printing helpers ─────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(code), static_cast<int>(message.size()),
                message.data());
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    PrintError(step, result.GetError(), result.GetMessage());
}

[[maybe_unused]] void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    PrintError(step, result.GetError(), result.GetMessage());
}

// ── Temp dir / VFS helpers ─────────────────────────────────────────

auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_gpu_real_model_e2e_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

auto FindProducedAssetInfo(const std::vector<duct::asset_importer::ProducedAssetInfo>& infos,
                           duct::resource::ManifestAssetKind kind, std::uint32_t slot)
    -> const duct::asset_importer::ProducedAssetInfo* {
    const auto it = std::find_if(infos.begin(), infos.end(), [kind, slot](const auto& info) {
        return info.kind == kind && info.slot == slot;
    });
    return it == infos.end() ? nullptr : &*it;
}

template <typename ResourceT>
auto LoadRegisteredAsset(const duct::resource::AssetRegistry& assetRegistry,
                         duct::resource::ResourceRegistry& resourceRegistry,
                         duct::core::AssetId assetId)
    -> duct::Result<duct::resource::ResourceHandle<ResourceT>> {
    auto pathResult = assetRegistry.GetPath(assetId);
    if (pathResult.IsErr()) {
        return duct::Result<duct::resource::ResourceHandle<ResourceT>>::Err(
            pathResult.GetError(), std::string(pathResult.GetMessage()));
    }
    return resourceRegistry.Load<ResourceT>(pathResult.Unwrap());
}

auto ResolveEngineResourceRootForRealModelTest() -> duct::Result<std::filesystem::path> {
    const std::filesystem::path root{DUCT_ENGINE_RESOURCE_DIR};
    if (root.empty()) {
        return duct::Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "DUCT_ENGINE_RESOURCE_DIR is not defined for real-model IBL validation");
    }
    return duct::Result<std::filesystem::path>::Ok(root);
}

// Resolve the fetched DamagedHelmet.glb; empty path if assets were not fetched.
auto FindSampleModel() -> std::filesystem::path {
    const std::filesystem::path baseDir{DUCT_GLTF_SAMPLE_ASSETS_DIR};
    if (baseDir.empty()) {
        return {};
    }
    auto modelPath = baseDir / "Models" / "DamagedHelmet" / "glTF-Binary" / "DamagedHelmet.glb";
    std::error_code ec;
    if (!std::filesystem::exists(modelPath, ec)) {
        return {};
    }
    return modelPath;
}

auto ReadBinaryFileBytes(const std::filesystem::path& path)
    -> duct::Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                         "Failed to open: " + path.string());
    }

    const auto size = file.tellg();
    if (size <= 0) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                         "Empty binary file: " + path.string());
    }

    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                         "Failed to read: " + path.string());
    }
    return duct::Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

auto LoadSceneShader(duct::rhi::RHIDevice& device, const char* filename,
                     duct::rhi::ShaderStage stage, const char* debugName)
    -> duct::Result<duct::rhi::ShaderHandle> {
    const std::filesystem::path shaderDir{DUCT_SHADER_DIR};
    if (shaderDir.empty()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(
            ErrorCode::InvalidPath, "DUCT_SHADER_DIR is not defined for real-model visual render");
    }

    auto spirvResult = ReadBinaryFileBytes(shaderDir / "scene_renderer" / filename);
    if (spirvResult.IsErr()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(spirvResult.GetError(),
                                                          std::string(spirvResult.GetMessage()));
    }

    auto spirv = std::move(spirvResult).Unwrap();
    duct::rhi::ShaderModuleDesc desc;
    desc.stage = stage;
    desc.bytecode = std::span<const std::byte>(spirv);
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

auto ReadEnvString(const char* name) -> std::string {
#if defined(_MSC_VER)
    char* raw = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&raw, &length, name) != 0 || raw == nullptr) {
        return {};
    }
    std::string value{raw};
    std::free(raw);
    return value;
#else
    const char* raw = std::getenv(name);
    return raw == nullptr ? std::string{} : std::string{raw};
#endif
}

auto ReadEnvInt(const char* name, int defaultValue, int minValue, int maxValue) -> int {
    const auto raw = ReadEnvString(name);
    if (raw.empty()) {
        return defaultValue;
    }

    char* end = nullptr;
    const long parsed = std::strtol(raw.c_str(), &end, 10);
    if (end == raw.c_str() || *end != '\0' || parsed < minValue || parsed > maxValue) {
        std::printf("[WARN] Ignoring invalid %s=%s; using %d.\n", name, raw.c_str(), defaultValue);
        return defaultValue;
    }
    return static_cast<int>(parsed);
}

struct SceneSwapchainRenderResources {
    explicit SceneSwapchainRenderResources(duct::rhi::RHIDevice& rhiDevice) : device(&rhiDevice) {}

    ~SceneSwapchainRenderResources() { Destroy(); }

    SceneSwapchainRenderResources(const SceneSwapchainRenderResources&) = delete;
    auto operator=(const SceneSwapchainRenderResources&) -> SceneSwapchainRenderResources& = delete;

    void Destroy() noexcept {
        if (device == nullptr) {
            return;
        }

        environmentCache.reset();
        environmentBindGroup.Reset();
        if (frameBindGroup.IsValid()) {
            device->FreeBindGroup(frameBindGroup);
            frameBindGroup.Reset();
        }
        if (frameUBO.IsValid()) {
            device->DestroyBuffer(frameUBO);
            frameUBO.Reset();
        }
        if (depthTexture.IsValid()) {
            device->DestroyTexture(depthTexture);
            depthTexture.Reset();
        }
        if (skyboxPipeline.IsValid()) {
            device->DestroyGraphicsPipeline(skyboxPipeline);
            skyboxPipeline.Reset();
        }
        if (pipeline.IsValid()) {
            device->DestroyGraphicsPipeline(pipeline);
            pipeline.Reset();
        }
        if (pipelineLayout.IsValid()) {
            device->DestroyPipelineLayout(pipelineLayout);
            pipelineLayout.Reset();
        }
        if (materialBindGroupLayout.IsValid()) {
            device->DestroyBindGroupLayout(materialBindGroupLayout);
            materialBindGroupLayout.Reset();
        }
        if (environmentBindGroupLayout.IsValid()) {
            device->DestroyBindGroupLayout(environmentBindGroupLayout);
            environmentBindGroupLayout.Reset();
        }
        if (frameBindGroupLayout.IsValid()) {
            device->DestroyBindGroupLayout(frameBindGroupLayout);
            frameBindGroupLayout.Reset();
        }
        if (fragShader.IsValid()) {
            device->DestroyShaderModule(fragShader);
            fragShader.Reset();
        }
        if (skyboxFragShader.IsValid()) {
            device->DestroyShaderModule(skyboxFragShader);
            skyboxFragShader.Reset();
        }
        if (vertShader.IsValid()) {
            device->DestroyShaderModule(vertShader);
            vertShader.Reset();
        }
        if (skyboxVertShader.IsValid()) {
            device->DestroyShaderModule(skyboxVertShader);
            skyboxVertShader.Reset();
        }

        device = nullptr;
    }

    duct::rhi::RHIDevice* device = nullptr;
    duct::rhi::ShaderHandle vertShader;
    duct::rhi::ShaderHandle fragShader;
    duct::rhi::ShaderHandle skyboxVertShader;
    duct::rhi::ShaderHandle skyboxFragShader;
    duct::rhi::PipelineHandle skyboxPipeline;
    duct::rhi::BindGroupLayoutHandle frameBindGroupLayout;
    duct::rhi::BindGroupLayoutHandle materialBindGroupLayout;
    duct::rhi::BindGroupLayoutHandle environmentBindGroupLayout;
    duct::rhi::PipelineHandle pipelineLayout;
    duct::rhi::PipelineHandle pipeline;
    duct::rhi::BufferHandle frameUBO;
    duct::rhi::BindGroupHandle frameBindGroup;
    duct::rhi::BindGroupHandle environmentBindGroup;
    bool hasEnvironmentLighting = false;
    float environmentMaxPrefilterLod = 0.0F;
    std::uint32_t environmentPrefilterMipLevels = 0;
    std::unique_ptr<duct::scene_renderer::GpuEnvironmentCache> environmentCache;
    duct::rhi::TextureHandle depthTexture;
    duct::rhi::Format swapchainFormat = duct::rhi::Format::Undefined;
    duct::rhi::Format depthFormat = duct::rhi::Format::Undefined;
    std::uint32_t renderWidth = 0;
    std::uint32_t renderHeight = 0;
};

auto PrefixError(std::string_view step, const duct::Result<void>& result) -> duct::Result<void> {
    return duct::Result<void>::Err(result.GetError(),
                                   std::string(step) + ": " + std::string(result.GetMessage()));
}

template <typename T>
auto PrefixError(std::string_view step, const duct::Result<T>& result) -> duct::Result<void> {
    return duct::Result<void>::Err(result.GetError(),
                                   std::string(step) + ": " + std::string(result.GetMessage()));
}

auto ValidateRealModelEnvironmentData(const duct::scene_renderer::RenderEnvironmentData& data)
    -> duct::Result<void> {
    using duct::scene_renderer::RenderEnvironmentStatus;

    if (data.status == RenderEnvironmentStatus::Valid && data.hasEnvironment) {
        return duct::Result<void>::Ok();
    }

    if (data.status == RenderEnvironmentStatus::NoEnvironment) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation requires an active EnvironmentComponent");
    }
    if (data.status == RenderEnvironmentStatus::MultipleActiveEnvironments) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation found multiple active EnvironmentComponent instances");
    }
    if (data.status == RenderEnvironmentStatus::NullEnvironmentRef) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation found an active null environment reference");
    }
    return duct::Result<void>::Err(ErrorCode::InvalidData,
                                   "Real-model IBL validation environment status is inconsistent");
}

auto ResolveRealModelEnvironmentBinding(
    const duct::scene_renderer::RenderEnvironmentData& environmentData,
    const duct::resource::AssetRegistry& assetRegistry, duct::resource::ResourceRegistry& registry,
    duct::scene_renderer::GpuTextureCache& textureCache, SceneSwapchainRenderResources& resources)
    -> duct::Result<void> {
    auto statusResult = ValidateRealModelEnvironmentData(environmentData);
    if (statusResult.IsErr()) {
        return statusResult;
    }
    if (!resources.environmentCache) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model environment cache was not created");
    }

    auto environmentHandleResult =
        duct::scene_renderer::FindLoadedResourceRef<duct::resource::EnvironmentResource>(
            environmentData.environment, assetRegistry, registry);
    if (environmentHandleResult.IsErr()) {
        return duct::Result<void>::Err(environmentHandleResult.GetError(),
                                       "Real-model environment resource resolve failed: " +
                                           std::string(environmentHandleResult.GetMessage()));
    }
    auto environmentHandle = environmentHandleResult.Unwrap();
    auto environmentResult = registry.Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return duct::Result<void>::Err(environmentResult.GetError(),
                                       "Real-model environment resource lookup failed: " +
                                           std::string(environmentResult.GetMessage()));
    }
    const auto& environment = environmentResult.Unwrap().get();
    if (environment.GetPrefilterMipLevels() <= 1U) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment resource must contain a prefilter mip chain");
    }
    if (environment.GetMaxPrefilterLod() <= 0.0F) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment resource must expose maxPrefilterLod > 0");
    }

    duct::resource::ResourceRef<duct::resource::TextureResource> brdfLutRef;
    brdfLutRef.assetId = duct::scene_renderer::kBrdfLutAssetId;
    auto brdfHandleResult =
        duct::scene_renderer::FindLoadedResourceRef<duct::resource::TextureResource>(
            brdfLutRef, assetRegistry, registry);
    if (brdfHandleResult.IsErr()) {
        return duct::Result<void>::Err(brdfHandleResult.GetError(),
                                       "Real-model BRDF LUT resource resolve failed: " +
                                           std::string(brdfHandleResult.GetMessage()));
    }
    auto brdfHandle = brdfHandleResult.Unwrap();
    auto brdfResult = registry.Get(brdfHandle);
    if (brdfResult.IsErr()) {
        return duct::Result<void>::Err(brdfResult.GetError(),
                                       "Real-model BRDF LUT resource lookup failed: " +
                                           std::string(brdfResult.GetMessage()));
    }

    auto brdfGpuResult = textureCache.GetOrUpload(brdfHandle, brdfResult.Unwrap());
    if (brdfGpuResult.IsErr()) {
        return duct::Result<void>::Err(brdfGpuResult.GetError(),
                                       "Real-model BRDF LUT GPU upload failed: " +
                                           std::string(brdfGpuResult.GetMessage()));
    }

    auto environmentGpuResult = resources.environmentCache->GetOrUpload(
        environmentHandle, environment, brdfGpuResult.Unwrap());
    if (environmentGpuResult.IsErr()) {
        return duct::Result<void>::Err(environmentGpuResult.GetError(),
                                       "Real-model environment GPU upload failed: " +
                                           std::string(environmentGpuResult.GetMessage()));
    }

    const auto& entry = environmentGpuResult.Unwrap().get();
    if (!entry.bindGroup.IsValid()) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model environment bind group is invalid");
    }
    if (entry.maxPrefilterLod <= 0.0F) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model environment bind group is inert");
    }
    if (entry.maxPrefilterLod < environment.GetMaxPrefilterLod()) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment prefilter sampler LOD does not cover the resource mip chain");
    }

    resources.environmentBindGroup = entry.bindGroup;
    resources.hasEnvironmentLighting = true;
    resources.environmentMaxPrefilterLod = entry.maxPrefilterLod;
    resources.environmentPrefilterMipLevels = environment.GetPrefilterMipLevels();
    return duct::Result<void>::Ok();
}

auto CreateRealModelRenderResources(duct::rhi::RHIDevice& device,
                                    duct::gpu::GPUResourceBridge& bridge,
                                    SceneSwapchainRenderResources& resources)
    -> duct::Result<void> {
    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return duct::Result<void>::Err(swapchainResult.GetError(),
                                       std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    resources.renderWidth = swapchain.GetWidth();
    resources.renderHeight = swapchain.GetHeight();
    resources.swapchainFormat = swapchain.GetFormat();

    resources.depthFormat = device.GetPreferredDepthFormat();
    if (resources.depthFormat == duct::rhi::Format::Undefined ||
        !device.IsDepthFormatSupported(resources.depthFormat)) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "No supported depth format for real-model visual render");
    }

    auto vertResult = LoadSceneShader(device, "scene.vert.spv", duct::rhi::ShaderStage::Vertex,
                                      "real_model_scene_vert");
    if (vertResult.IsErr()) {
        return duct::Result<void>::Err(vertResult.GetError(), std::string(vertResult.GetMessage()));
    }
    resources.vertShader = vertResult.Unwrap();

    auto fragResult = LoadSceneShader(device, "scene.frag.spv", duct::rhi::ShaderStage::Fragment,
                                      "real_model_scene_frag");
    if (fragResult.IsErr()) {
        return duct::Result<void>::Err(fragResult.GetError(), std::string(fragResult.GetMessage()));
    }
    resources.fragShader = fragResult.Unwrap();

    auto skyboxVertResult = LoadSceneShader(device, "skybox.vert.spv",
                                            duct::rhi::ShaderStage::Vertex,
                                            "real_model_skybox_vert");
    if (skyboxVertResult.IsErr()) {
        return duct::Result<void>::Err(skyboxVertResult.GetError(),
                                       std::string(skyboxVertResult.GetMessage()));
    }
    resources.skyboxVertShader = skyboxVertResult.Unwrap();

    auto skyboxFragResult = LoadSceneShader(device, "skybox.frag.spv",
                                            duct::rhi::ShaderStage::Fragment,
                                            "real_model_skybox_frag");
    if (skyboxFragResult.IsErr()) {
        return duct::Result<void>::Err(skyboxFragResult.GetError(),
                                       std::string(skyboxFragResult.GetMessage()));
    }
    resources.skyboxFragShader = skyboxFragResult.Unwrap();

    {
        std::array<duct::rhi::BindGroupLayoutEntry, 1> bindings{{
            {0, duct::rhi::BindingType::UniformBuffer,
             duct::rhi::ShaderStageMask::Vertex | duct::rhi::ShaderStageMask::Fragment},
        }};
        duct::rhi::BindGroupLayoutDesc desc;
        desc.bindings = bindings;
        desc.debugName = "real_model_scene_frame_layout";
        auto layoutResult = device.CreateBindGroupLayout(desc);
        if (layoutResult.IsErr()) {
            return duct::Result<void>::Err(layoutResult.GetError(),
                                           std::string(layoutResult.GetMessage()));
        }
        resources.frameBindGroupLayout = layoutResult.Unwrap();
    }

    {
        std::array<duct::rhi::BindGroupLayoutEntry, 5> bindings{{
            {0, duct::rhi::BindingType::UniformBuffer, duct::rhi::ShaderStageMask::Fragment},
            {1, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {2, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {3, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {4, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        }};
        duct::rhi::BindGroupLayoutDesc desc;
        desc.bindings = bindings;
        desc.debugName = "real_model_scene_material_layout";
        auto layoutResult = device.CreateBindGroupLayout(desc);
        if (layoutResult.IsErr()) {
            return duct::Result<void>::Err(layoutResult.GetError(),
                                           std::string(layoutResult.GetMessage()));
        }
        resources.materialBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto layoutResult = duct::scene_renderer::CreateEnvironmentBindGroupLayout(device);
        if (layoutResult.IsErr()) {
            return duct::Result<void>::Err(layoutResult.GetError(),
                                           std::string(layoutResult.GetMessage()));
        }
        resources.environmentBindGroupLayout = layoutResult.Unwrap();
    }

    duct::rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(duct::scene_renderer::SceneFrameUniforms);
    uboDesc.usage = duct::rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "real_model_scene_frame_ubo";
    auto uboResult = device.CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return duct::Result<void>::Err(uboResult.GetError(), std::string(uboResult.GetMessage()));
    }
    resources.frameUBO = uboResult.Unwrap();

    auto frameBindGroupResult = device.AllocateBindGroup(resources.frameBindGroupLayout);
    if (frameBindGroupResult.IsErr()) {
        return duct::Result<void>::Err(frameBindGroupResult.GetError(),
                                       std::string(frameBindGroupResult.GetMessage()));
    }
    resources.frameBindGroup = frameBindGroupResult.Unwrap();

    std::array<duct::rhi::BindGroupWrite, 1> writes{{
        duct::rhi::BindGroupWrite{
            .bindGroup = resources.frameBindGroup,
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .buffer =
                duct::rhi::BufferBinding{
                    .buffer = resources.frameUBO,
                    .offset = 0,
                    .range = sizeof(duct::scene_renderer::SceneFrameUniforms),
                },
        },
    }};
    auto updateResult = device.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return PrefixError("UpdateBindGroup(frame)", updateResult);
    }

    resources.environmentCache = std::make_unique<duct::scene_renderer::GpuEnvironmentCache>(
        device, bridge, resources.environmentBindGroupLayout);

    std::array<duct::rhi::BindGroupLayoutHandle, 3> bindGroupLayouts{
        resources.frameBindGroupLayout, resources.materialBindGroupLayout,
        resources.environmentBindGroupLayout};
    duct::rhi::PushConstantRange pushConstantRange;
    pushConstantRange.stages = duct::rhi::ShaderStageMask::Vertex;
    pushConstantRange.offset = 0;
    pushConstantRange.size = 64;
    std::array<duct::rhi::PushConstantRange, 1> pushConstantRanges{pushConstantRange};

    duct::rhi::PipelineLayoutDesc pipelineLayoutDesc;
    pipelineLayoutDesc.bindGroupLayouts = bindGroupLayouts;
    pipelineLayoutDesc.pushConstantRanges = pushConstantRanges;
    pipelineLayoutDesc.debugName = "real_model_scene_pipeline_layout";
    auto pipelineLayoutResult = device.CreatePipelineLayout(pipelineLayoutDesc);
    if (pipelineLayoutResult.IsErr()) {
        return duct::Result<void>::Err(pipelineLayoutResult.GetError(),
                                       std::string(pipelineLayoutResult.GetMessage()));
    }
    resources.pipelineLayout = pipelineLayoutResult.Unwrap();

    duct::rhi::TextureDesc depthDesc;
    depthDesc.width = resources.renderWidth;
    depthDesc.height = resources.renderHeight;
    depthDesc.format = resources.depthFormat;
    depthDesc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    depthDesc.debugName = "real_model_scene_depth";
    auto depthResult = device.CreateTexture(depthDesc);
    if (depthResult.IsErr()) {
        return duct::Result<void>::Err(depthResult.GetError(),
                                       std::string(depthResult.GetMessage()));
    }
    resources.depthTexture = depthResult.Unwrap();

    std::array<duct::rhi::VertexAttributeDesc, 4> attrs{{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
        {.location = 2, .format = duct::rhi::VertexFormat::Float32x2, .offset = 24},
        {.location = 3, .format = duct::rhi::VertexFormat::Float32x4, .offset = 32},
    }};
    duct::rhi::VertexBufferLayoutDesc vertexLayout{
        .binding = 0,
        .stride = duct::resource::MeshResource::GetVertexStride(),
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs),
    };

    duct::rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = resources.vertShader;
    pipelineDesc.fragmentShader = resources.fragShader;
    pipelineDesc.pipelineLayout = resources.pipelineLayout;
    pipelineDesc.colorAttachmentFormat = resources.swapchainFormat;
    pipelineDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    pipelineDesc.vertexBuffers =
        std::span<const duct::rhi::VertexBufferLayoutDesc>(&vertexLayout, 1);
    pipelineDesc.depthStencil.depthTestEnable = true;
    pipelineDesc.depthStencil.depthWriteEnable = true;
    pipelineDesc.depthStencil.depthCompareOp = duct::rhi::CompareOp::Less;
    pipelineDesc.depthStencil.depthAttachmentFormat = resources.depthFormat;
    pipelineDesc.debugName = "real_model_scene_pipeline";
    auto pipelineResult = device.CreateGraphicsPipeline(pipelineDesc);
    if (pipelineResult.IsErr()) {
        return duct::Result<void>::Err(pipelineResult.GetError(),
                                       std::string(pipelineResult.GetMessage()));
    }
    resources.pipeline = pipelineResult.Unwrap();

    duct::rhi::GraphicsPipelineDesc skyboxDesc;
    skyboxDesc.vertexShader = resources.skyboxVertShader;
    skyboxDesc.fragmentShader = resources.skyboxFragShader;
    skyboxDesc.pipelineLayout = resources.pipelineLayout;
    skyboxDesc.colorAttachmentFormat = resources.swapchainFormat;
    skyboxDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    skyboxDesc.depthStencil.depthAttachmentFormat = resources.depthFormat;
    skyboxDesc.debugName = "real_model_skybox_pipeline";
    auto skyboxPipelineResult = device.CreateGraphicsPipeline(skyboxDesc);
    if (skyboxPipelineResult.IsErr()) {
        return duct::Result<void>::Err(skyboxPipelineResult.GetError(),
                                       std::string(skyboxPipelineResult.GetMessage()));
    }
    resources.skyboxPipeline = skyboxPipelineResult.Unwrap();

    return duct::Result<void>::Ok();
}

auto SyncRealModelSwapchainResources(duct::rhi::RHIDevice& device,
                                     SceneSwapchainRenderResources& resources)
    -> duct::Result<void> {
    auto swapchainResult = device.GetSwapchain();
    if (swapchainResult.IsErr()) {
        return duct::Result<void>::Err(swapchainResult.GetError(),
                                       std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();
    const auto width = swapchain.GetWidth();
    const auto height = swapchain.GetHeight();
    if (width == 0U || height == 0U) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model swapchain extent is zero");
    }
    if (swapchain.GetFormat() != resources.swapchainFormat) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model swapchain format changed; full pipeline recreation is required");
    }
    if (resources.depthTexture.IsValid() && resources.renderWidth == width &&
        resources.renderHeight == height) {
        return duct::Result<void>::Ok();
    }

    if (resources.depthTexture.IsValid()) {
        device.WaitIdle();
        device.DestroyTexture(resources.depthTexture);
        resources.depthTexture.Reset();
    }
    resources.renderWidth = width;
    resources.renderHeight = height;

    duct::rhi::TextureDesc depthDesc;
    depthDesc.width = resources.renderWidth;
    depthDesc.height = resources.renderHeight;
    depthDesc.format = resources.depthFormat;
    depthDesc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    depthDesc.debugName = "real_model_scene_depth";
    auto depthResult = device.CreateTexture(depthDesc);
    if (depthResult.IsErr()) {
        return duct::Result<void>::Err(depthResult.GetError(),
                                       std::string(depthResult.GetMessage()));
    }
    resources.depthTexture = depthResult.Unwrap();
    return duct::Result<void>::Ok();
}

auto PumpRealModelEvents(duct::platform::Platform& platform, duct::rhi::RHIDevice& device,
                         bool& closeRequested) -> duct::Result<void> {
    auto pollResult = platform.PollEvents();
    if (pollResult.IsErr()) {
        return duct::Result<void>::Err(pollResult.GetError(),
                                       "PollEvents: " + std::string(pollResult.GetMessage()));
    }

    for (const auto& event : platform.GetEvents()) {
        if (event.type == duct::platform::EventType::WindowClose) {
            closeRequested = true;
            continue;
        }
        if (event.type == duct::platform::EventType::WindowFramebufferResize) {
            const auto width = event.data.windowFramebufferResize.width;
            const auto height = event.data.windowFramebufferResize.height;
            if (width > 0U && height > 0U) {
                device.OnFramebufferResize(width, height);
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto UpdateRealModelFrameState(
    duct::ecs::World& world, duct::camera::CameraSystem& cameraSystem,
    duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
    duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
    duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
    duct::scene_renderer::SceneRenderer& sceneRenderer,
    const SceneSwapchainRenderResources& resources) -> duct::Result<void> {
    if (resources.renderWidth == 0U || resources.renderHeight == 0U) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model render resources have zero extent");
    }

    const float aspect =
        static_cast<float>(resources.renderWidth) / static_cast<float>(resources.renderHeight);
    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{aspect});
    cameraSystem.OnUpdate();
    renderCameraSystem.OnUpdate();
    renderLightingSystem.OnUpdate();
    renderEnvironmentSystem.OnUpdate();

    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return duct::Result<void>::Err(environmentDataResult.GetError(),
                                       "GetSingleton(RenderEnvironmentData): " +
                                           std::string(environmentDataResult.GetMessage()));
    }
    auto environmentStatusResult =
        ValidateRealModelEnvironmentData(environmentDataResult.Unwrap().get());
    if (environmentStatusResult.IsErr()) {
        return environmentStatusResult;
    }

    auto updateResult = sceneRenderer.OnUpdate();
    if (updateResult.IsErr()) {
        return duct::Result<void>::Err(updateResult.GetError(),
                                       "SceneRenderer::OnUpdate: " +
                                           std::string(updateResult.GetMessage()));
    }
    return duct::Result<void>::Ok();
}

auto RenderRealModelFrame(duct::rhi::RHIDevice& device, duct::ecs::World& world,
                          duct::camera::CameraSystem& cameraSystem,
                          duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
                          duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
                          duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
                          duct::scene_renderer::SceneRenderer& sceneRenderer,
                          SceneSwapchainRenderResources& resources) -> duct::Result<void> {
    auto beginResult = device.BeginFrame();
    if (beginResult.IsErr()) {
        return PrefixError("BeginFrame", beginResult);
    }

    auto abortWith = [&device](std::string_view step, auto& result) -> duct::Result<void> {
        device.AbortFrame();
        return duct::Result<void>::Err(result.GetError(),
                                       std::string(step) + ": " + std::string(result.GetMessage()));
    };

    auto syncResult = SyncRealModelSwapchainResources(device, resources);
    if (syncResult.IsErr()) {
        return abortWith("SyncRealModelSwapchainResources", syncResult);
    }

    auto stateResult =
        UpdateRealModelFrameState(world, cameraSystem, renderCameraSystem, renderLightingSystem,
                                  renderEnvironmentSystem, sceneRenderer, resources);
    if (stateResult.IsErr()) {
        return abortWith("UpdateRealModelFrameState", stateResult);
    }

    auto viewDataResult = world.GetSingleton<duct::scene_renderer::RenderViewData>();
    if (viewDataResult.IsErr()) {
        return abortWith("GetSingleton(RenderViewData)", viewDataResult);
    }
    auto lightingDataResult = world.GetSingleton<duct::scene_renderer::RenderLightingData>();
    if (lightingDataResult.IsErr()) {
        return abortWith("GetSingleton(RenderLightingData)", lightingDataResult);
    }

    if (!resources.hasEnvironmentLighting) {
        device.AbortFrame();
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model frame has no resolved IBL environment binding");
    }

    auto frameUniformsResult = duct::scene_renderer::BuildSceneFrameUniforms(
        viewDataResult.Unwrap().get(), lightingDataResult.Unwrap().get(),
        resources.hasEnvironmentLighting);
    if (frameUniformsResult.IsErr()) {
        return abortWith("BuildSceneFrameUniforms", frameUniformsResult);
    }
    const auto frameUniforms = frameUniformsResult.Unwrap();
    if (frameUniforms.environmentFlags[0] != 1U) {
        device.AbortFrame();
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model frame uniforms did not enable environment lighting");
    }
    auto frameBytes = std::as_bytes(std::span{&frameUniforms, 1});
    auto writeResult = device.WriteBuffer(resources.frameUBO, 0, frameBytes);
    if (writeResult.IsErr()) {
        return abortWith("WriteBuffer(frame UBO)", writeResult);
    }

    auto commandListResult = device.BeginCommandList();
    if (commandListResult.IsErr()) {
        return abortWith("BeginCommandList", commandListResult);
    }
    auto* commandList = commandListResult.Unwrap();

    auto recordBegin = commandList->Begin();
    if (recordBegin.IsErr()) {
        return abortWith("CommandList::Begin", recordBegin);
    }

    duct::rhi::RenderingInfo renderingInfo;
    renderingInfo.colorAttachment.format = resources.swapchainFormat;
    renderingInfo.colorAttachment.clearColor = {0.03F, 0.05F, 0.08F, 1.0F};
    renderingInfo.renderWidth = resources.renderWidth;
    renderingInfo.renderHeight = resources.renderHeight;
    renderingInfo.hasDepth = true;
    renderingInfo.depthAttachment.target.kind = duct::rhi::RenderingAttachmentTargetKind::Texture;
    renderingInfo.depthAttachment.target.texture = resources.depthTexture;
    renderingInfo.depthAttachment.format = resources.depthFormat;
    renderingInfo.depthAttachment.clearDepth = 1.0F;
    renderingInfo.depthAttachment.loadOp = duct::rhi::LoadOp::Clear;
    renderingInfo.depthAttachment.storeOp = duct::rhi::StoreOp::DontCare;
    renderingInfo.depthAttachment.finalState = duct::rhi::ResourceState::DepthWrite;

    auto renderBegin = commandList->BeginRendering(renderingInfo);
    if (renderBegin.IsErr()) {
        return abortWith("BeginRendering", renderBegin);
    }

    auto failInPass = [&device, commandList](std::string_view step,
                                             auto& result) -> duct::Result<void> {
        (void)commandList->EndRendering();
        (void)commandList->End();
        device.AbortFrame();
        return duct::Result<void>::Err(result.GetError(),
                                       std::string(step) + ": " + std::string(result.GetMessage()));
    };

    duct::rhi::Viewport viewport{0.0F,
                                 0.0F,
                                 static_cast<float>(resources.renderWidth),
                                 static_cast<float>(resources.renderHeight),
                                 0.0F,
                                 1.0F};
    auto viewportSet = commandList->SetViewport(viewport);
    if (viewportSet.IsErr()) {
        return failInPass("SetViewport", viewportSet);
    }

    duct::rhi::ScissorRect scissor{0, 0, resources.renderWidth, resources.renderHeight};
    auto scissorSet = commandList->SetScissor(scissor);
    if (scissorSet.IsErr()) {
        return failInPass("SetScissor", scissorSet);
    }

    auto frameBind =
        commandList->SetBindGroup(0, resources.pipelineLayout, resources.frameBindGroup);
    if (frameBind.IsErr()) {
        return failInPass("SetBindGroup(frame)", frameBind);
    }

    if (!resources.environmentBindGroup.IsValid()) {
        auto invalidEnvironment = duct::Result<void>::Err(
            ErrorCode::InvalidData, "Real-model scene environment bind group was not created");
        return failInPass("SetBindGroup(environment)", invalidEnvironment);
    }
    auto environmentBind =
        commandList->SetBindGroup(2, resources.pipelineLayout, resources.environmentBindGroup);
    if (environmentBind.IsErr()) {
        return failInPass("SetBindGroup(environment)", environmentBind);
    }

    if (!resources.skyboxPipeline.IsValid()) {
        auto invalidSkybox = duct::Result<void>::Err(
            ErrorCode::InvalidData, "Real-model skybox pipeline was not created");
        return failInPass("SetPipeline(skybox)", invalidSkybox);
    }
    auto skyboxPipelineSet = commandList->SetPipeline(resources.skyboxPipeline);
    if (skyboxPipelineSet.IsErr()) {
        return failInPass("SetPipeline(skybox)", skyboxPipelineSet);
    }

    auto skyboxDraw = commandList->Draw(3);
    if (skyboxDraw.IsErr()) {
        return failInPass("Draw(skybox)", skyboxDraw);
    }

    auto pipelineSet = commandList->SetPipeline(resources.pipeline);
    if (pipelineSet.IsErr()) {
        return failInPass("SetPipeline(scene)", pipelineSet);
    }

    const auto& drawCommands = sceneRenderer.GetDrawCommands();
    for (const auto& draw : drawCommands) {
        auto vertexBufferSet = commandList->SetVertexBuffer(draw.vertexBuffer);
        if (vertexBufferSet.IsErr()) {
            return failInPass("SetVertexBuffer", vertexBufferSet);
        }

        auto indexBufferSet = commandList->SetIndexBuffer(draw.indexBuffer);
        if (indexBufferSet.IsErr()) {
            return failInPass("SetIndexBuffer", indexBufferSet);
        }

        auto materialBind =
            commandList->SetBindGroup(1, resources.pipelineLayout, draw.materialBindGroup);
        if (materialBind.IsErr()) {
            return failInPass("SetBindGroup(material)", materialBind);
        }

        auto modelBytes = std::as_bytes(std::span{&draw.model, 1});
        auto pushResult = commandList->PushConstants(
            resources.pipelineLayout, duct::rhi::ShaderStageMask::Vertex, 0, modelBytes);
        if (pushResult.IsErr()) {
            return failInPass("PushConstants(model)", pushResult);
        }

        auto drawResult =
            commandList->DrawIndexed(draw.indexCount, 1, draw.firstIndex, draw.vertexOffset);
        if (drawResult.IsErr()) {
            return failInPass("DrawIndexed", drawResult);
        }
    }

    auto renderEnd = commandList->EndRendering();
    if (renderEnd.IsErr()) {
        return abortWith("EndRendering", renderEnd);
    }

    auto recordEnd = commandList->End();
    if (recordEnd.IsErr()) {
        return abortWith("CommandList::End", recordEnd);
    }

    auto submitResult = device.SubmitAndPresent(*commandList);
    if (submitResult.IsErr()) {
        return PrefixError("SubmitAndPresent", submitResult);
    }
    return duct::Result<void>::Ok();
}

auto RenderRealModelFrames(duct::platform::Platform& platform, duct::rhi::RHIDevice& device,
                           duct::ecs::World& world, duct::camera::CameraSystem& cameraSystem,
                           duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
                           duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
                           duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
                           duct::scene_renderer::SceneRenderer& sceneRenderer,
                           SceneSwapchainRenderResources& resources) -> duct::Result<void> {
    const int targetFrames = ReadEnvInt("DUCT_REAL_MODEL_RENDER_FRAMES", 3, 1, 60000);
    const int holdMs = ReadEnvInt("DUCT_REAL_MODEL_HOLD_MS", 0, 0, 600000);

    std::printf("[INFO] Presenting DamagedHelmet for %d frame(s) at %ux%u. "
                "Set DUCT_REAL_MODEL_HOLD_MS to keep the window open.\n",
                targetFrames, resources.renderWidth, resources.renderHeight);

    for (int frameIndex = 0; frameIndex < targetFrames; ++frameIndex) {
        bool closeRequested = false;
        auto eventsResult = PumpRealModelEvents(platform, device, closeRequested);
        if (eventsResult.IsErr()) {
            return eventsResult;
        }
        if (closeRequested) {
            return duct::Result<void>::Err(
                ErrorCode::Unknown, "Window closed before real-model visual frames completed");
        }

        auto frameResult = RenderRealModelFrame(device, world, cameraSystem, renderCameraSystem,
                                                renderLightingSystem, renderEnvironmentSystem,
                                                sceneRenderer, resources);
        if (frameResult.IsErr()) {
            return frameResult;
        }
    }

    if (holdMs <= 0) {
        return duct::Result<void>::Ok();
    }

    std::printf("[INFO] Holding real-model window for %d ms; close the window to end early.\n",
                holdMs);
    const auto start = std::chrono::steady_clock::now();
    while (true) {
        bool closeRequested = false;
        auto eventsResult = PumpRealModelEvents(platform, device, closeRequested);
        if (eventsResult.IsErr()) {
            return eventsResult;
        }
        if (closeRequested) {
            return duct::Result<void>::Ok();
        }

        auto frameResult = RenderRealModelFrame(device, world, cameraSystem, renderCameraSystem,
                                                renderLightingSystem, renderEnvironmentSystem,
                                                sceneRenderer, resources);
        if (frameResult.IsErr()) {
            return frameResult;
        }

        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - start)
                                   .count();
        if (elapsedMs >= holdMs) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return duct::Result<void>::Ok();
}

// ── Test: render a real imported model ─────────────────────────────

void TestRenderImportedModel(duct::platform::Platform& platform, duct::rhi::RHIDevice& device,
                             duct::gpu::GPUResourceBridge& bridge,
                             const std::filesystem::path& modelPath) {
    auto tempDir = CreateTempDir();
    auto sourceBytesResult = ReadBinaryFileBytes(modelPath);
    ASSERT_TRUE(sourceBytesResult.IsOk()) << sourceBytesResult.GetMessage();
    auto sourceBytes = std::move(sourceBytesResult).Unwrap();
    const auto sourceContentHash =
        duct::core::Sha256(std::span<const std::byte>{sourceBytes.data(), sourceBytes.size()});

    const auto sourcePath = tempDir / "DamagedHelmet.glb";
    WriteBinaryFile(sourcePath, sourceBytes);

    std::printf("[TEST] Importing real model: %s\n", sourcePath.string().c_str());

    // 1. Import the glTF in-process through the asset importer core.
    auto importResult = duct::asset_importer::ImportMesh(sourcePath);
    ASSERT_TRUE(importResult.IsOk()) << importResult.GetMessage();
    auto importData = std::move(importResult).Unwrap();

    const auto importedVerts = importData.mesh.GetVertexCount();
    const auto importedIndices = importData.mesh.GetIndexCount();
    std::printf("[INFO] Imported: %u verts, %u indices, %u submesh(es), %u material slot(s)\n",
                importedVerts, importedIndices, importData.subMeshCount,
                importData.materialSlotCount);

    // Real geometry, not a degenerate placeholder.
    EXPECT_GT(importedVerts, 0u);
    EXPECT_GT(importedIndices, 0u);
    EXPECT_EQ(importedIndices % 3u, 0u);
    EXPECT_GE(importData.subMeshCount, 1u);
    EXPECT_GE(importData.mesh.GetSubMeshes().size(), 1u);

    // 2. Build the importer outputs exactly as the CLI does: mesh sidecar, texture/material
    // sidecars, then an asset manifest that runtime resource resolution can mount.
    const auto meshOutputPath = tempDir / "damaged_helmet.ductmesh";

    auto writeResult = duct::resource::WriteMeshToBytes(importData.mesh);
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetMessage();
    WriteBinaryFile(meshOutputPath, std::move(writeResult).Unwrap());

    auto assetDatabaseResult = duct::asset_database::CreateAssetDatabase(tempDir);
    ASSERT_TRUE(assetDatabaseResult.IsOk()) << assetDatabaseResult.GetMessage();
    auto assetDatabase = std::move(assetDatabaseResult).Unwrap();

    auto meshAssetIdResult = assetDatabase.FindOrCreateAsset(
        sourcePath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        meshOutputPath);
    ASSERT_TRUE(meshAssetIdResult.IsOk()) << meshAssetIdResult.GetMessage();
    const auto meshAssetId = meshAssetIdResult.Unwrap();

    auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
        importData, sourcePath, meshOutputPath, sourceContentHash,
        duct::asset_importer::kDefaultImporterProfile, assetDatabase);
    ASSERT_TRUE(sidecarResult.IsOk()) << sidecarResult.GetMessage();
    auto sidecarData = std::move(sidecarResult).Unwrap();

    for (const auto& warning : sidecarData.warnings) {
        std::printf("[INFO] Sidecar warning: %s\n", warning.c_str());
    }
    for (const auto& plan : sidecarData.plans) {
        WriteBinaryFile(plan.finalPath, plan.bytes);
    }

    auto meshArtifactResult = assetDatabase.RecordArtifact(
        meshAssetId, sourceContentHash, std::string(duct::asset_importer::kDefaultImporterProfile),
        std::string(duct::asset_importer::kImporterPlatform), "ductmesh.v1", meshOutputPath);
    ASSERT_TRUE(meshArtifactResult.IsOk()) << meshArtifactResult.GetMessage();
    const auto meshArtifactId = std::move(meshArtifactResult).Unwrap();

    const auto manifestPath = duct::asset_importer::MakeManifestOutputPath(meshOutputPath);
    auto manifestResult = duct::asset_importer::BuildImportManifest(
        meshAssetId, meshArtifactId, sidecarData.assetInfos, meshOutputPath, manifestPath);
    ASSERT_TRUE(manifestResult.IsOk()) << manifestResult.GetMessage();
    auto manifest = std::move(manifestResult).Unwrap();

    const auto* materialInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::ManifestAssetKind::Material, 0);
    const auto* albedoInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::ManifestAssetKind::AlbedoTexture, 0);
    const auto* normalInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::ManifestAssetKind::NormalTexture, 0);
    const auto* mrInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::ManifestAssetKind::MetallicRoughnessTexture, 0);
    const auto* emissiveInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::ManifestAssetKind::EmissiveTexture, 0);

    ASSERT_NE(materialInfo, nullptr);
    ASSERT_NE(albedoInfo, nullptr);
    ASSERT_NE(normalInfo, nullptr);
    ASSERT_NE(mrInfo, nullptr);
    ASSERT_NE(emissiveInfo, nullptr);

    const auto textureInfoCount = static_cast<std::size_t>(std::count_if(
        sidecarData.assetInfos.begin(), sidecarData.assetInfos.end(), [](const auto& info) {
            return info.kind == duct::resource::ManifestAssetKind::AlbedoTexture ||
                   info.kind == duct::resource::ManifestAssetKind::NormalTexture ||
                   info.kind == duct::resource::ManifestAssetKind::MetallicRoughnessTexture ||
                   info.kind == duct::resource::ManifestAssetKind::EmissiveTexture;
        }));
    EXPECT_EQ(textureInfoCount, 4u);
    EXPECT_EQ(manifest.dependencies.size(), 4u);

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/sample";
    mount.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mount);
    ASSERT_TRUE(mountResult.IsOk()) << mountResult.GetMessage();

    duct::resource::AssetRegistry assetRegistry;
    auto engineResourceRootResult = ResolveEngineResourceRootForRealModelTest();
    ASSERT_TRUE(engineResourceRootResult.IsOk()) << engineResourceRootResult.GetMessage();
    auto engineMountResult = duct::app::MountEngineResourcesAndRegisterBuiltinAssets(
        assetRegistry, vfs, engineResourceRootResult.Unwrap());
    ASSERT_TRUE(engineMountResult.IsOk()) << engineMountResult.GetMessage();

    duct::resource::ResourceRegistry registry(vfs);
    duct::resource::ManifestMountDesc manifestMount;
    manifestMount.virtualRoot = "/sample";
    auto manifestMountResult =
        duct::resource::MountAssetManifest(manifest, assetRegistry, manifestMount);
    ASSERT_TRUE(manifestMountResult.IsOk()) << manifestMountResult.GetMessage();
    auto mountedManifest = std::move(manifestMountResult).Unwrap();
    EXPECT_TRUE(mountedManifest.rootMeshAssetId == meshAssetId);
    EXPECT_EQ(mountedManifest.assets.size(), manifest.assets.size());

    auto loadResult =
        LoadRegisteredAsset<duct::resource::MeshResource>(assetRegistry, registry, meshAssetId);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetMessage();
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& loadedMesh = std::move(getResult).Unwrap().get();

    auto environmentLoad = LoadRegisteredAsset<duct::resource::EnvironmentResource>(
        assetRegistry, registry, duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(environmentLoad.IsOk()) << environmentLoad.GetMessage();
    auto environmentGet =
        registry.Get<duct::resource::EnvironmentResource>(environmentLoad.Unwrap());
    ASSERT_TRUE(environmentGet.IsOk()) << environmentGet.GetMessage();
    const auto& environmentResource = environmentGet.Unwrap().get();
    EXPECT_GT(environmentResource.GetPrefilterMipLevels(), 1U);
    EXPECT_GT(environmentResource.GetMaxPrefilterLod(), 0.0F);

    auto brdfLutLoad = LoadRegisteredAsset<duct::resource::TextureResource>(
        assetRegistry, registry, duct::scene_renderer::kBrdfLutAssetId);
    ASSERT_TRUE(brdfLutLoad.IsOk()) << brdfLutLoad.GetMessage();
    auto brdfLutGet = registry.Get<duct::resource::TextureResource>(brdfLutLoad.Unwrap());
    ASSERT_TRUE(brdfLutGet.IsOk()) << brdfLutGet.GetMessage();
    const auto& brdfLut = brdfLutGet.Unwrap().get();
    EXPECT_EQ(brdfLut.GetWidth(), 256U);
    EXPECT_EQ(brdfLut.GetHeight(), 256U);
    EXPECT_EQ(brdfLut.GetFormat(), duct::resource::TextureFormat::R16G16_SFloat);

    auto verifyTexture = [&](const duct::asset_importer::ProducedAssetInfo* info,
                             duct::resource::TextureFormat expectedFormat,
                             std::string_view filenameSuffix) -> bool {
        if (info == nullptr) {
            ADD_FAILURE() << "missing texture info";
            return false;
        }
        const auto filenameText = info->outputPath.filename().generic_string();
        if (filenameText.find(filenameSuffix) == std::string::npos) {
            ADD_FAILURE() << "texture output path missing suffix: " << filenameText;
            return false;
        }
        auto textureLoad = LoadRegisteredAsset<duct::resource::TextureResource>(
            assetRegistry, registry, info->assetId);
        if (textureLoad.IsErr()) {
            ADD_FAILURE() << textureLoad.GetMessage();
            return false;
        }
        auto textureGet =
            registry.Get<duct::resource::TextureResource>(std::move(textureLoad).Unwrap());
        if (textureGet.IsErr()) {
            ADD_FAILURE() << textureGet.GetMessage();
            return false;
        }
        const auto& texture = textureGet.Unwrap().get();
        EXPECT_EQ(texture.GetFormat(), expectedFormat);
        EXPECT_GT(texture.GetWidth(), 0u);
        EXPECT_GT(texture.GetHeight(), 0u);
        EXPECT_GT(texture.GetByteSize(), 0u);
        return true;
    };

    ASSERT_TRUE(verifyTexture(albedoInfo, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                              "_albedo.ducttexture"));
    ASSERT_TRUE(verifyTexture(emissiveInfo, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                              "_emissive.ducttexture"));
    ASSERT_TRUE(verifyTexture(normalInfo, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                              "_normal.ducttexture"));
    ASSERT_TRUE(verifyTexture(mrInfo, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                              "_metallic_roughness.ducttexture"));

    auto materialLoad = LoadRegisteredAsset<duct::resource::MaterialResource>(
        assetRegistry, registry, materialInfo->assetId);
    ASSERT_TRUE(materialLoad.IsOk()) << materialLoad.GetMessage();
    auto materialGet =
        registry.Get<duct::resource::MaterialResource>(std::move(materialLoad).Unwrap());
    ASSERT_TRUE(materialGet.IsOk()) << materialGet.GetMessage();
    const auto& loadedMaterial = materialGet.Unwrap().get();
    EXPECT_TRUE(loadedMaterial.GetAlbedoMap().assetId == albedoInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetNormalMap().assetId == normalInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetMetallicRoughnessMap().assetId == mrInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetEmissiveMap().assetId == emissiveInfo->assetId);

    // Round-trip preserves geometry exactly.
    EXPECT_EQ(loadedMesh.GetVertexCount(), importedVerts);
    EXPECT_EQ(loadedMesh.GetIndexCount(), importedIndices);
    EXPECT_EQ(loadedMesh.GetSubMeshes().size(), importData.mesh.GetSubMeshes().size());

    const auto& bounds = loadedMesh.GetBoundingBox();
    const auto boundsCenter = duct::math::Center(bounds);
    const auto boundsRadius = (std::max)(duct::math::Length(duct::math::Extents(bounds)), 0.5F);
    const auto cameraDistance = boundsRadius * 3.25F;
    std::printf("[INFO] Mesh bounds: min(%.3f, %.3f, %.3f) max(%.3f, %.3f, %.3f), "
                "center(%.3f, %.3f, %.3f), radius %.3f, cameraZ %.3f\n",
                static_cast<double>(bounds.min.x), static_cast<double>(bounds.min.y),
                static_cast<double>(bounds.min.z), static_cast<double>(bounds.max.x),
                static_cast<double>(bounds.max.y), static_cast<double>(bounds.max.z),
                static_cast<double>(boundsCenter.x), static_cast<double>(boundsCenter.y),
                static_cast<double>(boundsCenter.z), static_cast<double>(boundsRadius),
                static_cast<double>(cameraDistance));

    duct::ecs::World world;

    auto renderableEntity = world.CreateEntity();
    {
        duct::scene::Transform transform;
        transform.position = -boundsCenter;
        EXPECT_TRUE(world.AddComponent<duct::scene::Transform>(renderableEntity, transform).IsOk());
        duct::scene::TransformDirty dirty{true};
        EXPECT_TRUE(
            world.AddComponent<duct::scene::TransformDirty>(renderableEntity, dirty).IsOk());
        duct::scene::LocalToWorld ltw;
        EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(renderableEntity, ltw).IsOk());

        duct::scene::MeshRenderer meshRenderer;
        meshRenderer.meshRef.assetId = meshAssetId;
        meshRenderer.materialRef.assetId = materialInfo->assetId;
        meshRenderer.visible = true;
        EXPECT_TRUE(
            world.AddComponent<duct::scene::MeshRenderer>(renderableEntity, meshRenderer).IsOk());
    }
    duct::tests::scene::QueueTransformDirty(world, renderableEntity);

    auto cameraEntity = world.CreateEntity();
    {
        duct::scene::Transform camTransform;
        camTransform.position = {0.0f, 0.0f, cameraDistance};
        EXPECT_TRUE(world.AddComponent<duct::scene::Transform>(cameraEntity, camTransform).IsOk());
        duct::scene::TransformDirty camDirty{true};
        EXPECT_TRUE(world.AddComponent<duct::scene::TransformDirty>(cameraEntity, camDirty).IsOk());
        duct::scene::LocalToWorld camLtw;
        EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(cameraEntity, camLtw).IsOk());

        duct::camera::CameraComponent cameraComp;
        cameraComp.active = true;
        cameraComp.farPlane = (std::max)(100.0F, cameraDistance + boundsRadius * 8.0F);
        EXPECT_TRUE(
            world.AddComponent<duct::camera::CameraComponent>(cameraEntity, cameraComp).IsOk());
    }
    duct::tests::scene::QueueTransformDirty(world, cameraEntity);

    auto lightEntity = world.CreateEntity();
    {
        duct::scene::DirectionalLight light;
        light.directionTowardLight = {0.35F, 0.8F, 0.45F};
        light.intensity = 4.0F;
        light.ambientStrength = 0.12F;
        EXPECT_TRUE(world.AddComponent<duct::scene::DirectionalLight>(lightEntity, light).IsOk());
    }

    auto environmentEntity = world.CreateEntity();
    {
        duct::scene::EnvironmentComponent environment;
        environment.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
        environment.isActive = true;
        EXPECT_TRUE(
            world.AddComponent<duct::scene::EnvironmentComponent>(environmentEntity, environment)
                .IsOk());
    }

    // Resolve transforms and camera view.
    duct::scene::ComputeWorldTransforms cwt(world);
    cwt.OnUpdate();
    world.SetSingleton<duct::scene::SceneViewport>(duct::scene::SceneViewport{16.0f / 9.0f});
    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();
    duct::scene_renderer::RenderLightingSystem renderLightingSys(world);
    renderLightingSys.OnUpdate();
    duct::scene_renderer::RenderEnvironmentSystem renderEnvironmentSys(world);
    renderEnvironmentSys.OnUpdate();
    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    ASSERT_TRUE(environmentDataResult.IsOk()) << environmentDataResult.GetMessage();
    const auto& environmentData = environmentDataResult.Unwrap().get();
    auto environmentStatusResult = ValidateRealModelEnvironmentData(environmentData);
    ASSERT_TRUE(environmentStatusResult.IsOk()) << environmentStatusResult.GetMessage();

    // 4. Build GPU caches and the SceneRenderer; upload happens lazily on update.
    duct::scene_renderer::GpuMeshCache meshCache(device, bridge);
    duct::scene_renderer::GpuTextureCache textureCache(device, bridge);

    SceneSwapchainRenderResources renderResources(device);
    auto renderResourcesResult = CreateRealModelRenderResources(device, bridge, renderResources);
    ASSERT_TRUE(renderResourcesResult.IsOk()) << renderResourcesResult.GetMessage();
    EXPECT_TRUE(renderResources.skyboxPipeline.IsValid());

    duct::scene_renderer::GpuMaterialCache materialCache(device, bridge,
                                                         renderResources.materialBindGroupLayout);
    auto environmentBindingResult = ResolveRealModelEnvironmentBinding(
        environmentData, assetRegistry, registry, textureCache, renderResources);
    ASSERT_TRUE(environmentBindingResult.IsOk()) << environmentBindingResult.GetMessage();
    EXPECT_TRUE(renderResources.environmentBindGroup.IsValid());
    EXPECT_TRUE(renderResources.hasEnvironmentLighting);
    EXPECT_GT(renderResources.environmentMaxPrefilterLod, 0.0F);
    EXPECT_GT(renderResources.environmentPrefilterMipLevels, 1U);

    duct::scene_renderer::SceneRenderer sceneRenderer(world, registry, assetRegistry, meshCache,
                                                      textureCache, materialCache);

    auto updateResult = sceneRenderer.OnUpdate();
    EXPECT_TRUE(updateResult.IsOk());

    // 5. Verify draw commands: one per submesh of a real model, all valid.
    const auto& drawCommands = sceneRenderer.GetDrawCommands();
    EXPECT_FALSE(drawCommands.empty());
    EXPECT_EQ(drawCommands.size(), loadedMesh.GetSubMeshes().size());
    EXPECT_EQ(materialCache.GetResidentCount(), 1u);
    EXPECT_GT(materialCache.GetResidentBytes(), 0u);
    EXPECT_EQ(textureCache.GetResidentCount(), 5u);
    EXPECT_GT(textureCache.GetResidentBytes(), 0u);

    std::uint32_t drawnIndices = 0;
    for (const auto& cmd : drawCommands) {
        EXPECT_TRUE(cmd.vertexBuffer.IsValid());
        EXPECT_TRUE(cmd.indexBuffer.IsValid());
        EXPECT_TRUE(cmd.materialBindGroup.IsValid());
        EXPECT_GT(cmd.indexCount, 0u);
        EXPECT_EQ(cmd.indexCount % 3u, 0u);
        EXPECT_FLOAT_EQ(cmd.metallicFactor, loadedMaterial.GetMetallicFactor());
        EXPECT_FLOAT_EQ(cmd.roughnessFactor, loadedMaterial.GetRoughnessFactor());
        EXPECT_FLOAT_EQ(cmd.normalScale, loadedMaterial.GetNormalScale());
        drawnIndices += cmd.indexCount;
    }
    // All loaded indices are accounted for across the generated commands.
    EXPECT_EQ(drawnIndices, importedIndices);

    // 6. Metrics agree with the draw output and report no hard errors.
    const auto& metrics = sceneRenderer.GetFrameMetrics();
    EXPECT_TRUE(metrics.hasActiveCamera);
    EXPECT_EQ(metrics.generatedDrawCommandCount, drawCommands.size());
    EXPECT_EQ(metrics.visibleEntityCount, 1u);
    EXPECT_EQ(metrics.culledEntityCount, 0u);
    EXPECT_EQ(metrics.fallbackMaterialUseCount, 0u);
    EXPECT_EQ(metrics.missingMaterialFallbackCount, 0u);
    EXPECT_EQ(metrics.fallbackTextureUseCount, 0u);
    EXPECT_EQ(metrics.hardResourceErrorCount, 0u);
    EXPECT_EQ(metrics.hardGpuErrorCount, 0u);
    EXPECT_GE(metrics.materialEntryCount, 1u);
    EXPECT_GT(metrics.materialResidentBytes, 0u);

    auto presentResult =
        RenderRealModelFrames(platform, device, world, camSys, renderCamSys, renderLightingSys,
                              renderEnvironmentSys, sceneRenderer, renderResources);
    ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetMessage();

    device.WaitIdle();
    materialCache.DestroyAll();
    textureCache.DestroyAll();
    meshCache.DestroyAll();
    renderResources.Destroy();
    RemoveTempDir(tempDir);

    std::printf("[PASS] Rendered and presented imported model (%zu draw command(s), %u indices)\n",
                drawCommands.size(), drawnIndices);
}

} // namespace

auto RunRealModelE2EIntegration() -> int {
#ifdef DUCT_PLATFORM_WINDOWS
    SetUnhandledExceptionFilter(VulkanCrashHandler);
#endif

    std::printf("[INFO] test_gpu_real_model_e2e starting.\n");

    auto modelPath = FindSampleModel();
    if (modelPath.empty()) {
        std::printf("[SKIP] glTF sample model not found. Configure with "
                    "-DDUCT_FETCH_TEST_ASSETS=ON and build duct_fetch_gltf_samples.\n");
        return 0;
    }

    if (!HasVulkanCapableGPU()) {
        std::printf("[SKIP] No Vulkan-capable GPU found. Integration test skipped.\n");
        return 0;
    }

    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return 1;
    }
    duct::log::SetLevel(duct::log::Level::Info);

    duct::platform::PlatformInitDesc platformDesc;
    platformDesc.appName = "Duct Test - Real Model E2E";
    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        PrintResultError("Platform::Create", platformResult);
        std::printf("[SKIP] Platform::Create failed (no display).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto platform = std::move(platformResult).Unwrap();

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = "Real Model E2E Test";
    windowDesc.width = 800;
    windowDesc.height = 600;
    windowDesc.resizable = true;
    auto windowResult = platform.CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        PrintResultError("Platform::CreateWindow", windowResult);
        std::printf("[SKIP] CreateWindow failed.\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto window = std::move(windowResult).Unwrap();

    duct::rhi::RHIConfig rhiConfig;
    rhiConfig.enableValidation = true;
    rhiConfig.maxFramesInFlight = 2;
    auto deviceResult = duct::rhi::CreateRHIDevice(rhiConfig, window);
    if (deviceResult.IsErr()) {
        PrintResultError("CreateRHIDevice", deviceResult);
        std::printf("[SKIP] CreateRHIDevice failed (no Vulkan runtime/GPU/driver).\n");
        (void)duct::log::Shutdown();
        return 0;
    }
    auto device = std::move(deviceResult).Unwrap();

    if (device->GetBackend() != duct::rhi::Backend::Vulkan) {
        std::printf("[FAIL] RHI device backend is not Vulkan.\n");
        (void)duct::log::Shutdown();
        return 1;
    }

    auto bridgeResult = duct::gpu::GPUResourceBridge::Create(*device);
    if (bridgeResult.IsErr()) {
        PrintResultError("GPUResourceBridge::Create", bridgeResult);
        std::printf("[FAIL] Failed to create GPUResourceBridge.\n");
        device->WaitIdle();
        (void)duct::log::Shutdown();
        return 1;
    }
    auto bridge = std::move(bridgeResult).Unwrap();

    TestRenderImportedModel(platform, *device, *bridge, modelPath);

    device->WaitIdle();
    bridge.reset();
    device.reset();

    (void)duct::log::Shutdown();

    std::printf("[OK] Real model E2E test passed.\n");
    return 0;
}

TEST(RealModelE2EIntegration, ImportsAndRendersRealGltfModel) {
    EXPECT_EQ(RunRealModelE2EIntegration(), 0);
}
