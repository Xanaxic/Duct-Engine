#pragma once

#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_serializer.h"
// Integration test: Real-content rendering E2E — import a downloaded glTF model
// through the asset importer, round-trip it as .ductmesh via ResourceRegistry,
// upload to a real GPU, feed into SceneRenderer, verify render items,
// and present the imported model to the swapchain.
//
// This is the first test that runs real 3D content (not hand-built triangles)
// through importer -> resource -> GPU upload -> SceneRenderer -> present. It
// validates geometry and presentation only; full material/texture e2e assertions
// are a later phase.
//
// Requires a supported GPU backend, a display, AND the optional glTF sample assets
// (configure with -DDUCT_FETCH_TEST_ASSETS=ON and build duct_fetch_gltf_samples).
// Skips gracefully if any are missing.
//
// Returns a structured GPU test outcome so GTest XML distinguishes environment skips from passes.

#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/workbench/viewport/editor_viewport_picker.h"
#include "engine/application/engine_resources.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/math/intersections.h"
#include "engine/core/memory/checked_math.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/render_camera_system.h"
#include "engine/rendering/scene_renderer/render_environment.h"
#include "engine/rendering/scene_renderer/render_environment_system.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/rendering/scene_renderer/render_metrics.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/rendering/shader_system/shader_library.h"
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
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "gltf_sample_manifest_data.h"
#include "tests/benchmark/rendering/gpu_benchmark_content.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/rendering/scene_extract_test_support.h"
#include "tests/shared/scene/transform_dirty_test_helpers.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_importer/mesh_import.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#ifndef DUCT_GLTF_SAMPLE_ASSETS_DIR
#define DUCT_GLTF_SAMPLE_ASSETS_DIR ""
#endif

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR ""
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR ""
#endif

namespace duct::tests::rendering::real_model_fixture {

using duct::ErrorCode;
using duct::resource::MeshResource;

inline constexpr double kMinimumHelmetCenterDelta = 6.0;

inline constexpr std::uint32_t kRealModelCaptureWidth = 160;
inline constexpr std::uint32_t kRealModelCaptureHeight = 160;

inline constexpr duct::rhi::Format kRealModelCaptureFormat = duct::rhi::Format::R8G8B8A8_UNorm;
inline constexpr std::size_t kRealModelCaptureBytesPerPixel = 4;
inline constexpr std::size_t kRealModelCaptureByteCount =
    static_cast<std::size_t>(kRealModelCaptureWidth) *
    static_cast<std::size_t>(kRealModelCaptureHeight) * kRealModelCaptureBytesPerPixel;

inline constexpr int kMinimumSkyboxBorderRange = 12;

struct RealModelRenderTarget {
    duct::rhi::RenderingAttachmentTarget colorTarget{};
    duct::rhi::TextureHandle depthTexture{};
    duct::rhi::Format colorFormat = duct::rhi::Format::Undefined;
    duct::rhi::PipelineHandle scenePipeline{};
    duct::rhi::PipelineHandle skyboxPipeline{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    duct::rhi::ResourceState colorFinalState = duct::rhi::ResourceState::Present;
};

struct RealModelCaptureImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels;
    std::string cameraRecord;
};

struct Rgba8Pixel {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};

struct AverageRgb {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

struct RealModelMaterialUniforms {
    duct::math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    duct::math::float4 emissiveAndNormalScale{0.0f, 0.0f, 0.0f, 1.0f};
    duct::math::float4 metallicRoughnessPadding{0.0f, 0.5f, 0.0f, 0.0f};
    duct::math::float4 alphaParams{0.5F, 0, 0, 0};
    std::array<duct::math::float4, 10> uvRows{};
};

static_assert(sizeof(RealModelMaterialUniforms) == 224);
static_assert(alignof(RealModelMaterialUniforms) == 16);

struct RealModelMaterialOverride {
    RealModelMaterialOverride() = default;
    explicit RealModelMaterialOverride(duct::rhi::Device& rhiDevice) : device(&rhiDevice) {}
    ~RealModelMaterialOverride() { Destroy(); }

    RealModelMaterialOverride(const RealModelMaterialOverride&) = delete;
    auto operator=(const RealModelMaterialOverride&) -> RealModelMaterialOverride& = delete;

    RealModelMaterialOverride(RealModelMaterialOverride&& other) noexcept { MoveFrom(other); }

    auto operator=(RealModelMaterialOverride&& other) noexcept -> RealModelMaterialOverride& {
        if (this != &other) {
            Destroy();
            MoveFrom(other);
        }
        return *this;
    }

    void Destroy() noexcept {
        if (device == nullptr) {
            return;
        }
        if (bindGroup.IsValid()) {
            device->FreeBindGroup(bindGroup);
            bindGroup.Reset();
        }
        if (materialUBO.IsValid()) {
            device->DestroyBuffer(materialUBO);
            materialUBO.Reset();
        }
        device = nullptr;
    }

    [[nodiscard]] auto IsValid() const noexcept -> bool { return bindGroup.IsValid(); }

    duct::rhi::Device* device = nullptr;
    duct::rhi::BufferHandle materialUBO{};
    duct::rhi::BindGroupHandle bindGroup{};

  private:
    void MoveFrom(RealModelMaterialOverride& other) noexcept {
        device = other.device;
        materialUBO = other.materialUBO;
        bindGroup = other.bindGroup;
        other.device = nullptr;
        other.materialUBO.Reset();
        other.bindGroup.Reset();
    }
};

struct ScenePresentationRenderResources {
    explicit ScenePresentationRenderResources(duct::rhi::Device& rhiDevice) : device(&rhiDevice) {}

    ~ScenePresentationRenderResources() { Destroy(); }

    ScenePresentationRenderResources(const ScenePresentationRenderResources&) = delete;
    auto operator=(const ScenePresentationRenderResources&)
        -> ScenePresentationRenderResources& = delete;

    void Destroy() noexcept;

    duct::rhi::Device* device = nullptr;
    duct::rhi::ShaderHandle vertShader;
    duct::rhi::ShaderHandle fragShader;
    duct::rhi::ShaderHandle skyboxVertShader;
    duct::rhi::ShaderHandle skyboxFragShader;
    duct::rhi::PipelineHandle skyboxPipeline;
    duct::rhi::PipelineHandle captureSkyboxPipeline;
    duct::rhi::BindGroupLayoutHandle frameBindGroupLayout;
    duct::rhi::BindGroupLayoutHandle materialBindGroupLayout;
    duct::rhi::BindGroupLayoutHandle environmentBindGroupLayout;
    duct::rhi::PipelineHandle pipelineLayout;
    duct::rhi::PipelineHandle pipeline;
    duct::rhi::PipelineHandle capturePipeline;
    duct::rhi::BufferHandle frameUBO;
    duct::rhi::BufferHandle irradianceUBO;
    duct::rhi::SamplerHandle frameSampler;
    duct::rhi::BindGroupHandle frameBindGroup;
    duct::rhi::BindGroupHandle environmentBindGroup;
    bool hasEnvironmentLighting = false;
    float environmentMaxPrefilterLod = 0.0F;
    std::uint32_t environmentPrefilterMipLevels = 0;
    duct::rhi::TextureHandle depthTexture;
    duct::rhi::TextureHandle captureColorTexture;
    duct::rhi::TextureHandle captureDepthTexture;
    duct::rhi::BufferHandle captureReadbackBuffer;
    duct::rhi::Format presentationFormat = duct::rhi::Format::Undefined;
    duct::rhi::Format depthFormat = duct::rhi::Format::Undefined;
    std::uint32_t renderWidth = 0;
    std::uint32_t renderHeight = 0;
};

// float4x4 has alignas(16); containing struct padding is benign by design.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct RealModelDrawPayload {
    duct::rhi::BufferHandle vertexBuffer{};
    duct::rhi::BufferHandle indexBuffer{};
    duct::rhi::BindGroupHandle materialBindGroup{};
    duct::math::float4x4 model = duct::math::float4x4::Identity();
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t vertexOffset = 0;
    std::uint32_t materialSlot = 0;
    float metallicFactor = 0.0F;
    float roughnessFactor = 0.5F;
    float normalScale = 1.0F;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
inline constexpr int kComparisonFovYDegrees = 60;

struct RealModelCamera {
    duct::math::float3 forward{};
    float fovY = static_cast<float>(kComparisonFovYDegrees) * duct::math::kPi / 180.0F;
    duct::math::float3 target{};
    std::optional<float> distance;
};

struct LocalLightCalibration {
    const char* label;
    float candela;
    float pointOffset;
};

struct CalibrationSurface {
    duct::math::float3 position;
    duct::math::float3 inwardNormal;
};

struct RealModelImageSettings {
    duct::render::Extent2D extent{kRealModelCaptureWidth, kRealModelCaptureHeight};
    std::optional<RealModelCamera> camera;
    bool shadows = false;
    float shadowDepthBias = duct::scene::DirectionalLight{}.shadowDepthBias;
    float shadowNormalOffset = duct::scene::DirectionalLight{}.shadowNormalOffset;
    bool editorClipPlanes = false;
    bool bakeReflections = false;
    bool bakeIrradiance = false;
    std::optional<LocalLightCalibration> calibration;
    duct::render::IndirectLightingView indirectLightingView =
        duct::render::IndirectLightingView::Normal;
};
#endif

// ── Error printing helpers ─────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message);

[[maybe_unused]] void PrintResultError(std::string_view step, const duct::Result<void>& result);

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes);

auto FindProducedAssetInfo(const std::vector<duct::asset_importer::ProducedAssetInfo>& infos,
                           const duct::resource::AssetKindId& kind, std::uint32_t slot)
    -> const duct::asset_importer::ProducedAssetInfo*;

auto ResolveEngineResourceRootForRealModelTest() -> duct::Result<std::filesystem::path>;

void PrintUploadSubmissionDiagnostics(const duct::gpu_runtime::Runtime& gpuRuntime);

auto ReadBinaryFileBytes(const std::filesystem::path& path) -> duct::Result<std::vector<std::byte>>;

[[nodiscard, maybe_unused]] auto CreateRealModelMaterialOverride(
    duct::rhi::Device& device, duct::gpu_runtime::Runtime& gpuRuntime,
    duct::rhi::BindGroupLayoutHandle materialBindGroupLayout,
    const duct::resource::MaterialResource& material,
    const duct::render_residency::TextureRecord& albedoTexture,
    const duct::render_residency::TextureRecord& normalTexture,
    const duct::render_residency::TextureRecord& metallicRoughnessTexture,
    const duct::render_residency::TextureRecord& emissiveTexture,
    const duct::render_residency::TextureRecord& occlusionTexture,
    const std::array<duct::rhi::SamplerHandle, 5>& samplers, float roughnessFactor,
    const char* debugName) -> duct::Result<RealModelMaterialOverride>;

auto ValidateRealModelEnvironmentData(const duct::scene_renderer::RenderEnvironmentData& data)
    -> duct::Result<void>;

[[maybe_unused]] auto ResolveRealModelEnvironmentBinding(
    const duct::scene_renderer::RenderEnvironmentData& environmentData,
    const duct::resource::AssetRegistry& assetRegistry, duct::resource::Registry& registry,
    duct::render_residency::Manager& residency, ScenePresentationRenderResources& resources)
    -> duct::Result<void>;

[[maybe_unused]] auto
CreateRealModelRenderResources(duct::rhi::Device& device,
                               duct::rhi::PresentationTargetHandle primaryTarget,
                               ScenePresentationRenderResources& resources) -> duct::Result<void>;

auto PrepareRealModelFrameBindings(rhi::Device& device, render_residency::Manager& residency,
                                   ScenePresentationRenderResources& resources) -> Result<void>;

auto SyncRealModelPresentationResources(duct::rhi::Device& device,
                                        const duct::rhi::PresentationTargetInfo& targetInfo,
                                        ScenePresentationRenderResources& resources)
    -> duct::Result<void>;

auto CreateRealModelCaptureResources(duct::rhi::Device& device,
                                     ScenePresentationRenderResources& resources)
    -> duct::Result<void>;

[[nodiscard]] auto MakeRealModelCaptureTarget(const ScenePresentationRenderResources& resources)
    -> RealModelRenderTarget;

[[nodiscard]] auto
MakeRealModelPresentationTarget(const ScenePresentationRenderResources& resources,
                                const duct::rhi::AcquiredPresentationTarget& acquired)
    -> RealModelRenderTarget;

auto ReadEnvString(const char* name) -> std::string;

auto ReadEnvInt(const char* name, int defaultValue, int minValue, int maxValue) -> int;

auto PrefixError(std::string_view step, duct::Result<void>&& result) -> duct::Result<void>;

[[maybe_unused]] auto
BuildRealModelDrawPayloads(const duct::scene_renderer::SceneRenderer& sceneRenderer,
                           duct::resource::Registry& registry,
                           duct::render_residency::Manager& residency,
                           duct::resource::Handle<duct::resource::MaterialResource> materialHandle,
                           const duct::resource::MaterialResource& material,
                           const duct::render_residency::TextureRecord& albedoTexture,
                           const duct::render_residency::TextureRecord& normalTexture,
                           const duct::render_residency::TextureRecord& metallicRoughnessTexture,
                           const duct::render_residency::TextureRecord& emissiveTexture,
                           const duct::render_residency::TextureRecord& occlusionTexture)
    -> duct::Result<std::vector<RealModelDrawPayload>>;

[[nodiscard]] auto ReadRgba8Pixel(const RealModelCaptureImage& image, std::uint32_t x,
                                  std::uint32_t y) noexcept -> Rgba8Pixel;

[[nodiscard]] auto PixelDistance(Rgba8Pixel lhs, Rgba8Pixel rhs) noexcept -> int;

[[nodiscard]] auto PixelLuma(Rgba8Pixel pixel) noexcept -> double;

[[nodiscard]] auto AverageRegion(const RealModelCaptureImage& image, std::uint32_t x,
                                 std::uint32_t y, std::uint32_t width,
                                 std::uint32_t height) noexcept -> AverageRgb;

[[nodiscard]] auto AverageDistance(AverageRgb lhs, AverageRgb rhs) noexcept -> double;

[[nodiscard, maybe_unused]] auto ValidateRealModelEnvironmentGolden(
    const RealModelCaptureImage& environmentImage, const RealModelCaptureImage& directOnlyImage,
    const RealModelCaptureImage& lowRoughnessImage, const RealModelCaptureImage& highRoughnessImage)
    -> duct::Result<void>;

[[maybe_unused]] auto ReadForwardViewportCapture(duct::rhi::Device& device,
                                                 const duct::render_runtime::Instance& runtime,
                                                 const duct::render::OutputId& outputId,
                                                 duct::render::Extent2D expectedExtent)
    -> duct::Result<RealModelCaptureImage>;

[[maybe_unused]] auto RenderRealModelCaptureFrame(
    duct::rhi::Device& device, duct::rhi::PresentationTargetHandle primaryTarget,
    duct::ecs::World& world, duct::camera::CameraSystem& cameraSystem,
    duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
    duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
    duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
    duct::scene_renderer::SceneRenderer& sceneRenderer,
    std::span<const RealModelDrawPayload> drawPayloads, ScenePresentationRenderResources& resources,
    bool enableMaterialEnvironmentLighting,
    duct::rhi::BindGroupHandle materialBindGroupOverride = {})
    -> duct::Result<RealModelCaptureImage>;

[[maybe_unused]] auto
RenderRealModelFrames(duct::platform::Platform& platform, duct::rhi::Device& device,
                      duct::rhi::PresentationTargetHandle primaryTarget, duct::ecs::World& world,
                      duct::camera::CameraSystem& cameraSystem,
                      duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
                      duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
                      duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
                      duct::scene_renderer::SceneRenderer& sceneRenderer,
                      std::span<const RealModelDrawPayload> drawPayloads,
                      ScenePresentationRenderResources& resources) -> duct::Result<void>;

[[maybe_unused]] auto RenderForwardRealModelGoldenFrames(
    duct::platform::Platform& platform, duct::platform::Window& window, duct::rhi::Device& device,
    duct::rhi::PresentationTargetHandle primaryTarget, duct::gpu_runtime::Runtime& gpuRuntime,
    duct::io::VFS& vfs, duct::resource::AssetRegistry& assetRegistry,
    duct::resource::Registry& registry, duct::ecs::World& world,
    duct::scene::ComputeWorldTransforms& computeWorldTransforms,
    duct::camera::CameraSystem& cameraSystem, std::uint32_t expectedVisibleEntities,
    float auxiliaryViewDistance, RealModelCaptureImage& capturedImage,
    duct::render::Extent2D extent = {kRealModelCaptureWidth, kRealModelCaptureHeight},
    duct::render::IndirectLightingView indirectLightingView =
        duct::render::IndirectLightingView::Normal,
    bool bakeLighting = false, bool allowNoEnvironment = false) -> duct::Result<void>;

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
// GTest fatal assertions stay in a void recording body; both callers receive the owned image.
// A failure retains its original assertion and prevents either comparison or PNG publication.
auto RenderImportedModelImage(duct::platform::Platform& platform, duct::platform::Window& window,
                              duct::rhi::Device& device,
                              duct::rhi::PresentationTargetHandle primaryTarget,
                              duct::gpu_runtime::Runtime& gpuRuntime,
                              const duct::tests::rendering::GltfSample& sample,
                              duct::tests::rendering::GpuFailureEvidence* failureEvidence,
                              const RealModelImageSettings& settings)
    -> duct::Result<RealModelCaptureImage>;
#endif

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    PrintError(step, result.GetError().Code(), result.GetError().Message());
}

template <typename ResourceT>
auto LoadRegisteredAsset(const duct::resource::AssetRegistry& assetRegistry,
                         duct::resource::Registry& resourceRegistry, duct::core::AssetId assetId)
    -> duct::Result<duct::resource::Handle<ResourceT>> {
    return assetRegistry.GetPath(assetId).AndThen(
        [&](auto path) { return resourceRegistry.Load<ResourceT>(path); });
}

template <typename T>
auto PrefixError(std::string_view step, duct::Result<T>&& result) -> duct::Result<void> {
    return duct::PropagateError(std::move(result).TakeError(), std::string(step));
}

template <typename Render>
auto RunRealModelGpuTest(const duct::tests::rendering::GltfSample& sample, Render render)
    -> duct::tests::rendering::GpuTestOutcome {
    duct::tests::rendering::InstallGpuTestCrashHandler();

    std::printf("[INFO] test_gpu_real_model_e2e starting.\n");
    std::optional<duct::tests::rendering::GpuFailureEvidence> failureEvidence;
#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("forward-real-model-capture-v1");
    if (evidenceResult.IsErr()) {
        return duct::tests::rendering::GpuTestOutcome::Failed(
            std::string("GPU failure evidence setup failed: ") +
            std::string(evidenceResult.GetError().Message()));
    }
    failureEvidence.emplace(std::move(evidenceResult).Unwrap());
#endif

    if (std::any_of(sample.files.begin(), sample.files.end(), [](const auto& file) {
            return !std::filesystem::is_regular_file(
                std::filesystem::path(DUCT_GLTF_SAMPLE_ASSETS_DIR) / file);
        })) {
        std::printf("[SKIP] glTF sample model not found. Configure with "
                    "-DDUCT_FETCH_TEST_ASSETS=ON and build duct_fetch_gltf_samples.\n");
        return duct::tests::rendering::GpuTestOutcome::Skipped("glTF sample model is unavailable");
    }

    auto logInitResult = duct::log::Init();
    if (logInitResult.IsErr()) {
        PrintResultError("log::Init", logInitResult);
        return duct::tests::rendering::GpuTestOutcome::Failed("log::Init failed");
    }
    duct::log::SetLevel(duct::log::Level::Info);

    duct::tests::rendering::GpuWindowTestContextDesc gpuDesc;
#if defined(DUCT_D3D12_REAL_MODEL_E2E)
    gpuDesc.appName = "Duct Test - D3D12 Real Model E2E";
    gpuDesc.probeAppName = "Duct Test - D3D12 Real Model E2E GPU Probe";
    gpuDesc.windowTitle = "D3D12 Real Model E2E Test";
    gpuDesc.preferredBackend = duct::rhi::Backend::D3D12;
    gpuDesc.surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly;
    gpuDesc.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
#else
    gpuDesc.appName = "Duct Test - Real Model E2E";
    gpuDesc.probeAppName = "Duct Test - Real Model E2E GPU Probe";
    gpuDesc.windowTitle = "Real Model E2E Test";
    gpuDesc.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
#endif
#if defined(DUCT_REAL_MODEL_COMPARISON)
#if defined(NDEBUG)
    // Release comparison measures runtime cost; the required-validation GPU gates stay
    // separate.
    gpuDesc.validationPolicy = duct::rhi::ValidationPolicy::Disabled;
    std::printf("[MEASUREMENT] configuration=Release validation=disabled\n");
#else
    gpuDesc.validationPolicy = duct::rhi::ValidationPolicy::Required;
    std::printf("[MEASUREMENT] configuration=Debug validation=required\n");
#endif
#endif
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    gpuDesc.indexedTable = duct::rhi::IndexedTableReservation{};
    auto gpuSetup = duct::tests::rendering::CreateGpuWindowTestContext(gpuDesc);
    if (gpuSetup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        PrintError(gpuSetup.step, gpuSetup.error, gpuSetup.message);
        std::printf("[SKIP] GPU window setup skipped.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Skipped(std::string(gpuSetup.step) + ": " +
                                                               gpuSetup.message);
    }
    if (gpuSetup.status == duct::tests::rendering::GpuWindowSetupStatus::Fail) {
        PrintError(gpuSetup.step, gpuSetup.error, gpuSetup.message);
        std::printf("[FAIL] GPU window setup failed.\n");
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(std::string(gpuSetup.step) + ": " +
                                                              gpuSetup.message);
    }

    auto& platform = *gpuSetup.context.platform;
    auto& window = *gpuSetup.context.window;
    auto& device = *gpuSetup.context.device;
    auto& gpuRuntime = *gpuSetup.context.gpuRuntime;
#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
    if (!gpuSetup.context.adapter.has_value()) {
        gpuSetup.context.gpuRuntime.reset();
        gpuSetup.context.device.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "GPU setup did not preserve selected adapter evidence");
    }
    auto adapterEvidence = failureEvidence->WriteAdapterMetadata(*gpuSetup.context.adapter);
    if (adapterEvidence.IsErr()) {
        gpuSetup.context.gpuRuntime.reset();
        gpuSetup.context.device.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            std::string("GPU adapter evidence failed: ") +
            std::string(adapterEvidence.GetError().Message()));
    }
#endif
    if (gpuDesc.validationPolicy == duct::rhi::ValidationPolicy::Required)
        validationDiagnostics.Arm(device, device.GetBackend());

    render(platform, window, device, gpuSetup.context.primaryPresentationTarget, gpuRuntime, sample,
           failureEvidence.has_value() ? &*failureEvidence : nullptr);
    if (::testing::Test::HasFailure()) {
        std::printf("[FAIL] Real model E2E helper reported a test failure.\n");
        device.WaitIdle();
        gpuSetup.context.gpuRuntime.reset();
        gpuSetup.context.device.reset();
        (void)duct::log::Shutdown();
        return duct::tests::rendering::GpuTestOutcome::Failed(
            "Real model E2E helper reported a test failure");
    }

    device.WaitIdle();
    gpuSetup.context.gpuRuntime.reset();
    gpuSetup.context.device.reset();

    (void)duct::log::Shutdown();

    std::printf("[OK] Real model E2E test passed.\n");
    return duct::tests::rendering::GpuTestOutcome::Passed();
}

} // namespace duct::tests::rendering::real_model_fixture
