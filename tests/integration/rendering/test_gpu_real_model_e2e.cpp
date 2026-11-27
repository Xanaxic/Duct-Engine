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
#include "engine/core/io/atomic_file.h"

#include "engine/application/engine_resources.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/asset_id.h"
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

#include <gtest/gtest.h>

#include <algorithm>

#include <array>

#include <chrono>

#include <cstddef>

#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <filesystem>

#include <fstream>

#include <limits>

#include <memory>

#include <optional>

#include <string>

#include <sstream>
#include <string_view>

#include <span>

#include <thread>

#include <utility>

#include <variant>

#include <vector>

#include <SDL3/SDL.h>

#include "gltf_sample_manifest_data.h"
#include "tests/benchmark/rendering/gpu_benchmark_content.h"

#ifndef DUCT_GLTF_SAMPLE_ASSETS_DIR
#define DUCT_GLTF_SAMPLE_ASSETS_DIR ""
#endif

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR ""
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR ""
#endif

#if defined(DUCT_REAL_MODEL_COMPARISON)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#endif

namespace {

using duct::ErrorCode;
using duct::resource::MeshResource;

// ── Error printing helpers ─────────────────────────────────────────

void PrintError(std::string_view step, ErrorCode code, std::string_view message) {
    std::printf("[FAIL] %.*s: ErrorCode=%u message=%.*s\n", static_cast<int>(step.size()),
                step.data(), static_cast<unsigned>(code), static_cast<int>(message.size()),
                message.data());
}

template <typename T> void PrintResultError(std::string_view step, const duct::Result<T>& result) {
    PrintError(step, result.GetError().Code(), result.GetError().Message());
}

[[maybe_unused]] void PrintResultError(std::string_view step, const duct::Result<void>& result) {
    PrintError(step, result.GetError().Code(), result.GetError().Message());
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

auto FindProducedAssetInfo(const std::vector<duct::asset_importer::ProducedAssetInfo>& infos,
                           const duct::resource::AssetKindId& kind, std::uint32_t slot)
    -> const duct::asset_importer::ProducedAssetInfo* {
    const auto it = std::find_if(infos.begin(), infos.end(), [kind, slot](const auto& info) {
        return info.kind == kind && info.slot == slot;
    });
    return it == infos.end() ? nullptr : &*it;
}

template <typename ResourceT>
auto LoadRegisteredAsset(const duct::resource::AssetRegistry& assetRegistry,
                         duct::resource::Registry& resourceRegistry, duct::core::AssetId assetId)
    -> duct::Result<duct::resource::Handle<ResourceT>> {
    return assetRegistry.GetPath(assetId).AndThen(
        [&](auto path) { return resourceRegistry.Load<ResourceT>(path); });
}

auto ResolveEngineResourceRootForRealModelTest() -> duct::Result<std::filesystem::path> {
    const std::filesystem::path root{DUCT_ENGINE_RESOURCE_DIR};
    if (root.empty()) {
        return duct::Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "DUCT_ENGINE_RESOURCE_DIR is not defined for real-model IBL validation",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<std::filesystem::path>::Ok(root);
}

auto ReadBinaryFileBytes(const std::filesystem::path& path)
    -> duct::Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                         "Failed to open: " + path.string(),
                                                         duct::ErrorSubsystem::Rendering);
    }

    const auto size = file.tellg();
    if (size <= 0) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                         "Empty binary file: " + path.string(),
                                                         duct::ErrorSubsystem::Rendering);
    }

    file.seekg(0, std::ios::beg);
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        return duct::Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                         "Failed to read: " + path.string(),
                                                         duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

auto LoadSceneShader(duct::rhi::Device& device, const char* relativePath,
                     duct::rhi::ShaderStage stage, const char* debugName)
    -> duct::Result<duct::rhi::ShaderHandle> {
    const std::filesystem::path shaderDir{DUCT_SHADER_DIR};
    if (shaderDir.empty()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(
            ErrorCode::InvalidPath, "DUCT_SHADER_DIR is not defined for real-model visual render",
            duct::ErrorSubsystem::Rendering);
    }

    auto spirvResult = ReadBinaryFileBytes(shaderDir / "compiled" / relativePath);
    if (spirvResult.IsErr()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(std::move(spirvResult).TakeError());
    }

    auto spirv = std::move(spirvResult).Unwrap();
    duct::rhi::ShaderModuleDesc desc;
    desc.format = duct::rhi::ShaderBytecodeFormat::Spirv;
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

constexpr duct::render::OwnerThreadToken kForwardGoldenRenderOwner{1};

struct ForwardGoldenRuntimeFrame {
    duct::render::FrameLifecycle* lifecycle = nullptr;
    duct::render::FrameToken token;
    duct::render::FrameSerial serial;
    duct::render::FrameSnapshot snapshot;
    duct::render::FrameContext frameContext;
};

constexpr std::uint32_t kRealModelCaptureWidth = 160;
constexpr std::uint32_t kRealModelCaptureHeight = 160;

[[nodiscard]] auto MakeForwardGoldenOutputSet(
    duct::render::Extent2D extent = {kRealModelCaptureWidth, kRealModelCaptureHeight})
    -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::OutputDesc{
        .outputId = duct::render::OutputId{"forward_golden.viewport"},
        .surfaceId = duct::render::SurfaceId{"forward_golden.surface"},
        .kind = duct::render::OutputKind::ViewportTexture,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = duct::render::Extent2D{.width = extent.width, .height = extent.height},
        .extentPolicy = duct::render::ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    auto second = outputSet.outputs.front();
    second.outputId = {"forward_golden.side"};
    second.extent.width = extent.width / 2;
    outputSet.outputs.push_back(std::move(second));
    return outputSet;
}

[[nodiscard]] auto BeginForwardGoldenRuntimeFrame(
    duct::render::FrameLifecycle& lifecycle,
    duct::render::Extent2D extent = {kRealModelCaptureWidth, kRealModelCaptureHeight},
    std::span<const duct::render_runtime::CubeCaptureView> captureViews = {})
    -> duct::Result<ForwardGoldenRuntimeFrame> {
    auto outputSet = MakeForwardGoldenOutputSet(extent);
    for (const auto& view : captureViews)
        outputSet.outputs.push_back(view.output);
    auto tokenResult = lifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kForwardGoldenRenderOwner,
        .outputSet = outputSet,
    });
    if (tokenResult.IsErr()) {
        return duct::Result<ForwardGoldenRuntimeFrame>::Err(std::move(tokenResult).TakeError());
    }
    auto token = std::move(tokenResult).Unwrap();
    auto serialResult = token.GetFrameSerial();
    if (serialResult.IsErr()) {
        return duct::Result<ForwardGoldenRuntimeFrame>::Err(std::move(serialResult).TakeError());
    }
    return duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene, serialResult.Unwrap(),
                                             outputSet, 0.0, 0.0)
        .Map([&](auto snapshot) {
            return ForwardGoldenRuntimeFrame{
                .lifecycle = &lifecycle,
                .token = std::move(token),
                .serial = serialResult.Unwrap(),
                .snapshot = std::move(snapshot),
                .frameContext = duct::render::FrameContext{},
            };
        });
}

[[nodiscard]] auto BeginForwardGoldenFrameGraph(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto acquire = frame.lifecycle->AcquireOutputs(frame.token);
    if (acquire.IsErr()) {
        return duct::Result<void>::Err(std::move(acquire).TakeError());
    }
    auto graphBegin = frame.lifecycle->BeginGraphBuild(frame.token);
    if (graphBegin.IsErr()) {
        return duct::Result<void>::Err(std::move(graphBegin).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto PrepareForwardGoldenRuntimeFrame(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto prepare = frame.lifecycle->PrepareSubmission(frame.token);
    if (prepare.IsErr()) {
        return duct::Result<void>::Err(std::move(prepare).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto ConfirmForwardGoldenRuntimeFrame(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto confirm = frame.lifecycle->ConfirmGpuSubmission(frame.serial);
    if (confirm.IsErr()) {
        return duct::Result<void>::Err(std::move(confirm).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto PresentAndRetireForwardGoldenFrame(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto present = frame.lifecycle->Present();
    if (present.IsErr()) {
        return duct::Result<void>::Err(std::move(present).TakeError());
    }
    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    if (retire.IsErr()) {
        return duct::Result<void>::Err(std::move(retire).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MarkForwardGoldenFrameGpuRetired(ForwardGoldenRuntimeFrame& frame)
    -> duct::Result<void> {
    auto retired = frame.lifecycle->MarkGpuFenceRetired(frame.serial);
    if (retired.IsErr()) {
        return duct::Result<void>::Err(std::move(retired).TakeError());
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto CountForwardVisibleRenderableEntities(duct::ecs::World& world) -> std::uint32_t {
    std::uint32_t visibleCount = 0;
    world.ForEachEntityWith<duct::scene::MeshRenderer>(
        [&](duct::ecs::EntityHandle, const duct::scene::MeshRenderer& meshRenderer) {
            if (meshRenderer.visible) {
                ++visibleCount;
            }
        });
    return visibleCount;
}

auto FindForwardPass(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::PassRecord* {
    for (const auto& pass : plan.passes) {
        if (pass.name == name) {
            return &pass;
        }
    }
    return nullptr;
}

[[nodiscard]] auto
AppendForwardGoldenPresentationPass(duct::frame_graph::Graph& graph,
                                    const duct::rhi::PresentationBatchActive& active)
    -> duct::Result<void> {
    if (active.acquired.size() != 1U) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidState,
            "forward golden presentation pass requires exactly one acquired target",
            duct::ErrorSubsystem::Rendering);
    }
    const auto acquired = active.acquired.front();
    auto presentationResource = graph.GetBuilder().ImportPresentationTarget(
        "forward_golden.primary_presentation_target", acquired.target, acquired.info, active.frame);
    if (presentationResource.IsErr()) {
        return duct::Result<void>::Err(std::move(presentationResource).TakeError());
    }
    const auto backbuffer = presentationResource.Unwrap();

    auto presentationPass = graph.GetBuilder().BeginPass(
        "forward_golden.presentation", duct::frame_graph::PassType::Graphics,
        [backbuffer, acquiredInfo = acquired.info](
            duct::frame_graph::ExecuteContext& context) -> duct::Result<void> {
            auto target = context.ResolvePresentationTarget(
                backbuffer, duct::frame_graph::FrameAccessIntent::Write);
            if (target.IsErr()) {
                return duct::PropagateError(std::move(target).TakeError(),
                                            "ResolvePresentationTarget");
            }

            duct::rhi::RenderingInfo renderingInfo{};
            renderingInfo.colorAttachment.target.kind =
                duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = target.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = duct::rhi::RenderingTransitionPolicy::External;

            auto begin = context.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return begin;
            }
            return context.commandList.EndRendering();
        });
    if (presentationPass.IsErr()) {
        return duct::Result<void>::Err(std::move(presentationPass).TakeError());
    }
    return graph.GetBuilder().SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear,
                                                 duct::rhi::StoreOp::Store);
}

[[nodiscard]] auto ValidateForwardGoldenCompilePlan(const duct::frame_graph::CompilePlan& plan)
    -> duct::Result<void> {
    for (const std::string_view outputId : {"forward_golden.viewport", "forward_golden.side"}) {
        const auto* sceneColor = FindForwardPass(plan, "scene_color/" + std::string(outputId));
        if (sceneColor == nullptr) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "forward golden compile plan missing scene_color pass",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto* tonemap = FindForwardPass(plan, "tonemap/" + std::string(outputId));
        if (tonemap == nullptr) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "forward golden compile plan missing tonemap pass",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (FindForwardPass(plan, "forward_golden.presentation") == nullptr) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "forward golden compile plan missing primary-target presentation pass",
                duct::ErrorSubsystem::Rendering);
        }
        const auto sceneColorAttachments = duct::frame_graph::GetColorAttachments(*sceneColor);
        const auto sceneDepthAttachments = duct::frame_graph::GetDepthAttachments(*sceneColor);
        if (sceneColorAttachments.empty() || sceneDepthAttachments.empty()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "forward golden scene_color pass must declare color and depth attachments",
                duct::ErrorSubsystem::Rendering);
        }
        const auto sceneColorResource = sceneColorAttachments[0].resource;
        bool tonemapReadsSceneColor = false;
        for (const auto& read : duct::frame_graph::GetReads(*tonemap)) {
            tonemapReadsSceneColor =
                tonemapReadsSceneColor || (read.resource == sceneColorResource &&
                                           read.state == duct::rhi::ResourceState::ShaderRead);
        }
        if (!tonemapReadsSceneColor) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "forward golden tonemap pass must read SceneColor as ShaderRead",
                duct::ErrorSubsystem::Rendering);
        }
    }
    return duct::Result<void>::Ok();
}

constexpr duct::rhi::Format kRealModelCaptureFormat = duct::rhi::Format::R8G8B8A8_UNorm;
constexpr std::size_t kRealModelCaptureBytesPerPixel = 4;
constexpr std::size_t kRealModelCaptureByteCount =
    static_cast<std::size_t>(kRealModelCaptureWidth) *
    static_cast<std::size_t>(kRealModelCaptureHeight) * kRealModelCaptureBytesPerPixel;

constexpr int kMinimumSkyboxBorderRange = 12;
constexpr double kMinimumHelmetCenterDelta = 6.0;
constexpr double kMinimumMaterialEnvironmentAverageDelta = 0.5;
constexpr int kMinimumMaterialEnvironmentMaxDelta = 3;
constexpr double kMinimumRoughnessAverageDelta = 0.35;
constexpr int kMinimumRoughnessMaxDelta = 2;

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

    void Destroy() noexcept {
        if (device == nullptr) {
            return;
        }

        environmentBindGroup.Reset();
        if (frameBindGroup.IsValid()) {
            device->FreeBindGroup(frameBindGroup);
            frameBindGroup.Reset();
        }
        if (frameUBO.IsValid()) {
            device->DestroyBuffer(frameUBO);
            frameUBO.Reset();
        }
        if (captureReadbackBuffer.IsValid()) {
            device->DestroyBuffer(captureReadbackBuffer);
            captureReadbackBuffer.Reset();
        }
        if (captureDepthTexture.IsValid()) {
            device->DestroyTexture(captureDepthTexture);
            captureDepthTexture.Reset();
        }
        if (captureColorTexture.IsValid()) {
            device->DestroyTexture(captureColorTexture);
            captureColorTexture.Reset();
        }
        if (depthTexture.IsValid()) {
            device->DestroyTexture(depthTexture);
            depthTexture.Reset();
        }
        if (captureSkyboxPipeline.IsValid()) {
            device->DestroyGraphicsPipeline(captureSkyboxPipeline);
            captureSkyboxPipeline.Reset();
        }
        if (skyboxPipeline.IsValid()) {
            device->DestroyGraphicsPipeline(skyboxPipeline);
            skyboxPipeline.Reset();
        }
        if (capturePipeline.IsValid()) {
            device->DestroyGraphicsPipeline(capturePipeline);
            capturePipeline.Reset();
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

auto PrefixError(std::string_view step, duct::Result<void>&& result) -> duct::Result<void> {
    return duct::PropagateError(std::move(result).TakeError(), std::string(step));
}

template <typename T>
auto PrefixError(std::string_view step, duct::Result<T>&& result) -> duct::Result<void> {
    return duct::PropagateError(std::move(result).TakeError(), std::string(step));
}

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
    -> duct::Result<std::vector<RealModelDrawPayload>> {
    const auto& renderItems = sceneRenderer.GetRenderItemBatch().GetItems();
    std::vector<RealModelDrawPayload> drawPayloads;
    drawPayloads.reserve(renderItems.size());

    for (const auto& item : renderItems) {
        if (item.kind != duct::scene_renderer::RenderItemKind::StaticMesh) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                ErrorCode::InvalidData, "Real-model render item is not a static mesh",
                duct::ErrorSubsystem::Rendering);
        }
        if (item.resolvedMesh.IsNull() || item.resolvedMaterial.IsNull()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                ErrorCode::InvalidData, "Real-model render item has unresolved resources",
                duct::ErrorSubsystem::Rendering);
        }
        if (item.resolvedMaterial != materialHandle) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                ErrorCode::InvalidData, "Real-model render item resolved an unexpected material",
                duct::ErrorSubsystem::Rendering);
        }

        auto meshResult = registry.Get<duct::resource::MeshResource>(item.resolvedMesh);
        if (meshResult.IsErr()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                std::move(meshResult).TakeError());
        }
        auto meshUploadResult = residency.GetOrUploadMesh(item.resolvedMesh, meshResult.Unwrap());
        if (meshUploadResult.IsErr()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                std::move(meshUploadResult).TakeError());
        }

        auto materialUploadResult = residency.GetOrUploadMaterial(
            materialHandle, material, albedoTexture, normalTexture, metallicRoughnessTexture,
            emissiveTexture, occlusionTexture);
        if (materialUploadResult.IsErr()) {
            return duct::Result<std::vector<RealModelDrawPayload>>::Err(
                std::move(materialUploadResult).TakeError());
        }

        const auto& meshBuffers = meshUploadResult.Unwrap().get();
        const auto& materialEntry = materialUploadResult.Unwrap().get();
        drawPayloads.push_back(RealModelDrawPayload{
            .vertexBuffer = meshBuffers.vertexBuffer,
            .indexBuffer = meshBuffers.indexBuffer,
            .materialBindGroup = materialEntry.bindGroup,
            .model = item.worldFromLocal,
            .firstIndex = item.firstIndex,
            .indexCount = item.indexCount,
            .vertexOffset = 0,
            .materialSlot = item.materialSlot,
            .metallicFactor = materialEntry.metallicFactor,
            .roughnessFactor = materialEntry.roughnessFactor,
            .normalScale = materialEntry.normalScale,
        });
    }

    return duct::Result<std::vector<RealModelDrawPayload>>::Ok(std::move(drawPayloads));
}

[[nodiscard]] auto AbsDiffInt(int lhs, int rhs) noexcept -> int {
    return lhs > rhs ? lhs - rhs : rhs - lhs;
}

[[nodiscard]] auto AbsDiffDouble(double lhs, double rhs) noexcept -> double {
    return lhs > rhs ? lhs - rhs : rhs - lhs;
}

[[nodiscard]] auto ReadRgba8Pixel(const RealModelCaptureImage& image, std::uint32_t x,
                                  std::uint32_t y) noexcept -> Rgba8Pixel {
    const std::size_t offset =
        (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) *
        kRealModelCaptureBytesPerPixel;
    return Rgba8Pixel{
        std::to_integer<std::uint8_t>(image.pixels[offset + 0]),
        std::to_integer<std::uint8_t>(image.pixels[offset + 1]),
        std::to_integer<std::uint8_t>(image.pixels[offset + 2]),
        std::to_integer<std::uint8_t>(image.pixels[offset + 3]),
    };
}

[[nodiscard]] auto PixelDistance(Rgba8Pixel lhs, Rgba8Pixel rhs) noexcept -> int {
    return AbsDiffInt(static_cast<int>(lhs.r), static_cast<int>(rhs.r)) +
           AbsDiffInt(static_cast<int>(lhs.g), static_cast<int>(rhs.g)) +
           AbsDiffInt(static_cast<int>(lhs.b), static_cast<int>(rhs.b));
}

[[nodiscard]] auto PixelLuma(Rgba8Pixel pixel) noexcept -> double {
    return static_cast<double>(pixel.r) * 0.2126 + static_cast<double>(pixel.g) * 0.7152 +
           static_cast<double>(pixel.b) * 0.0722;
}

[[nodiscard]] auto AverageRegion(const RealModelCaptureImage& image, std::uint32_t x,
                                 std::uint32_t y, std::uint32_t width,
                                 std::uint32_t height) noexcept -> AverageRgb {
    const std::uint32_t right = (std::min)(image.width, x + width);
    const std::uint32_t bottom = (std::min)(image.height, y + height);

    AverageRgb average{};
    std::uint64_t count = 0;
    for (std::uint32_t py = y; py < bottom; ++py) {
        for (std::uint32_t px = x; px < right; ++px) {
            const auto pixel = ReadRgba8Pixel(image, px, py);
            average.r += static_cast<double>(pixel.r);
            average.g += static_cast<double>(pixel.g);
            average.b += static_cast<double>(pixel.b);
            ++count;
        }
    }

    if (count == 0U) {
        return average;
    }
    const double invCount = 1.0 / static_cast<double>(count);
    average.r *= invCount;
    average.g *= invCount;
    average.b *= invCount;
    return average;
}

[[nodiscard]] auto AverageDistance(AverageRgb lhs, AverageRgb rhs) noexcept -> double {
    return AbsDiffDouble(lhs.r, rhs.r) + AbsDiffDouble(lhs.g, rhs.g) + AbsDiffDouble(lhs.b, rhs.b);
}

[[nodiscard]] auto AverageImageDifference(const RealModelCaptureImage& lhs,
                                          const RealModelCaptureImage& rhs, std::uint32_t x,
                                          std::uint32_t y, std::uint32_t width,
                                          std::uint32_t height) noexcept -> double {
    const std::uint32_t right = (std::min)(lhs.width, x + width);
    const std::uint32_t bottom = (std::min)(lhs.height, y + height);

    double total = 0.0;
    std::uint64_t count = 0;
    for (std::uint32_t py = y; py < bottom; ++py) {
        for (std::uint32_t px = x; px < right; ++px) {
            total += static_cast<double>(
                PixelDistance(ReadRgba8Pixel(lhs, px, py), ReadRgba8Pixel(rhs, px, py)));
            ++count;
        }
    }
    return count == 0U ? 0.0 : total / static_cast<double>(count);
}

[[nodiscard]] auto MaxImageDifference(const RealModelCaptureImage& lhs,
                                      const RealModelCaptureImage& rhs, std::uint32_t x,
                                      std::uint32_t y, std::uint32_t width,
                                      std::uint32_t height) noexcept -> int {
    const std::uint32_t right = (std::min)(lhs.width, x + width);
    const std::uint32_t bottom = (std::min)(lhs.height, y + height);

    int maxDistance = 0;
    for (std::uint32_t py = y; py < bottom; ++py) {
        for (std::uint32_t px = x; px < right; ++px) {
            maxDistance = (std::max)(maxDistance, PixelDistance(ReadRgba8Pixel(lhs, px, py),
                                                                ReadRgba8Pixel(rhs, px, py)));
        }
    }
    return maxDistance;
}

[[nodiscard, maybe_unused]] auto ValidateRealModelEnvironmentGolden(
    const RealModelCaptureImage& environmentImage, const RealModelCaptureImage& directOnlyImage,
    const RealModelCaptureImage& lowRoughnessImage, const RealModelCaptureImage& highRoughnessImage)
    -> duct::Result<void> {
    if (environmentImage.width != kRealModelCaptureWidth ||
        environmentImage.height != kRealModelCaptureHeight ||
        environmentImage.pixels.size() != kRealModelCaptureByteCount) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model golden capture has an unexpected extent",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (directOnlyImage.pixels.size() != environmentImage.pixels.size() ||
        lowRoughnessImage.pixels.size() != environmentImage.pixels.size() ||
        highRoughnessImage.pixels.size() != environmentImage.pixels.size()) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model golden capture sizes do not match",
                                       duct::ErrorSubsystem::Rendering);
    }

    const std::array<Rgba8Pixel, 8> borderSamples{{
        ReadRgba8Pixel(environmentImage, 8, 8),
        ReadRgba8Pixel(environmentImage, environmentImage.width / 2U, 8),
        ReadRgba8Pixel(environmentImage, environmentImage.width - 9U, 8),
        ReadRgba8Pixel(environmentImage, 8, environmentImage.height / 2U),
        ReadRgba8Pixel(environmentImage, environmentImage.width - 9U, environmentImage.height / 2U),
        ReadRgba8Pixel(environmentImage, 8, environmentImage.height - 9U),
        ReadRgba8Pixel(environmentImage, environmentImage.width / 2U, environmentImage.height - 9U),
        ReadRgba8Pixel(environmentImage, environmentImage.width - 9U, environmentImage.height - 9U),
    }};

    int maxBorderRange = 0;
    for (std::size_t i = 0; i < borderSamples.size(); ++i) {
        if (borderSamples[i].a < 250U) {
            return duct::Result<void>::Err(ErrorCode::InvalidData,
                                           "Real-model skybox readback alpha is not opaque",
                                           duct::ErrorSubsystem::Rendering);
        }
        for (std::size_t j = i + 1; j < borderSamples.size(); ++j) {
            maxBorderRange =
                (std::max)(maxBorderRange, PixelDistance(borderSamples[i], borderSamples[j]));
        }
    }
    if (maxBorderRange < kMinimumSkyboxBorderRange) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model skybox readback is too flat; expected varied cubemap output",
            duct::ErrorSubsystem::Rendering);
    }

    const auto centerRegionX = environmentImage.width / 4U;
    const auto centerRegionY = environmentImage.height / 4U;
    const auto centerRegionWidth = environmentImage.width / 2U;
    const auto centerRegionHeight = environmentImage.height / 2U;

    const auto centerAverage = AverageRegion(environmentImage, centerRegionX, centerRegionY,
                                             centerRegionWidth, centerRegionHeight);
    const auto topBorderAverage = AverageRegion(environmentImage, 0, 0, environmentImage.width, 12);
    const double centerVsSkybox = AverageDistance(centerAverage, topBorderAverage);
    const double centerLuma = PixelLuma(ReadRgba8Pixel(
        environmentImage, environmentImage.width / 2U, environmentImage.height / 2U));
    if (centerVsSkybox < kMinimumHelmetCenterDelta || centerLuma <= 8.0) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model DamagedHelmet capture does not separate the model from the skybox",
            duct::ErrorSubsystem::Rendering);
    }

    const double materialEnvironmentAverageDelta =
        AverageImageDifference(environmentImage, directOnlyImage, centerRegionX, centerRegionY,
                               centerRegionWidth, centerRegionHeight);
    const int materialEnvironmentMaxDelta =
        MaxImageDifference(environmentImage, directOnlyImage, centerRegionX, centerRegionY,
                           centerRegionWidth, centerRegionHeight);
    if (materialEnvironmentAverageDelta < kMinimumMaterialEnvironmentAverageDelta ||
        materialEnvironmentMaxDelta < kMinimumMaterialEnvironmentMaxDelta) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model material output did not respond to the BRDF/environment lighting branch",
            duct::ErrorSubsystem::Rendering);
    }

    const double roughnessAverageDelta =
        AverageImageDifference(lowRoughnessImage, highRoughnessImage, centerRegionX, centerRegionY,
                               centerRegionWidth, centerRegionHeight);
    const int roughnessMaxDelta =
        MaxImageDifference(lowRoughnessImage, highRoughnessImage, centerRegionX, centerRegionY,
                           centerRegionWidth, centerRegionHeight);
    if (roughnessAverageDelta < kMinimumRoughnessAverageDelta ||
        roughnessMaxDelta < kMinimumRoughnessMaxDelta) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model prefilter roughness sweep did not change rendered material output",
            duct::ErrorSubsystem::Rendering);
    }

    std::printf("[INFO] Environment golden: skyboxRange=%d centerVsSkybox=%.2f "
                "iblDelta(avg=%.3f,max=%d) roughnessDelta(avg=%.3f,max=%d)\n",
                maxBorderRange, centerVsSkybox, materialEnvironmentAverageDelta,
                materialEnvironmentMaxDelta, roughnessAverageDelta, roughnessMaxDelta);
    return duct::Result<void>::Ok();
}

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
    const char* debugName) -> duct::Result<RealModelMaterialOverride> {
    RealModelMaterialOverride materialOverride(device);

    RealModelMaterialUniforms uniforms{
        .baseColorFactor = material.GetBaseColorFactor(),
        .emissiveAndNormalScale = {material.GetEmissiveFactor().x, material.GetEmissiveFactor().y,
                                   material.GetEmissiveFactor().z, material.GetNormalScale()},
        .metallicRoughnessPadding = {material.GetMetallicFactor(), roughnessFactor,
                                     material.GetOcclusionStrength(),
                                     normalTexture.format == duct::rhi::Format::BC5_UNorm ? 1.F
                                                                                          : 0.F},
        .alphaParams = {material.GetAlphaCutoff(), static_cast<float>(material.GetAlphaMode()), 0,
                        0},
    };

    for (const auto& entry : material.TextureRefs()) {
        const auto& t = entry.binding->sampling.transform;
        const float c = std::cos(t.rotation);
        const float s = std::sin(t.rotation);
        const auto row = static_cast<std::size_t>(entry.slot) * 2;
        uniforms.uvRows[row] = {c * t.scale.x, -s * t.scale.y, t.offset.x,
                                entry.binding->sampling.texCoord == 1 ? 1.0F : 0.0F};
        uniforms.uvRows[row + 1] = {s * t.scale.x, c * t.scale.y, t.offset.y, 0};
    }

    duct::rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(RealModelMaterialUniforms);
    uboDesc.usage = duct::rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = debugName;

    auto uboResult = device.CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(uboResult).TakeError());
    }
    materialOverride.materialUBO = uboResult.Unwrap();

    duct::gpu_runtime::BufferUploadRequest upload;
    upload.dst = materialOverride.materialUBO;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime.UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(uploadResult).TakeError());
    }
    auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(consumeResult).TakeError());
    }

    auto bindGroupResult = device.AllocateBindGroup(materialBindGroupLayout);
    if (bindGroupResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(bindGroupResult).TakeError());
    }
    materialOverride.bindGroup = bindGroupResult.Unwrap();

    std::array<duct::rhi::BindGroupWrite, 6> writes{{
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 0,
            .type = duct::rhi::BindingType::UniformBuffer,
            .buffer =
                duct::rhi::BufferBinding{
                    .buffer = materialOverride.materialUBO,
                    .offset = 0,
                    .range = sizeof(RealModelMaterialUniforms),
                },
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 1,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = albedoTexture.texture,
                                                            .sampler = samplers[0]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 2,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = normalTexture.texture,
                                                            .sampler = samplers[1]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 3,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image =
                duct::rhi::CombinedImageSamplerBinding{.texture = metallicRoughnessTexture.texture,
                                                       .sampler = samplers[2]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 4,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = emissiveTexture.texture,
                                                            .sampler = samplers[3]},
        },
        duct::rhi::BindGroupWrite{
            .bindGroup = materialOverride.bindGroup,
            .binding = 5,
            .type = duct::rhi::BindingType::CombinedImageSampler,
            .image = duct::rhi::CombinedImageSamplerBinding{.texture = occlusionTexture.texture,
                                                            .sampler = samplers[4]},
        },
    }};

    auto updateResult = device.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return duct::Result<RealModelMaterialOverride>::Err(std::move(updateResult).TakeError());
    }

    return duct::Result<RealModelMaterialOverride>::Ok(std::move(materialOverride));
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
            "Real-model IBL validation requires an active EnvironmentComponent",
            duct::ErrorSubsystem::Rendering);
    }
    if (data.status == RenderEnvironmentStatus::MultipleActiveEnvironments) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation found multiple active EnvironmentComponent instances",
            duct::ErrorSubsystem::Rendering);
    }
    if (data.status == RenderEnvironmentStatus::NullEnvironmentRef) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model IBL validation found an active null environment reference",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Err(ErrorCode::InvalidData,
                                   "Real-model IBL validation environment status is inconsistent",
                                   duct::ErrorSubsystem::Rendering);
}

[[maybe_unused]] auto ResolveRealModelEnvironmentBinding(
    const duct::scene_renderer::RenderEnvironmentData& environmentData,
    const duct::resource::AssetRegistry& assetRegistry, duct::resource::Registry& registry,
    duct::render_residency::Manager& residency, ScenePresentationRenderResources& resources)
    -> duct::Result<void> {
    auto statusResult = ValidateRealModelEnvironmentData(environmentData);
    if (statusResult.IsErr()) {
        return statusResult;
    }
    auto environmentHandleResult =
        duct::scene_renderer::FindLoadedResourceRef<duct::resource::EnvironmentResource>(
            environmentData.environment, assetRegistry, registry);
    if (environmentHandleResult.IsErr()) {
        return duct::PropagateError(std::move(environmentHandleResult).TakeError(),
                                    "Real-model environment resource resolve failed");
    }
    auto environmentHandle = environmentHandleResult.Unwrap();
    auto environmentResult = registry.Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return duct::PropagateError(std::move(environmentResult).TakeError(),
                                    "Real-model environment resource lookup failed");
    }
    const auto& environment = environmentResult.Unwrap().get();
    if (environment.GetPrefilterMipLevels() <= 1U) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment resource must contain a prefilter mip chain",
            duct::ErrorSubsystem::Rendering);
    }
    if (environment.GetMaxPrefilterLod() <= 0.0F) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment resource must expose maxPrefilterLod > 0",
            duct::ErrorSubsystem::Rendering);
    }

    duct::resource::Ref<duct::resource::TextureResource> brdfLutRef;
    brdfLutRef.assetId = duct::scene_renderer::kBrdfLutAssetId;
    auto brdfHandleResult =
        duct::scene_renderer::FindLoadedResourceRef<duct::resource::TextureResource>(
            brdfLutRef, assetRegistry, registry);
    if (brdfHandleResult.IsErr()) {
        return duct::PropagateError(std::move(brdfHandleResult).TakeError(),
                                    "Real-model BRDF LUT resource resolve failed");
    }
    auto brdfHandle = brdfHandleResult.Unwrap();
    auto brdfResult = registry.Get(brdfHandle);
    if (brdfResult.IsErr()) {
        return duct::PropagateError(std::move(brdfResult).TakeError(),
                                    "Real-model BRDF LUT resource lookup failed");
    }

    auto brdfGpuResult =
        residency.GetOrUploadTexture(brdfHandle, brdfResult.Unwrap(),
                                     duct::render_residency::TexturePolicy{

                                         .colorSpace = duct::resource::MaterialColorSpace::Data,
                                     });
    if (brdfGpuResult.IsErr()) {
        return duct::PropagateError(std::move(brdfGpuResult).TakeError(),
                                    "Real-model BRDF LUT GPU upload failed");
    }

    auto environmentGpuResult =
        residency.GetOrUploadEnvironment(environmentHandle, environment, brdfGpuResult.Unwrap());
    if (environmentGpuResult.IsErr()) {
        return duct::PropagateError(std::move(environmentGpuResult).TakeError(),
                                    "Real-model environment GPU upload failed");
    }

    const auto& entry = environmentGpuResult.Unwrap().get();
    if (!entry.bindGroup.IsValid()) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model environment bind group is invalid",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (entry.maxPrefilterLod <= 0.0F) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model environment bind group is inert",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (entry.maxPrefilterLod < environment.GetMaxPrefilterLod()) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model environment prefilter sampler LOD does not cover the resource mip chain",
            duct::ErrorSubsystem::Rendering);
    }

    resources.environmentBindGroup = entry.bindGroup;
    resources.hasEnvironmentLighting = true;
    resources.environmentMaxPrefilterLod = entry.maxPrefilterLod;
    resources.environmentPrefilterMipLevels = environment.GetPrefilterMipLevels();
    return duct::Result<void>::Ok();
}

[[maybe_unused]] auto
CreateRealModelRenderResources(duct::rhi::Device& device,
                               duct::rhi::PresentationTargetHandle primaryTarget,
                               ScenePresentationRenderResources& resources) -> duct::Result<void> {
    auto targetInfoResult = device.GetPresentationTargetInfo(primaryTarget);
    if (targetInfoResult.IsErr()) {
        return duct::Result<void>::Err(std::move(targetInfoResult).TakeError());
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    resources.renderWidth = targetInfo.width;
    resources.renderHeight = targetInfo.height;
    resources.presentationFormat = targetInfo.colorFormat;

    resources.depthFormat = device.GetPreferredDepthFormat();
    if (resources.depthFormat == duct::rhi::Format::Undefined ||
        !device.IsDepthFormatSupported(resources.depthFormat)) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "No supported depth format for real-model visual render",
                                       duct::ErrorSubsystem::Rendering);
    }

    auto vertResult = LoadSceneShader(device, "scene_renderer/forward/scene.vert.spv",
                                      duct::rhi::ShaderStage::Vertex, "real_model_scene_vert");
    if (vertResult.IsErr()) {
        return duct::Result<void>::Err(std::move(vertResult).TakeError());
    }
    resources.vertShader = vertResult.Unwrap();

    auto fragResult = LoadSceneShader(device, "scene_renderer/forward/scene.frag.spv",
                                      duct::rhi::ShaderStage::Fragment, "real_model_scene_frag");
    if (fragResult.IsErr()) {
        return duct::Result<void>::Err(std::move(fragResult).TakeError());
    }
    resources.fragShader = fragResult.Unwrap();

    auto skyboxVertResult =
        LoadSceneShader(device, "scene_renderer/sky/skybox.vert.spv",
                        duct::rhi::ShaderStage::Vertex, "real_model_skybox_vert");
    if (skyboxVertResult.IsErr()) {
        return duct::Result<void>::Err(std::move(skyboxVertResult).TakeError());
    }
    resources.skyboxVertShader = skyboxVertResult.Unwrap();

    auto skyboxFragResult =
        LoadSceneShader(device, "scene_renderer/sky/skybox.frag.spv",
                        duct::rhi::ShaderStage::Fragment, "real_model_skybox_frag");
    if (skyboxFragResult.IsErr()) {
        return duct::Result<void>::Err(std::move(skyboxFragResult).TakeError());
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
            return duct::Result<void>::Err(std::move(layoutResult).TakeError());
        }
        resources.frameBindGroupLayout = layoutResult.Unwrap();
    }

    {
        std::array<duct::rhi::BindGroupLayoutEntry, 6> bindings{{
            {0, duct::rhi::BindingType::UniformBuffer, duct::rhi::ShaderStageMask::Fragment},
            {1, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {2, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {3, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {4, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
            {5, duct::rhi::BindingType::CombinedImageSampler, duct::rhi::ShaderStageMask::Fragment},
        }};
        duct::rhi::BindGroupLayoutDesc desc;
        desc.bindings = bindings;
        desc.debugName = "real_model_scene_material_layout";
        auto layoutResult = device.CreateBindGroupLayout(desc);
        if (layoutResult.IsErr()) {
            return duct::Result<void>::Err(std::move(layoutResult).TakeError());
        }
        resources.materialBindGroupLayout = layoutResult.Unwrap();
    }

    {
        auto layoutResult =
            duct::render_residency::Manager::CreateEnvironmentBindGroupLayout(device);
        if (layoutResult.IsErr()) {
            return duct::Result<void>::Err(std::move(layoutResult).TakeError());
        }
        resources.environmentBindGroupLayout = layoutResult.Unwrap();
    }

    duct::rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(duct::render_pipeline_forward::FrameUniforms);
    uboDesc.usage = duct::rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = duct::rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "real_model_scene_frame_ubo";
    auto uboResult = device.CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return duct::Result<void>::Err(std::move(uboResult).TakeError());
    }
    resources.frameUBO = uboResult.Unwrap();

    auto frameBindGroupResult = device.AllocateBindGroup(resources.frameBindGroupLayout);
    if (frameBindGroupResult.IsErr()) {
        return duct::Result<void>::Err(std::move(frameBindGroupResult).TakeError());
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
                    .range = sizeof(duct::render_pipeline_forward::FrameUniforms),
                },
        },
    }};
    auto updateResult = device.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return PrefixError("UpdateBindGroup(frame)", std::move(updateResult));
    }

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
        return duct::Result<void>::Err(std::move(pipelineLayoutResult).TakeError());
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
        return duct::Result<void>::Err(std::move(depthResult).TakeError());
    }
    resources.depthTexture = depthResult.Unwrap();

    std::array<duct::rhi::VertexAttributeDesc, 6> attrs{{
        {.location = 0, .format = duct::rhi::VertexFormat::Float32x3, .offset = 0},
        {.location = 1, .format = duct::rhi::VertexFormat::Float32x3, .offset = 12},
        {.location = 2, .format = duct::rhi::VertexFormat::Float32x2, .offset = 24},
        {.location = 3, .format = duct::rhi::VertexFormat::Float32x4, .offset = 32},
        {.location = 4, .format = duct::rhi::VertexFormat::Float32x2, .offset = 48},
        {.location = 5, .format = duct::rhi::VertexFormat::Float32x4, .offset = 56},
    }};
    duct::rhi::VertexBufferLayoutDesc vertexLayout{
        .binding = 0,
        .stride = static_cast<std::uint32_t>(sizeof(duct::resource::StaticMeshVertex)),
        .attributes = std::span<const duct::rhi::VertexAttributeDesc>(attrs),
    };

    duct::rhi::GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = resources.vertShader;
    pipelineDesc.fragmentShader = resources.fragShader;
    pipelineDesc.pipelineLayout = resources.pipelineLayout;
    pipelineDesc.colorAttachmentFormat = resources.presentationFormat;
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
        return duct::Result<void>::Err(std::move(pipelineResult).TakeError());
    }
    resources.pipeline = pipelineResult.Unwrap();

    auto capturePipelineDesc = pipelineDesc;
    capturePipelineDesc.colorAttachmentFormat = kRealModelCaptureFormat;
    capturePipelineDesc.debugName = "real_model_capture_scene_pipeline";
    auto capturePipelineResult = device.CreateGraphicsPipeline(capturePipelineDesc);
    if (capturePipelineResult.IsErr()) {
        return duct::Result<void>::Err(std::move(capturePipelineResult).TakeError());
    }
    resources.capturePipeline = capturePipelineResult.Unwrap();

    duct::rhi::GraphicsPipelineDesc skyboxDesc;
    skyboxDesc.vertexShader = resources.skyboxVertShader;
    skyboxDesc.fragmentShader = resources.skyboxFragShader;
    skyboxDesc.pipelineLayout = resources.pipelineLayout;
    skyboxDesc.colorAttachmentFormat = resources.presentationFormat;
    skyboxDesc.topology = duct::rhi::PrimitiveTopology::TriangleList;
    skyboxDesc.depthStencil.depthAttachmentFormat = resources.depthFormat;
    skyboxDesc.debugName = "real_model_skybox_pipeline";
    auto skyboxPipelineResult = device.CreateGraphicsPipeline(skyboxDesc);
    if (skyboxPipelineResult.IsErr()) {
        return duct::Result<void>::Err(std::move(skyboxPipelineResult).TakeError());
    }
    resources.skyboxPipeline = skyboxPipelineResult.Unwrap();

    auto captureSkyboxDesc = skyboxDesc;
    captureSkyboxDesc.colorAttachmentFormat = kRealModelCaptureFormat;
    captureSkyboxDesc.debugName = "real_model_capture_skybox_pipeline";
    auto captureSkyboxPipelineResult = device.CreateGraphicsPipeline(captureSkyboxDesc);
    if (captureSkyboxPipelineResult.IsErr()) {
        return duct::Result<void>::Err(std::move(captureSkyboxPipelineResult).TakeError());
    }
    resources.captureSkyboxPipeline = captureSkyboxPipelineResult.Unwrap();

    return duct::Result<void>::Ok();
}

auto SyncRealModelPresentationResources(duct::rhi::Device& device,
                                        const duct::rhi::PresentationTargetInfo& targetInfo,
                                        ScenePresentationRenderResources& resources)
    -> duct::Result<void> {
    const auto width = targetInfo.width;
    const auto height = targetInfo.height;
    if (width == 0U || height == 0U) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model presentation target extent is zero",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (targetInfo.colorFormat != resources.presentationFormat) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model presentation format changed; full pipeline recreation is required",
            duct::ErrorSubsystem::Rendering);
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
        return duct::Result<void>::Err(std::move(depthResult).TakeError());
    }
    resources.depthTexture = depthResult.Unwrap();
    return duct::Result<void>::Ok();
}

void DestroyRealModelCaptureResources(duct::rhi::Device& device,
                                      ScenePresentationRenderResources& resources) noexcept {
    if (resources.captureReadbackBuffer.IsValid()) {
        device.DestroyBuffer(resources.captureReadbackBuffer);
        resources.captureReadbackBuffer.Reset();
    }
    if (resources.captureDepthTexture.IsValid()) {
        device.DestroyTexture(resources.captureDepthTexture);
        resources.captureDepthTexture.Reset();
    }
    if (resources.captureColorTexture.IsValid()) {
        device.DestroyTexture(resources.captureColorTexture);
        resources.captureColorTexture.Reset();
    }
}

auto CreateRealModelCaptureResources(duct::rhi::Device& device,
                                     ScenePresentationRenderResources& resources)
    -> duct::Result<void> {
    if (resources.captureColorTexture.IsValid() && resources.captureDepthTexture.IsValid() &&
        resources.captureReadbackBuffer.IsValid()) {
        return duct::Result<void>::Ok();
    }

    device.WaitIdle();
    DestroyRealModelCaptureResources(device, resources);

    duct::rhi::TextureDesc colorDesc;
    colorDesc.width = kRealModelCaptureWidth;
    colorDesc.height = kRealModelCaptureHeight;
    colorDesc.format = kRealModelCaptureFormat;
    colorDesc.usage =
        duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::TransferSrc;
    colorDesc.debugName = "real_model_environment_golden_color";
    auto colorResult = device.CreateTexture(colorDesc);
    if (colorResult.IsErr()) {
        return duct::Result<void>::Err(std::move(colorResult).TakeError());
    }
    resources.captureColorTexture = colorResult.Unwrap();

    duct::rhi::TextureDesc depthDesc;
    depthDesc.width = kRealModelCaptureWidth;
    depthDesc.height = kRealModelCaptureHeight;
    depthDesc.format = resources.depthFormat;
    depthDesc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    depthDesc.debugName = "real_model_environment_golden_depth";
    auto depthResult = device.CreateTexture(depthDesc);
    if (depthResult.IsErr()) {
        DestroyRealModelCaptureResources(device, resources);
        return duct::Result<void>::Err(std::move(depthResult).TakeError());
    }
    resources.captureDepthTexture = depthResult.Unwrap();

    duct::rhi::BufferDesc readbackDesc;
    readbackDesc.size = kRealModelCaptureByteCount;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    readbackDesc.debugName = "real_model_environment_golden_readback";
    auto readbackResult = device.CreateBuffer(readbackDesc);
    if (readbackResult.IsErr()) {
        DestroyRealModelCaptureResources(device, resources);
        return duct::Result<void>::Err(std::move(readbackResult).TakeError());
    }
    resources.captureReadbackBuffer = readbackResult.Unwrap();
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MakeRealModelCaptureTarget(const ScenePresentationRenderResources& resources)
    -> RealModelRenderTarget {
    RealModelRenderTarget target;
    target.colorTarget.kind = duct::rhi::RenderingAttachmentTargetKind::Texture;
    target.colorTarget.texture = resources.captureColorTexture;
    target.depthTexture = resources.captureDepthTexture;
    target.colorFormat = kRealModelCaptureFormat;
    target.scenePipeline = resources.capturePipeline;
    target.skyboxPipeline = resources.captureSkyboxPipeline;
    target.width = kRealModelCaptureWidth;
    target.height = kRealModelCaptureHeight;
    target.colorFinalState = duct::rhi::ResourceState::CopySrc;
    return target;
}

[[nodiscard]] auto
MakeRealModelPresentationTarget(const ScenePresentationRenderResources& resources,
                                const duct::rhi::AcquiredPresentationTarget& acquired)
    -> RealModelRenderTarget {
    RealModelRenderTarget target;
    target.colorTarget.kind = duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
    target.colorTarget.presentationTarget = acquired.target;
    target.depthTexture = resources.depthTexture;
    target.colorFormat = acquired.info.colorFormat;
    target.scenePipeline = resources.pipeline;
    target.skyboxPipeline = resources.skyboxPipeline;
    target.width = acquired.info.width;
    target.height = acquired.info.height;
    target.colorFinalState = duct::rhi::ResourceState::Present;
    return target;
}

auto PumpRealModelEvents(duct::platform::Platform& platform, duct::rhi::Device& device,
                         duct::rhi::PresentationTargetHandle primaryTarget, bool& closeRequested)
    -> duct::Result<void> {
    auto pollResult = platform.PollEvents();
    if (pollResult.IsErr()) {
        return duct::PropagateError(std::move(pollResult).TakeError(), "PollEvents");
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
                auto notify =
                    device.NotifyPresentationTargetExtentChanged(primaryTarget, width, height);
                if (notify.IsErr()) {
                    return duct::PropagateError(std::move(notify).TakeError(),
                                                "NotifyPresentationTargetExtentChanged");
                }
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
    duct::scene_renderer::SceneRenderer& sceneRenderer, std::uint32_t renderWidth,
    std::uint32_t renderHeight) -> duct::Result<void> {
    if (renderWidth == 0U || renderHeight == 0U) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Real-model render resources have zero extent",
                                       duct::ErrorSubsystem::Rendering);
    }

    const float aspect = static_cast<float>(renderWidth) / static_cast<float>(renderHeight);
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{aspect});
    cameraSystem.OnUpdate();
    renderCameraSystem.OnUpdate();
    renderLightingSystem.OnUpdate();
    renderEnvironmentSystem.OnUpdate();

    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    if (environmentDataResult.IsErr()) {
        return duct::PropagateError(std::move(environmentDataResult).TakeError(),
                                    "GetSingleton(RenderEnvironmentData)");
    }
    auto environmentStatusResult =
        ValidateRealModelEnvironmentData(environmentDataResult.Unwrap().get());
    if (environmentStatusResult.IsErr()) {
        return environmentStatusResult;
    }

    auto updateResult = sceneRenderer.OnUpdate(duct::tests::rendering::ViewFromWorld(world),
                                               duct::tests::rendering::EmptyCulling());
    if (updateResult.IsErr()) {
        return duct::PropagateError(std::move(updateResult).TakeError(), "SceneRenderer::OnUpdate");
    }
    return duct::Result<void>::Ok();
}

auto RenderRealModelFrame(duct::rhi::Device& device,
                          duct::rhi::PresentationTargetHandle primaryTarget,
                          duct::ecs::World& world, duct::camera::CameraSystem& cameraSystem,
                          duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
                          duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
                          duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
                          duct::scene_renderer::SceneRenderer& sceneRenderer,
                          std::span<const RealModelDrawPayload> drawPayloads,
                          ScenePresentationRenderResources& resources,
                          const RealModelRenderTarget* requestedTarget = nullptr,
                          bool enableMaterialEnvironmentLighting = true,
                          duct::rhi::BindGroupHandle materialBindGroupOverride = {})
    -> duct::Result<void> {
    auto beginResult = duct::tests::rendering::BeginPresentationFrame(device, primaryTarget);
    if (beginResult.IsErr()) {
        return PrefixError("BeginPresentationFrame", std::move(beginResult));
    }
    auto active = std::move(beginResult).Unwrap();

    auto abortWith = [&device, &active](std::string_view step, auto& result) -> duct::Result<void> {
        auto failure = std::move(result).TakeError().WithContext(std::string(step));
        auto abort = device.AbortPresentationBatch(std::move(active.batch));
        if (abort.IsErr()) {
            failure = std::move(failure).WithRelated(
                std::move(abort).TakeError().WithContext("AbortPresentationBatch"));
        }
        return duct::Result<void>::Err(std::move(failure));
    };

    if (active.acquired.size() != 1U || active.acquired.front().target != primaryTarget) {
        auto invalidAcquire = duct::Result<void>::Err(
            ErrorCode::InvalidState,
            "Real-model frame requires exactly one acquired primary presentation target",
            duct::ErrorSubsystem::Rendering);
        return abortWith("BeginPresentationFrame", invalidAcquire);
    }
    const auto acquired = active.acquired.front();

    auto syncResult = SyncRealModelPresentationResources(device, acquired.info, resources);
    if (syncResult.IsErr()) {
        return abortWith("SyncRealModelPresentationResources", syncResult);
    }

    RealModelRenderTarget target;
    if (requestedTarget == nullptr) {
        target = MakeRealModelPresentationTarget(resources, acquired);
    } else {
        target = *requestedTarget;
    }

    auto stateResult = UpdateRealModelFrameState(world, cameraSystem, renderCameraSystem,
                                                 renderLightingSystem, renderEnvironmentSystem,
                                                 sceneRenderer, target.width, target.height);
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
        auto missingEnvironment = duct::Result<void>::Err(
            ErrorCode::InvalidData, "Real-model frame has no resolved IBL environment binding",
            duct::ErrorSubsystem::Rendering);
        return abortWith("ResolveRealModelEnvironmentBinding", missingEnvironment);
    }

    const bool frameEnvironmentLighting =
        resources.hasEnvironmentLighting && enableMaterialEnvironmentLighting;
    auto frameUniformsResult = duct::render_pipeline_forward::BuildFrameUniforms(
        viewDataResult.Unwrap().get(), lightingDataResult.Unwrap().get(), frameEnvironmentLighting);
    if (frameUniformsResult.IsErr()) {
        return abortWith("BuildForwardFrameUniforms", frameUniformsResult);
    }
    const auto frameUniforms = frameUniformsResult.Unwrap();
    const std::uint32_t expectedEnvironmentFlag = frameEnvironmentLighting ? 1U : 0U;
    if (frameUniforms.environmentFlags[0] != expectedEnvironmentFlag) {
        auto invalidUniforms = duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Real-model frame uniforms did not encode the requested environment lighting state",
            duct::ErrorSubsystem::Rendering);
        return abortWith("BuildForwardFrameUniforms", invalidUniforms);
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
    renderingInfo.colorAttachment.target = target.colorTarget;
    renderingInfo.colorAttachment.format = target.colorFormat;
    renderingInfo.colorAttachment.clearColor = {0.03F, 0.05F, 0.08F, 1.0F};
    renderingInfo.colorAttachment.finalState = target.colorFinalState;
    renderingInfo.renderWidth = target.width;
    renderingInfo.renderHeight = target.height;
    renderingInfo.hasDepth = true;
    renderingInfo.depthAttachment.target.kind = duct::rhi::RenderingAttachmentTargetKind::Texture;
    renderingInfo.depthAttachment.target.texture = target.depthTexture;
    renderingInfo.depthAttachment.format = resources.depthFormat;
    renderingInfo.depthAttachment.clearDepth = 1.0F;
    renderingInfo.depthAttachment.loadOp = duct::rhi::LoadOp::Clear;
    renderingInfo.depthAttachment.storeOp = duct::rhi::StoreOp::DontCare;
    renderingInfo.depthAttachment.finalState = duct::rhi::ResourceState::DepthWrite;

    auto renderBegin = commandList->BeginRendering(renderingInfo);
    if (renderBegin.IsErr()) {
        return abortWith("BeginRendering", renderBegin);
    }

    auto failInPass = [&abortWith, commandList](std::string_view step,
                                                auto& result) -> duct::Result<void> {
        (void)commandList->EndRendering();
        (void)commandList->End();
        return abortWith(step, result);
    };

    duct::rhi::Viewport viewport{
        0.0F, 0.0F, static_cast<float>(target.width), static_cast<float>(target.height),
        0.0F, 1.0F};
    auto viewportSet = commandList->SetViewport(viewport);
    if (viewportSet.IsErr()) {
        return failInPass("SetViewport", viewportSet);
    }

    duct::rhi::ScissorRect scissor{0, 0, target.width, target.height};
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
            ErrorCode::InvalidData, "Real-model scene environment bind group was not created",
            duct::ErrorSubsystem::Rendering);
        return failInPass("SetBindGroup(environment)", invalidEnvironment);
    }
    auto environmentBind =
        commandList->SetBindGroup(2, resources.pipelineLayout, resources.environmentBindGroup);
    if (environmentBind.IsErr()) {
        return failInPass("SetBindGroup(environment)", environmentBind);
    }

    if (!target.skyboxPipeline.IsValid()) {
        auto invalidSkybox = duct::Result<void>::Err(ErrorCode::InvalidData,
                                                     "Real-model skybox pipeline was not created",
                                                     duct::ErrorSubsystem::Rendering);
        return failInPass("SetPipeline(skybox)", invalidSkybox);
    }
    auto skyboxPipelineSet = commandList->SetPipeline(target.skyboxPipeline);
    if (skyboxPipelineSet.IsErr()) {
        return failInPass("SetPipeline(skybox)", skyboxPipelineSet);
    }

    auto skyboxDraw = commandList->Draw(3);
    if (skyboxDraw.IsErr()) {
        return failInPass("Draw(skybox)", skyboxDraw);
    }

    if (!target.scenePipeline.IsValid()) {
        auto invalidPipeline = duct::Result<void>::Err(ErrorCode::InvalidData,
                                                       "Real-model scene pipeline was not created",
                                                       duct::ErrorSubsystem::Rendering);
        return failInPass("SetPipeline(scene)", invalidPipeline);
    }
    auto pipelineSet = commandList->SetPipeline(target.scenePipeline);
    if (pipelineSet.IsErr()) {
        return failInPass("SetPipeline(scene)", pipelineSet);
    }

    for (const auto& draw : drawPayloads) {
        auto vertexBufferSet = commandList->SetVertexBuffer(draw.vertexBuffer);
        if (vertexBufferSet.IsErr()) {
            return failInPass("SetVertexBuffer", vertexBufferSet);
        }

        auto indexBufferSet = commandList->SetIndexBuffer(draw.indexBuffer);
        if (indexBufferSet.IsErr()) {
            return failInPass("SetIndexBuffer", indexBufferSet);
        }

        const auto materialBindGroup = materialBindGroupOverride.IsValid()
                                           ? materialBindGroupOverride
                                           : draw.materialBindGroup;
        auto materialBind =
            commandList->SetBindGroup(1, resources.pipelineLayout, materialBindGroup);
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

    if (target.colorTarget.kind == duct::rhi::RenderingAttachmentTargetKind::Texture) {
        auto failAfterPass = [&abortWith, commandList](std::string_view step,
                                                       auto& result) -> duct::Result<void> {
            (void)commandList->End();
            return abortWith(step, result);
        };

        duct::rhi::RenderingInfo presentInfo;
        presentInfo.colorAttachment.target.kind =
            duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
        presentInfo.colorAttachment.target.presentationTarget = acquired.target;
        presentInfo.colorAttachment.format = acquired.info.colorFormat;
        presentInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
        presentInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
        presentInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
        presentInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
        presentInfo.renderWidth = acquired.info.width;
        presentInfo.renderHeight = acquired.info.height;

        auto presentBegin = commandList->BeginRendering(presentInfo);
        if (presentBegin.IsErr()) {
            return failAfterPass("BeginRendering(presentation target clear)", presentBegin);
        }
        auto presentEnd = commandList->EndRendering();
        if (presentEnd.IsErr()) {
            return failAfterPass("EndRendering(presentation target clear)", presentEnd);
        }
    }

    auto recordEnd = commandList->End();
    if (recordEnd.IsErr()) {
        return abortWith("CommandList::End", recordEnd);
    }

    auto submitResult = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
        device.SubmitAndPresent(std::move(active.batch), *commandList));
    if (submitResult.IsErr()) {
        return PrefixError("SubmitAndPresent", std::move(submitResult));
    }
    return duct::Result<void>::Ok();
}

auto ReadRealModelCaptureImage(duct::rhi::Device& device,
                               ScenePresentationRenderResources& resources)
    -> duct::Result<RealModelCaptureImage> {
    duct::rhi::BufferTextureCopyRegion readbackRegion;
    readbackRegion.bufferOffset = 0;
    readbackRegion.bufferRowLength = 0;
    readbackRegion.bufferImageHeight = 0;
    readbackRegion.subresource.mipLevel = 0;
    readbackRegion.subresource.arrayLayer = 0;
    readbackRegion.width = kRealModelCaptureWidth;
    readbackRegion.height = kRealModelCaptureHeight;
    readbackRegion.depth = 1;

    auto copyResult = device.CopyTextureToBuffer(resources.captureColorTexture,
                                                 resources.captureReadbackBuffer, readbackRegion);
    if (copyResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(copyResult).TakeError());
    }

    RealModelCaptureImage image;
    image.width = kRealModelCaptureWidth;
    image.height = kRealModelCaptureHeight;
    image.pixels.assign(kRealModelCaptureByteCount, std::byte{0});
    auto readResult =
        device.ReadBuffer(resources.captureReadbackBuffer, 0, std::span<std::byte>(image.pixels));
    if (readResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(readResult).TakeError());
    }
    return duct::Result<RealModelCaptureImage>::Ok(std::move(image));
}

[[maybe_unused]] auto ReadForwardViewportCapture(duct::rhi::Device& device,
                                                 const duct::render_runtime::Instance& runtime,
                                                 const duct::render::OutputId& outputId,
                                                 duct::render::Extent2D expectedExtent)
    -> duct::Result<RealModelCaptureImage> {
    const auto output = runtime.GetPersistentOutput(outputId);
    if (!output.has_value() || !output->texture.IsValid() ||
        output->extent.width != expectedExtent.width ||
        output->extent.height != expectedExtent.height ||
        output->format != duct::rhi::Format::R8G8B8A8_UNorm) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData,
            "Forward real-model viewport output does not expose the required RGBA8 capture",
            duct::ErrorSubsystem::Rendering);
    }
    const auto viewport = output->texture;
    const auto width = output->extent.width;
    const auto height = output->extent.height;

    const std::size_t tightRowPitch =
        static_cast<std::size_t>(width) * kRealModelCaptureBytesPerPixel;
    const std::uint64_t rowAlignmentValue =
        device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
    if (rowAlignmentValue == 0 ||
        rowAlignmentValue > static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)())) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Forward real-model readback reported an invalid row alignment",
            duct::ErrorSubsystem::Rendering);
    }
    const auto rowAlignment = static_cast<std::size_t>(rowAlignmentValue);
    std::size_t copyRowPitch = 0;
    if (!duct::memory::CheckedAlignUp(tightRowPitch, rowAlignment, copyRowPitch) ||
        copyRowPitch % kRealModelCaptureBytesPerPixel != 0) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData,
            "Forward real-model readback cannot represent the required aligned row pitch",
            duct::ErrorSubsystem::Rendering);
    }
    const std::size_t bufferRowLength = copyRowPitch / kRealModelCaptureBytesPerPixel;
    if (bufferRowLength > (std::numeric_limits<std::uint32_t>::max)()) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Forward real-model readback row length exceeds RHI limits",
            duct::ErrorSubsystem::Rendering);
    }
    std::size_t readbackByteCount = 0;
    if (!duct::memory::CheckedMul(copyRowPitch, static_cast<std::size_t>(height),
                                  readbackByteCount)) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Forward real-model readback buffer size overflow",
            duct::ErrorSubsystem::Rendering);
    }

    duct::rhi::BufferDesc readbackDesc;
    readbackDesc.size = readbackByteCount;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    readbackDesc.debugName = "forward_real_model_viewport_readback";
    auto bufferResult = device.CreateBuffer(readbackDesc);
    if (bufferResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(bufferResult).TakeError());
    }
    const auto readback = bufferResult.Unwrap();

    duct::rhi::BufferTextureCopyRegion region;
    region.bufferOffset = 0;
    region.bufferRowLength =
        copyRowPitch == tightRowPitch ? 0U : static_cast<std::uint32_t>(bufferRowLength);
    region.bufferImageHeight = 0;
    region.subresource.mipLevel = 0;
    region.subresource.arrayLayer = 0;
    region.width = width;
    region.height = height;
    region.depth = 1;
    auto copy = device.CopyTextureToBuffer(viewport, readback, region);
    if (copy.IsErr()) {
        device.DestroyBuffer(readback);
        return duct::Result<RealModelCaptureImage>::Err(std::move(copy).TakeError());
    }

    RealModelCaptureImage image;
    image.width = width;
    image.height = height;
    image.pixels.assign(tightRowPitch * height, std::byte{0});
    std::vector<std::byte> paddedPixels(readbackByteCount);
    auto read = device.ReadBuffer(readback, 0, std::span<std::byte>(paddedPixels));
    device.DestroyBuffer(readback);
    if (read.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(read).TakeError());
    }
    for (std::size_t row = 0; row < height; ++row) {
        std::copy_n(paddedPixels.begin() + static_cast<std::ptrdiff_t>(row * copyRowPitch),
                    tightRowPitch,
                    image.pixels.begin() + static_cast<std::ptrdiff_t>(row * tightRowPitch));
    }
    return duct::Result<RealModelCaptureImage>::Ok(std::move(image));
}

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
    -> duct::Result<RealModelCaptureImage> {
    auto captureResourcesResult = CreateRealModelCaptureResources(device, resources);
    if (captureResourcesResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(
            std::move(captureResourcesResult).TakeError());
    }

    const auto captureTarget = MakeRealModelCaptureTarget(resources);
    auto renderResult = RenderRealModelFrame(
        device, primaryTarget, world, cameraSystem, renderCameraSystem, renderLightingSystem,
        renderEnvironmentSystem, sceneRenderer, drawPayloads, resources, &captureTarget,
        enableMaterialEnvironmentLighting, materialBindGroupOverride);
    if (renderResult.IsErr()) {
        return duct::Result<RealModelCaptureImage>::Err(std::move(renderResult).TakeError());
    }

    device.WaitIdle();
    return ReadRealModelCaptureImage(device, resources);
}

[[maybe_unused]] auto
RenderRealModelFrames(duct::platform::Platform& platform, duct::rhi::Device& device,
                      duct::rhi::PresentationTargetHandle primaryTarget, duct::ecs::World& world,
                      duct::camera::CameraSystem& cameraSystem,
                      duct::scene_renderer::RenderCameraSystem& renderCameraSystem,
                      duct::scene_renderer::RenderLightingSystem& renderLightingSystem,
                      duct::scene_renderer::RenderEnvironmentSystem& renderEnvironmentSystem,
                      duct::scene_renderer::SceneRenderer& sceneRenderer,
                      std::span<const RealModelDrawPayload> drawPayloads,
                      ScenePresentationRenderResources& resources) -> duct::Result<void> {
    const int targetFrames = ReadEnvInt("DUCT_REAL_MODEL_RENDER_FRAMES", 3, 1, 60000);
    const int holdMs = ReadEnvInt("DUCT_REAL_MODEL_HOLD_MS", 0, 0, 600000);

    std::printf("[INFO] Presenting DamagedHelmet for %d frame(s) at %ux%u. "
                "Set DUCT_REAL_MODEL_HOLD_MS to keep the window open.\n",
                targetFrames, resources.renderWidth, resources.renderHeight);

    for (int frameIndex = 0; frameIndex < targetFrames; ++frameIndex) {
        bool closeRequested = false;
        auto eventsResult = PumpRealModelEvents(platform, device, primaryTarget, closeRequested);
        if (eventsResult.IsErr()) {
            return eventsResult;
        }
        if (closeRequested) {
            return duct::Result<void>::Err(
                ErrorCode::Unknown, "Window closed before real-model visual frames completed",
                duct::ErrorSubsystem::Rendering);
        }

        auto frameResult = RenderRealModelFrame(
            device, primaryTarget, world, cameraSystem, renderCameraSystem, renderLightingSystem,
            renderEnvironmentSystem, sceneRenderer, drawPayloads, resources);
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
        auto eventsResult = PumpRealModelEvents(platform, device, primaryTarget, closeRequested);
        if (eventsResult.IsErr()) {
            return eventsResult;
        }
        if (closeRequested) {
            return duct::Result<void>::Ok();
        }

        auto frameResult = RenderRealModelFrame(
            device, primaryTarget, world, cameraSystem, renderCameraSystem, renderLightingSystem,
            renderEnvironmentSystem, sceneRenderer, drawPayloads, resources);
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
    bool bakeLighting = false, bool allowNoEnvironment = false) -> duct::Result<void> {
    (void)window;
    duct::scene::World sceneWorld(world);
    duct::core::TypeRegistry bakeTypes;
    duct::scene::Serializer bakeSerializer(bakeTypes);
    duct::editor_framework::CommandStack bakeCommands;
    std::unique_ptr<duct::editor::SceneDocument> bakeDocument;
    std::unique_ptr<duct::editor::LightingBake> bake;
    if (bakeLighting) {
        DUCT_TRY(sceneWorld.RebuildIndices());
        DUCT_TRY(sceneWorld.InitializeSnapshotCodecs());
        DUCT_TRY_ASSIGN(bakeDocument,
                        duct::editor::SceneDocument::Create(
                            duct::editor::SceneDocumentSource::Unsaved("Sponza preview.ductscene"),
                            sceneWorld, bakeSerializer, bakeCommands, {}, 1, true));
    }
    duct::jobs::JobSystem jobSystem;
    auto jobInit = jobSystem.Initialize(duct::jobs::JobSystemDesc{});
    if (jobInit.IsErr()) {
        return duct::PropagateError(std::move(jobInit).TakeError(),
                                    "Forward golden JobSystem::Initialize failed");
    }

    duct::render_runtime::Context runtimeContext{
        .rhiDevice = &device,
        .primaryPresentationTarget = primaryTarget,
        .gpuRuntime = &gpuRuntime,
        .vfs = &vfs,
        .assetRegistry = &assetRegistry,
        .resourceRegistry = &registry,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &computeWorldTransforms,
        .cameraSystem = &cameraSystem,
        .jobSystem = &jobSystem,
    };
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.preserveSceneDepth = true;
    if (allowNoEnvironment)
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{
        static_cast<float>(extent.width) / static_cast<float>(extent.height)});
    cameraSystem.OnUpdate();
    auto cameraSnapshot = world.GetSingleton<duct::scene::CameraView>();
    if (cameraSnapshot.IsErr()) {
        (void)jobSystem.Shutdown();
        return duct::Result<void>::Err(std::move(cameraSnapshot).TakeError());
    }
    const auto fixedView = cameraSnapshot.Unwrap().get();
    if (bakeLighting) {
        // This private comparison camera is viewport state, not an author Scene component.
        // All rendering below uses the captured external views; keep it out of SourceRevision.
        std::vector<duct::ecs::EntityHandle> viewportCameras;
        world.ForEachEntityWith<const duct::camera::CameraComponent>(
            [&](auto entity, const auto&) { viewportCameras.push_back(entity); });
        DUCT_TRY(world.DestroyEntities(viewportCameras));
    }

    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR);
    if (shaderLibrary.IsErr()) {
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(shaderLibrary).TakeError(),
                                    "Forward golden shader library load failed");
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();
    auto pipelineProvider = duct::render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    duct::render_runtime::PipelineRegistry pipelineRegistry;
    auto providerRegistration = pipelineRegistry.Register(std::move(pipelineProvider));
    if (providerRegistration.IsErr()) {
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(providerRegistration).TakeError(),
                                    "Forward golden provider registration failed");
    }

    auto runtimeResult = duct::render_runtime::Instance::Create(duct::render_runtime::CreateDesc{
        .context = runtimeContext,
        .shaderLibrary = shaderService,
        .options = options,
        .pipelineId = duct::render_pipeline_forward::kRenderPipelineId,
        .pipelineRegistry = &pipelineRegistry,
    });
    if (runtimeResult.IsErr()) {
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(runtimeResult).TakeError(),
                                    "Forward golden RenderRuntimeInstance::Create failed");
    }
    auto runtime = std::move(runtimeResult).Unwrap();
    const auto shutdownRuntime = [&] {
        if (bake) {
            auto closed = bake->Shutdown();
            if (closed.IsErr())
                duct::Fatal("RealModelLightingBake", closed.GetError());
            bake.reset();
        }
        runtime->Shutdown();
    };
    auto bakeStarted = std::chrono::steady_clock::time_point{};
    int warmupRemaining = bakeLighting ? ReadEnvInt("DUCT_REFLECTION_WARMUP_FRAMES", 0, 0, 600) : 0;
    std::uint64_t peakDeviceLocalBytes = 0;
    bool budgetSupported = false;
    std::array<std::vector<double>, 3> bakeFrameWallMs;
    if (bakeLighting) {
        bake = std::make_unique<duct::editor::LightingBake>(registry, assetRegistry, gpuRuntime,
                                                            *runtime, jobSystem);
        auto initialized = bake->InitializeShaders(shaderService);
        if (initialized.IsErr()) {
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return initialized;
        }
    }
    bool recordedFirstPreview = false;
    std::optional<std::chrono::steady_clock::time_point> finalCompletedAt;
    auto gridResult = duct::render_overlays::AnalyticGridPass::Create(
        {.device = &device, .shaderLibrary = &shaderService});
    if (gridResult.IsErr()) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return duct::Result<void>::Err(std::move(gridResult).TakeError());
    }
    auto grid = std::move(gridResult).Unwrap();
    auto overlays =
        runtime->ConfigureOverlayPasses({.passes = {{.id = "analytic_grid", .pass = grid}}});
    if (overlays.IsErr()) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return overlays;
    }
    auto lifecycleResult = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kForwardGoldenRenderOwner,
    });
    if (lifecycleResult.IsErr()) {
        shutdownRuntime();
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(lifecycleResult).TakeError(),
                                    "Forward golden RenderFrameLifecycle::Create failed");
    }
    auto frameLifecycle = std::move(lifecycleResult).Unwrap();
    auto bindLifecycle = runtime->BindFrameLifecycle(frameLifecycle);
    if (bindLifecycle.IsErr()) {
        shutdownRuntime();
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(bindLifecycle).TakeError(),
                                    "Forward golden BindFrameLifecycle failed");
    }

    std::vector<ForwardGoldenRuntimeFrame> submittedFrames;
    submittedFrames.reserve(2);
    RealModelCaptureImage fixedViewBaseline;
    RealModelCaptureImage perspectiveBaseline;
    RealModelCaptureImage gridVisibleCapture;
    // Perspective -> each axial view (grid on/off) -> Perspective, while the first view stays put.
    for (int frame = 0; frame < 8;) {
        const auto renderStarted = std::chrono::steady_clock::now();
        const bool warming = warmupRemaining > 0;
        if (bake && !warming && bakeStarted == std::chrono::steady_clock::time_point{}) {
            bakeStarted = std::chrono::steady_clock::now();
            std::uint64_t baselineDeviceLocalBytes = 0;
            for (const auto& heap : device.CaptureMemoryBudget().heaps)
                if (heap.domain == duct::rhi::GpuMemoryDomain::DeviceLocal && heap.budgetSupported)
                    baselineDeviceLocalBytes += heap.usageBytes;
            std::printf("[REFLECTION_BAKE] begin baselineDeviceLocalBytes=%llu\n",
                        static_cast<unsigned long long>(baselineDeviceLocalBytes));
            std::fflush(stdout);
            DUCT_TRY(bake->Request({.world = &sceneWorld,
                                    .document = bakeDocument.get(),
                                    .documentGeneration = [] { return std::uint64_t{1}; },
                                    .quality = {.cubeSize = static_cast<std::uint32_t>(ReadEnvInt(
                                                    "DUCT_REFLECTION_CUBE_SIZE", 128, 4, 256)),
                                                .sampleStages = {16, 64, 256}}}));
        }
        if (bake && !warming) {
            DUCT_TRY(bake->Poll());
            if (!finalCompletedAt &&
                bake->Status().phase == duct::editor::LightingBakePhase::Complete) {
                finalCompletedAt = std::chrono::steady_clock::now();
                std::printf("[REFLECTION_BAKE] finalReady\n");
                std::fflush(stdout);
            }
            if (!recordedFirstPreview &&
                bake->Status().preview == duct::editor::LightingPreviewValidity::Current) {
                std::printf("[REFLECTION_BAKE] firstCompletePreviewMs=%.3f\n",
                            std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - bakeStarted)
                                .count());
                recordedFirstPreview = true;
                if (ReadEnvString("DUCT_REFLECTION_CANCEL_AFTER_PREVIEW") == "on") {
                    const auto cancelledAt = std::chrono::steady_clock::now();
                    bake->Cancel();
                    DUCT_TRY(bake->Shutdown());
                    std::printf("[REFLECTION_CANCEL] ownerDrainMs=%.3f\n",
                                std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - cancelledAt)
                                    .count());
                    bake.reset();
                }
            }
        }
        const bool baking =
            bake && !warming && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
        auto preview = duct::editor::LightingPreview{};
        std::vector<duct::render_runtime::CubeCaptureView> captureViews;
        if (bake) {
            DUCT_TRY_ASSIGN(preview, bake->PreviewForFrame());
            if (bake->Capture()) {
                DUCT_TRY_ASSIGN(captureViews, bake->Capture()->NextViews());
            }
        }
        (void)platform.PollEvents();
        if (!submittedFrames.empty()) {
            device.WaitIdle();
            for (auto& submittedFrame : submittedFrames) {
                auto retired = MarkForwardGoldenFrameGpuRetired(submittedFrame);
                if (retired.IsErr()) {
                    shutdownRuntime();
                    auto shutdown = jobSystem.Shutdown();
                    (void)shutdown;
                    return retired;
                }
            }
            submittedFrames.clear();
        }

        auto runtimeFrameResult =
            BeginForwardGoldenRuntimeFrame(frameLifecycle, extent, captureViews);
        if (runtimeFrameResult.IsErr()) {
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(runtimeFrameResult).TakeError(),
                                        "Forward golden BeginForwardGoldenRuntimeFrame failed");
        }
        auto runtimeFrame = std::move(runtimeFrameResult).Unwrap();
        bool runtimeFrameBegun = false;
        auto abortRuntimeFrame = [&runtime, &runtimeFrame, &runtimeFrameBegun, &bake]() {
            if (bake && bake->Capture()) {
                auto aborted = bake->Capture()->FinishFrame(std::nullopt);
                if (aborted.IsErr())
                    duct::Fatal("RealModelLightingBake", aborted.GetError());
            }
            if (runtimeFrameBegun) {
                (void)runtime->EndFrame(runtimeFrame.serial, false);
                runtimeFrameBegun = false;
            }
            (void)runtimeFrame.lifecycle->Abort(runtimeFrame.token,
                                                duct::render::FrameAbortReason::ValidationFailed);
            (void)runtimeFrame.lifecycle->RetireFrame(runtimeFrame.serial);
            (void)runtimeFrame.lifecycle->MarkGpuFenceRetired(runtimeFrame.serial);
        };

        auto pipelineBegin = runtime->BeginFrame(runtimeFrame.snapshot, runtimeFrame.token);
        if (pipelineBegin.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(pipelineBegin).TakeError(),
                                        "Forward golden RenderRuntimeInstance::BeginFrame failed");
        }
        runtimeFrameBegun = true;

        const bool perspective = frame == 0 || frame == 7;
        const int axis = perspective ? 0 : (frame - 1) / 2;
        const bool gridVisible = perspective || frame % 2 != 0;
        const std::array planes{duct::render_overlays::GridPlane::XZ,
                                duct::render_overlays::GridPlane::XY,
                                duct::render_overlays::GridPlane::ZY};
        const std::array gridConfigs{
            duct::render_overlays::AnalyticGridViewConfig{{"forward_golden.viewport"},
                                                          {.visible = false}},
            duct::render_overlays::AnalyticGridViewConfig{
                {"forward_golden.side"}, {.visible = gridVisible, .plane = planes[axis]}}};
        auto configured = grid->SetConfigs(gridConfigs);
        if (configured.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return configured;
        }
        const std::array positions{duct::math::float3{0, auxiliaryViewDistance, 0},
                                   duct::math::float3{0, 0, auxiliaryViewDistance},
                                   duct::math::float3{auxiliaryViewDistance, 0, 0}};
        const auto position = perspective ? positions[1] : positions[axis];
        const auto up =
            !perspective && axis == 0 ? duct::math::float3{0, 0, -1} : duct::math::float3{0, 1, 0};
        auto viewMatrix = duct::math::float4x4::TryLookAt(position, {}, up);
        if (viewMatrix.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return duct::Result<void>::Err(std::move(viewMatrix).TakeError());
        }
        const float aspect =
            static_cast<float>(extent.width / 2) / static_cast<float>(extent.height);
        const float verticalFov =
            2.0F * duct::math::Atan(1.0F / std::abs(fixedView.projectionMatrix.m[1][1]));
        const float halfHeight = auxiliaryViewDistance * duct::math::Tan(verticalFov * 0.5F);
        auto projection =
            perspective ? duct::math::float4x4::TryPerspective(verticalFov, aspect, 0.1F, 100.0F)
                        : duct::Result<duct::math::float4x4>::Ok(duct::math::float4x4::Ortho(
                              -halfHeight * aspect, halfHeight * aspect, -halfHeight, halfHeight,
                              -100.0F, 100.0F));
        if (projection.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return duct::Result<void>::Err(std::move(projection).TakeError());
        }
        const duct::scene::CameraView switchingView{
            .hasActiveCamera = true,
            .viewMatrix = viewMatrix.Unwrap(),
            .projectionMatrix = projection.Unwrap(),
            .viewProjectionMatrix = projection.Unwrap() * viewMatrix.Unwrap(),
            .cameraPosition = position,
        };

        std::vector<duct::render_runtime::ViewRequest> requests{
            duct::render_runtime::ViewRequest{
                .outputId = duct::render::OutputId{"forward_golden.viewport"},
                .frameKind = duct::render::FrameKind::Scene,
                .camera = duct::render_runtime::ViewExternalCamera{fixedView},
                .indirectLightingView = indirectLightingView,
                .extent = duct::render::Extent2D{.width = extent.width, .height = extent.height},
                .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
                .environmentFallback = std::nullopt,
                .objectMask = {},
            },
            duct::render_runtime::ViewRequest{
                .outputId = {"forward_golden.side"},
                .frameKind = duct::render::FrameKind::Scene,
                .camera = duct::render_runtime::ViewExternalCamera{switchingView},
                .extent = {extent.width / 2, extent.height},
                .clearColor = {0.0F, 0.0F, 0.0F, 1.0F},
            }};
        for (auto& request : requests) {
            request.reflectionPreview = preview;
            if (bake)
                request.irradianceVolume = bake->IrradianceForFrame();
        }
        for (const auto& view : captureViews)
            requests.push_back(view.request);
        auto extract =
            runtime->Extract(runtimeFrame.snapshot, runtimeFrame.frameContext, std::move(requests));
        if (extract.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(extract).TakeError(),
                                        "Forward golden RenderRuntimeInstance::Extract failed");
        }

        const auto visibleRenderableCount = CountForwardVisibleRenderableEntities(world);
        if (visibleRenderableCount != expectedVisibleEntities) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(
                ErrorCode::InvalidData,
                "Forward golden expected " + std::to_string(expectedVisibleEntities) +
                    " visible renderable(s), got " + std::to_string(visibleRenderableCount),
                duct::ErrorSubsystem::Rendering);
        }

        auto rollbackToken = device.IssueCompletedRetirementToken(
            duct::rhi::GpuQueueClass::Graphics, "forward_golden_physicalization_rollback");
        if (rollbackToken.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(
                std::move(rollbackToken).TakeError(),
                "Forward golden physicalization rollback token creation failed");
        }

        auto beginRhiFrame = duct::tests::rendering::BeginPresentationFrame(device, primaryTarget);
        if (beginRhiFrame.IsErr()) {
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(beginRhiFrame).TakeError(),
                                        "Forward golden BeginPresentationFrame failed");
        }
        auto active = std::move(beginRhiFrame).Unwrap();

        std::optional<duct::frame_graph::Physicalization> physicalization;
        auto abortRhiAndRuntimeFrame = [&device, &active, &abortRuntimeFrame, &runtime,
                                        &rollbackToken, &physicalization]() {
            if (physicalization.has_value() && !physicalization->IsEmpty()) {
                (void)runtime->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
                physicalization.reset();
            }
            (void)device.AbortPresentationBatch(std::move(active.batch));
            abortRuntimeFrame();
        };

        auto commandListResult = device.BeginCommandList();
        if (commandListResult.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(commandListResult).TakeError(),
                                        "Forward golden RHIDevice::BeginCommandList failed");
        }
        auto* commandList = commandListResult.Unwrap();

        auto recordBegin = commandList->Begin();
        if (recordBegin.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(recordBegin).TakeError(),
                                        "Forward golden RHICommandList::Begin failed");
        }

        duct::frame_graph::Graph graph;
        auto graphBegin = BeginForwardGoldenFrameGraph(runtimeFrame);
        if (graphBegin.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(graphBegin).TakeError(),
                                        "Forward golden frame graph lifecycle begin failed");
        }
        duct::render_runtime::FrameGraphContext graphContext{
            .frameGraph = graph,
            .frameResource = active.frame,
            .acquiredPresentationTargets = active.acquired,
            .unavailablePresentationTargets = active.unavailable,
            .failedPresentationTargets = active.failed,
        };
        auto buildGraph = runtime->BuildFrameGraph(runtimeFrame.snapshot, runtimeFrame.frameContext,
                                                   graphContext);
        if (buildGraph.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(
                std::move(buildGraph).TakeError(),
                "Forward golden RenderRuntimeInstance::BuildFrameGraph failed");
        }

        if (bake && bake->Capture()) {
            auto readback =
                bake->Capture()->AppendCommands(graph, active.frame, rollbackToken.Unwrap());
            if (readback.IsErr()) {
                abortRhiAndRuntimeFrame();
                shutdownRuntime();
                return readback;
            }
        }
        auto presentationPass = AppendForwardGoldenPresentationPass(graph, active);
        if (presentationPass.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(presentationPass).TakeError(),
                                        "Forward golden presentation pass failed");
        }

        auto compile = graph.Compile();
        if (compile.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(compile).TakeError(),
                                        "Forward golden FrameGraph::Compile failed");
        }
        auto plan = graph.GetCompilePlan();
        if (plan.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(plan).TakeError(),
                                        "Forward golden FrameGraph::GetCompilePlan failed");
        }
        auto planValidation = baking ? duct::Result<void>::Ok()
                                     : ValidateForwardGoldenCompilePlan(plan.Unwrap().get());
        if (planValidation.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return planValidation;
        }

        auto physicalize =
            runtime->PhysicalizeFrameGraph(graph, active.frame, rollbackToken.Unwrap());
        if (physicalize.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(
                std::move(physicalize).TakeError(),
                "Forward golden RenderRuntimeInstance::PhysicalizeFrameGraph failed");
        }
        physicalization = std::move(physicalize).Unwrap();
        if (physicalization->IsEmpty()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward golden product graph returned an empty transient physicalization",
                duct::ErrorSubsystem::Rendering);
        }

        auto execute = graph.Execute(device, *commandList, *physicalization);
        if (execute.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(execute).TakeError(),
                                        "Forward golden FrameGraph::Execute failed");
        }

        auto recordEnd = commandList->End();
        if (recordEnd.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(recordEnd).TakeError(),
                                        "Forward golden RHICommandList::End failed");
        }

        auto prepareLifecycle = PrepareForwardGoldenRuntimeFrame(runtimeFrame);
        if (prepareLifecycle.IsErr()) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return prepareLifecycle;
        }

        if (bake && !bake->CanSubmitPreview(preview)) {
            abortRhiAndRuntimeFrame();
            shutdownRuntime();
            return duct::Result<void>::Err(ErrorCode::InvalidState,
                                           "Bake inputs changed before submission",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto submitRhi = device.SubmitAndPresent(std::move(active.batch), *commandList);
        if (submitRhi.IsErr()) {
            if (physicalization.has_value() && !physicalization->IsEmpty()) {
                (void)runtime->AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
                physicalization.reset();
            }
            abortRuntimeFrame();
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::PropagateError(std::move(submitRhi).TakeError(),
                                        "Forward golden RHIDevice::SubmitAndPresent failed");
        }
        auto submitOutcome = std::move(submitRhi).Unwrap();
        if (bake) {
            if (auto* tracked =
                    std::get_if<duct::rhi::SubmittedPresentationBatch>(&submitOutcome)) {
                DUCT_TRY(bake->FinishFrame(
                    active.frame,
                    duct::rhi::GpuRetirementToken{.queue = duct::rhi::GpuQueueClass::Graphics,
                                                  .progress = tracked->Progress(),
                                                  .frameSerial = active.frame.frameSerial},
                    preview));
            } else
                bake->NotifyUntrackableSubmission();
        }

        auto confirmLifecycle = ConfirmForwardGoldenRuntimeFrame(runtimeFrame);
        if (confirmLifecycle.IsErr()) {
            (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                "Forward golden lifecycle confirmation failed after GPU submission");
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return confirmLifecycle;
        }
        runtimeFrameBegun = false;

        if (auto* untrackable = std::get_if<duct::rhi::UntrackableSubmission>(&submitOutcome)) {
            auto error = std::move(*untrackable).TakeError();
            (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                "Forward golden RHI submission became untrackable");
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(std::move(error));
        }

        auto submitted = std::get<duct::rhi::SubmittedPresentationBatch>(std::move(submitOutcome));
        if (physicalization.has_value() && !physicalization->IsEmpty()) {
            auto physicalizedSubmit = runtime->SubmitPhysicalizedFrame(
                active.frame, duct::rhi::GpuRetirementToken{
                                  .queue = duct::rhi::GpuQueueClass::Graphics,
                                  .progress = submitted.Progress(),
                                  .frameSerial = active.frame.frameSerial,
                              });
            if (physicalizedSubmit.IsErr()) {
                auto error = std::move(physicalizedSubmit)
                                 .TakeError()
                                 .WithContext("Forward golden SubmitPhysicalizedFrame failed");
                (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                    "Forward golden physicalized frame submit tracking failed");
                shutdownRuntime();
                auto shutdown = jobSystem.Shutdown();
                (void)shutdown;
                return duct::Result<void>::Err(std::move(error));
            }
            physicalization.reset();
        }
        auto runtimeEnd = runtime->EndFrame(runtimeFrame.serial, true);
        if (runtimeEnd.IsErr()) {
            (void)runtimeFrame.lifecycle->NotifyDeviceLost("Forward scene frame closure failed");
            shutdownRuntime();
            (void)jobSystem.Shutdown();
            return runtimeEnd;
        }
        auto targetOutcomes = std::move(submitted).TakeTargetOutcomes();
        if (targetOutcomes.size() != 1U || std::visit([](const auto& fact) { return fact.target; },
                                                      targetOutcomes.front()) != primaryTarget) {
            (void)runtimeFrame.lifecycle->NotifyDeviceLost(
                "Forward golden submission returned invalid primary-target facts");
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward golden submission returned an invalid primary-target outcome set",
                duct::ErrorSubsystem::Rendering);
        }

        auto& primaryOutcome = targetOutcomes.front();
        if (std::holds_alternative<duct::rhi::PresentedTarget>(primaryOutcome)) {
            auto presented = PresentAndRetireForwardGoldenFrame(runtimeFrame);
            if (presented.IsErr()) {
                shutdownRuntime();
                auto shutdown = jobSystem.Shutdown();
                (void)shutdown;
                return presented;
            }
        } else {
            auto retired = runtimeFrame.lifecycle->RetireFrame(runtimeFrame.serial);
            if (retired.IsErr()) {
                shutdownRuntime();
                auto shutdown = jobSystem.Shutdown();
                (void)shutdown;
                return duct::Result<void>::Err(std::move(retired).TakeError());
            }
        }

        if (auto* presentFailed =
                std::get_if<duct::rhi::FailedPresentationTarget>(&primaryOutcome)) {
            auto error = std::move(presentFailed->failure);
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return duct::Result<void>::Err(std::move(error));
        }
        submittedFrames.push_back(std::move(runtimeFrame));
        device.WaitIdle();
        if (bake && !warming) {
            std::uint64_t local = 0;
            for (const auto& heap : device.CaptureMemoryBudget().heaps)
                if (heap.domain == duct::rhi::GpuMemoryDomain::DeviceLocal &&
                    heap.budgetSupported) {
                    budgetSupported = true;
                    local += heap.usageBytes;
                }
            peakDeviceLocalBytes = (std::max)(peakDeviceLocalBytes, local);
            bakeFrameWallMs[!captureViews.empty() ? 0
                            : baking              ? 1
                                                  : 2]
                .push_back(std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - renderStarted)
                               .count());
        }
        if (warming) {
            --warmupRemaining;
            continue;
        }
        if (!baking) {
            auto fixedCapture = ReadForwardViewportCapture(
                device, *runtime, {"forward_golden.viewport"}, {extent.width, extent.height});
            auto switchingCapture = ReadForwardViewportCapture(
                device, *runtime, {"forward_golden.side"}, {extent.width / 2, extent.height});
            if (fixedCapture.IsErr() || switchingCapture.IsErr()) {
                auto error = fixedCapture.IsErr() ? std::move(fixedCapture).TakeError()
                                                  : std::move(switchingCapture).TakeError();
                shutdownRuntime();
                (void)jobSystem.Shutdown();
                return duct::Result<void>::Err(std::move(error));
            }
            SCOPED_TRACE(frame);
            if (frame == 0) {
                fixedViewBaseline = std::move(fixedCapture).Unwrap();
                perspectiveBaseline = std::move(switchingCapture).Unwrap();
            } else {
                EXPECT_TRUE(fixedCapture.Unwrap().pixels == fixedViewBaseline.pixels)
                    << "Switching another view must not change the fixed view's shading or pixels";
                if (frame == 7) {
                    EXPECT_TRUE(switchingCapture.Unwrap().pixels == perspectiveBaseline.pixels)
                        << "Returning to Perspective must reproduce its pixels";
                } else if (gridVisible) {
                    gridVisibleCapture = std::move(switchingCapture).Unwrap();
                    EXPECT_FALSE(gridVisibleCapture.pixels == perspectiveBaseline.pixels);
                } else {
                    EXPECT_FALSE(switchingCapture.Unwrap().pixels == gridVisibleCapture.pixels)
                        << "Each axial grid must contribute visible pixels";
                }
            }
            ++frame;
        }
    }

    const auto& residency = runtime->GetFrameDiagnostics().residency.current;
    std::printf("[TEXTURE_RESIDENCY] count=%u bytes=%llu environmentBytes=%llu\n",
                residency.textureCount, static_cast<unsigned long long>(residency.textureBytes),
                static_cast<unsigned long long>(residency.environmentBytes));
    if (bake) {
        std::printf("[REFLECTION_BAKE] sampledPeakDeviceLocalBytes=%llu budgetSupported=%d\n",
                    static_cast<unsigned long long>(peakDeviceLocalBytes), budgetSupported);
        for (std::size_t phase = 0; phase < bakeFrameWallMs.size(); ++phase) {
            auto& samples = bakeFrameWallMs[phase];
            if (samples.empty())
                continue;
            std::ranges::sort(samples);
            double sum = 0;
            for (const auto value : samples)
                sum += value;
            std::printf("[REFLECTION_VIEWPORT] phase=%s count=%zu renderSubmitWallMeanMs=%.3f "
                        "p50Ms=%.3f p95Ms=%.3f p99Ms=%.3f "
                        "maxMs=%.3f includesPresentAndFenceWaits=1 excludesLdrReadbacks=1\n",
                        phase == 0   ? "capture"
                        : phase == 1 ? "filter"
                                     : "settled",
                        samples.size(), sum / samples.size(), samples[(samples.size() - 1) / 2],
                        samples[(samples.size() - 1) * 95 / 100],
                        samples[(samples.size() - 1) * 99 / 100], samples.back());
        }
        const auto directory = ReadEnvString("DUCT_REFLECTION_ASSET_DIR");
        if (!directory.empty()) {
            const auto probes = bake->CompleteResources();
            for (std::size_t i = 0; i < probes.size(); ++i) {
                DUCT_TRY_ASSIGN(auto bytes,
                                duct::resource::WriteReflectionProbeToBytes(
                                    duct::resource::ReflectionProbeResource{probes[i]}));
                DUCT_TRY(duct::tests::rendering::detail::WriteEvidenceBytes(
                    directory, "reflection_" + std::to_string(i) + ".ductreflection", bytes));
            }
        }
    }
    if (bake)
        std::printf(
            "[REFLECTION_BAKE] finalCompleteMs=%.3f samples=%u\n",
            std::chrono::duration<double, std::milli>(*finalCompletedAt - bakeStarted).count(),
            bake->Status().samples);
    device.WaitIdle();
    auto capture = ReadForwardViewportCapture(device, *runtime, {"forward_golden.viewport"},
                                              {extent.width, extent.height});
    if (capture.IsErr()) {
        shutdownRuntime();
        auto shutdown = jobSystem.Shutdown();
        (void)shutdown;
        return duct::PropagateError(std::move(capture).TakeError(),
                                    "Forward golden viewport capture failed");
    }
    auto sideCapture = ReadForwardViewportCapture(device, *runtime, {"forward_golden.side"},
                                                  {extent.width / 2, extent.height});
    if (sideCapture.IsErr()) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return duct::PropagateError(std::move(sideCapture).TakeError(),
                                    "Forward second view capture failed");
    }
    const auto& first = capture.Unwrap();
    const auto& second = sideCapture.Unwrap();
    bool differentPixels = false;
    for (std::size_t y = 0; y < second.height && !differentPixels; ++y) {
        for (std::size_t x = 0; x < second.width && !differentPixels; ++x) {
            const auto firstOffset = (y * first.width + x) * kRealModelCaptureBytesPerPixel;
            const auto secondOffset = (y * second.width + x) * kRealModelCaptureBytesPerPixel;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                differentPixels |=
                    first.pixels[firstOffset + channel] != second.pixels[secondOffset + channel];
            }
        }
    }
    if (!differentPixels) {
        shutdownRuntime();
        (void)jobSystem.Shutdown();
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward dual-view readback has identical RGB pixels",
                                       duct::ErrorSubsystem::Rendering);
    }
    capturedImage = std::move(capture).Unwrap();
    for (auto& submittedFrame : submittedFrames) {
        auto retired = MarkForwardGoldenFrameGpuRetired(submittedFrame);
        if (retired.IsErr()) {
            shutdownRuntime();
            auto shutdown = jobSystem.Shutdown();
            (void)shutdown;
            return retired;
        }
    }

    shutdownRuntime();
    auto jobShutdown = jobSystem.Shutdown();
    if (jobShutdown.IsErr()) {
        return duct::PropagateError(std::move(jobShutdown).TakeError(),
                                    "Forward golden JobSystem::Shutdown failed");
    }
    return duct::Result<void>::Ok();
}

void PrintUploadSubmissionDiagnostics(const duct::gpu_runtime::Runtime& gpuRuntime) {
    const auto diagnostics = gpuRuntime.CaptureUploadSubmissionDiagnostics();
    std::printf("[UPLOAD_DIAGNOSTICS] directWrites=%llu directWriteBytes=%llu stagingCopies=%llu "
                "stagingBytes=%llu blockingSubmissions=%llu blockingSubmissionNs=%llu "
                "maxCopiesPerSubmission=%llu\n",
                static_cast<unsigned long long>(diagnostics.directWriteOperationCount),
                static_cast<unsigned long long>(diagnostics.directWriteBytes),
                static_cast<unsigned long long>(diagnostics.stagingCopyOperationCount),
                static_cast<unsigned long long>(diagnostics.stagingCopyBytes),
                static_cast<unsigned long long>(diagnostics.blockingSubmissionCount),
                static_cast<unsigned long long>(diagnostics.blockingSubmissionNanoseconds),
                static_cast<unsigned long long>(diagnostics.maxCopyOperationsPerSubmission));
}

// ── Test: render a real imported model ─────────────────────────────

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
constexpr int kComparisonFovYDegrees = 60;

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

[[nodiscard, maybe_unused]] auto FindCalibrationSurface(const duct::resource::MeshResource& mesh,
                                                        duct::math::float3 center,
                                                        duct::math::Ray ray)
    -> std::optional<CalibrationSurface> {
    const auto vertices = mesh.GetVertices();
    const auto indices = mesh.GetIndices();
    std::optional<CalibrationSurface> nearest;
    float distance = (std::numeric_limits<float>::max)();
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const duct::math::Triangle triangle{vertices[indices[i]].position - center,
                                            vertices[indices[i + 1]].position - center,
                                            vertices[indices[i + 2]].position - center};
        float t, u, v;
        if (!duct::math::IntersectRayTriangle(ray, triangle, t, u, v) || t >= distance)
            continue;
        auto normal = duct::math::Normalize(
            duct::math::Cross(triangle.v1 - triangle.v0, triangle.v2 - triangle.v0));
        if (duct::math::Dot(normal, ray.direction) > 0.0F)
            normal = -normal;
        nearest = CalibrationSurface{ray.origin + t * ray.direction, normal};
        distance = t;
    }
    return nearest;
}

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

// GTest fatal assertions stay in a void recording body; both callers receive the owned image.
// A failure retains its original assertion and prevents either comparison or PNG publication.
auto RenderImportedModelImage(duct::platform::Platform& platform, duct::platform::Window& window,
                              duct::rhi::Device& device,
                              duct::rhi::PresentationTargetHandle primaryTarget,
                              duct::gpu_runtime::Runtime& gpuRuntime,
                              const duct::tests::rendering::GltfSample& sample,
                              duct::tests::rendering::GpuFailureEvidence* failureEvidence,
                              const RealModelImageSettings& settings)
    -> duct::Result<RealModelCaptureImage> {
    RealModelCaptureImage forwardCapture;
    const auto render = [&] {
        auto tempDirResult = duct::tests::TempDir::Create("gpu_real_model_e2e");
        ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
        auto tempDir = std::move(tempDirResult).Unwrap();
        const auto modelPath = sample.ModelPath(DUCT_GLTF_SAMPLE_ASSETS_DIR);
        auto sourceBytesResult = ReadBinaryFileBytes(modelPath);
        ASSERT_TRUE(sourceBytesResult.IsOk()) << sourceBytesResult.GetError().Message();
        auto sourceBytes = std::move(sourceBytesResult).Unwrap();
        const auto sourceContentHash =
            duct::core::Sha256(std::span<const std::byte>{sourceBytes.data(), sourceBytes.size()});

        auto copyResult = duct::tests::rendering::CopyGltfSample(
            sample, DUCT_GLTF_SAMPLE_ASSETS_DIR, tempDir.Path());
        ASSERT_TRUE(copyResult.IsOk()) << copyResult.GetError().Message();
        const auto sourcePath = copyResult.Unwrap();

        std::printf("[TEST] Importing real model: %s\n", sourcePath.string().c_str());

        // 1. Import the glTF in-process through the asset importer core.
        auto importResult = duct::asset_importer::ImportMesh(sourcePath);
        ASSERT_TRUE(importResult.IsOk()) << importResult.GetError().Message();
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

        duct::core::AssetId meshAssetId;
        duct::resource::AssetManifest manifest;
        duct::asset_importer::SidecarOutputResult sidecarData;
        // 2. Build the importer outputs exactly as the CLI does: mesh sidecar, texture/material
        // sidecars, then an asset manifest that runtime resource resolution can mount.
        auto meshOutputPath = sourcePath;
        meshOutputPath.replace_extension(".ductmesh");

        auto writeResult = duct::resource::WriteMeshToBytes(importData.mesh);
        ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();
        WriteBinaryFile(meshOutputPath, std::move(writeResult).Unwrap());

        auto assetDatabaseResult = duct::asset_database::CreateDatabase(tempDir.Path());
        ASSERT_TRUE(assetDatabaseResult.IsOk()) << assetDatabaseResult.GetError().Message();
        auto assetDatabase = std::move(assetDatabaseResult).Unwrap();

        auto meshAssetIdResult = assetDatabase.PrepareAsset(
            sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName()),
            meshOutputPath);
        ASSERT_TRUE(meshAssetIdResult.IsOk()) << meshAssetIdResult.GetError().Message();
        meshAssetId = meshAssetIdResult.Unwrap();

        duct::jobs::JobSystem importJobs;
        ASSERT_TRUE(importJobs.Initialize({}).IsOk());
        auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
            importData, sourcePath, meshOutputPath, sourceContentHash,
            duct::asset_importer::BuildImporterProfile(
                duct::asset_importer::kDefaultImporterProfile),
            assetDatabase, {}, &importJobs);
        auto stoppedImportJobs = importJobs.Shutdown();
        ASSERT_TRUE(stoppedImportJobs.IsOk()) << duct::FormatError(stoppedImportJobs.GetError());
        ASSERT_TRUE(sidecarResult.IsOk()) << sidecarResult.GetError().Message();
        sidecarData = std::move(sidecarResult).Unwrap();

        for (const auto& warning : sidecarData.warnings) {
            std::printf("[INFO] Sidecar warning: %s\n", warning.c_str());
        }
        for (const auto& plan : sidecarData.plans) {
            WriteBinaryFile(plan.finalPath, *plan.bytes);
        }

        auto meshArtifactResult = assetDatabase.RecordArtifact(
            meshAssetId, sourceContentHash,
            duct::asset_importer::BuildImporterProfile(
                duct::asset_importer::kDefaultImporterProfile),
            std::string(duct::asset_importer::kImporterPlatform), "ductmesh.v3", meshOutputPath);
        ASSERT_TRUE(meshArtifactResult.IsOk()) << meshArtifactResult.GetError().Message();
        const auto meshArtifactId = std::move(meshArtifactResult).Unwrap();

        const auto manifestPath = duct::asset_importer::MakeManifestOutputPath(meshOutputPath);
        auto manifestResult = duct::asset_importer::BuildImportManifest(
            meshAssetId, meshArtifactId, sidecarData.assetInfos, meshOutputPath, manifestPath);
        ASSERT_TRUE(manifestResult.IsOk()) << manifestResult.GetError().Message();
        manifest = std::move(manifestResult).Unwrap();

        const auto* materialInfo = FindProducedAssetInfo(
            sidecarData.assetInfos, duct::resource::asset_kind_ids::kMaterial, 0);
        ASSERT_NE(materialInfo, nullptr);

        duct::io::VFS vfs;
        duct::io::MountDesc mount;
        mount.virtualRoot = "/sample";
        mount.physicalRoot = tempDir.Path();
        auto mountResult = vfs.Mount(mount);
        ASSERT_TRUE(mountResult.IsOk()) << mountResult.GetError().Message();

        duct::resource::AssetRegistry assetRegistry;
        auto engineResourceRootResult = ResolveEngineResourceRootForRealModelTest();
        ASSERT_TRUE(engineResourceRootResult.IsOk())
            << engineResourceRootResult.GetError().Message();
        auto engineMountResult = duct::app::InitializeEngineResources(
            assetRegistry, vfs, engineResourceRootResult.Unwrap());
        ASSERT_TRUE(engineMountResult.IsOk()) << engineMountResult.GetError().Message();

        duct::resource::Registry registry(vfs);
        duct::resource::ManifestMountDesc manifestMount;
        manifestMount.virtualRoot = "/sample";
        auto manifestMountResult =
            duct::resource::MountAssetManifest(manifest, assetRegistry, manifestMount);
        ASSERT_TRUE(manifestMountResult.IsOk()) << manifestMountResult.GetError().Message();
        auto mountedManifest = std::move(manifestMountResult).Unwrap();
        EXPECT_TRUE(mountedManifest.rootMeshAssetId == meshAssetId);
        EXPECT_EQ(mountedManifest.assets.size(), manifest.assets.size());

        auto loadResult =
            LoadRegisteredAsset<duct::resource::MeshResource>(assetRegistry, registry, meshAssetId);
        ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
        auto handle = std::move(loadResult).Unwrap();

        auto getResult = registry.Get<duct::resource::MeshResource>(handle);
        ASSERT_TRUE(getResult.IsOk());
        auto& loadedMesh = std::move(getResult).Unwrap().get();

        auto environmentLoad = LoadRegisteredAsset<duct::resource::EnvironmentResource>(
            assetRegistry, registry, duct::scene_renderer::kDefaultEnvironmentAssetId);
        ASSERT_TRUE(environmentLoad.IsOk()) << environmentLoad.GetError().Message();
        auto environmentGet =
            registry.Get<duct::resource::EnvironmentResource>(environmentLoad.Unwrap());
        ASSERT_TRUE(environmentGet.IsOk()) << environmentGet.GetError().Message();
        const auto& environmentResource = environmentGet.Unwrap().get();
        EXPECT_GT(environmentResource.GetPrefilterMipLevels(), 1U);
        EXPECT_GT(environmentResource.GetMaxPrefilterLod(), 0.0F);

        auto brdfLutLoad = LoadRegisteredAsset<duct::resource::TextureResource>(
            assetRegistry, registry, duct::scene_renderer::kBrdfLutAssetId);
        ASSERT_TRUE(brdfLutLoad.IsOk()) << brdfLutLoad.GetError().Message();
        auto brdfLutGet = registry.Get<duct::resource::TextureResource>(brdfLutLoad.Unwrap());
        ASSERT_TRUE(brdfLutGet.IsOk()) << brdfLutGet.GetError().Message();
        const auto& brdfLut = brdfLutGet.Unwrap().get();
        EXPECT_EQ(brdfLut.GetWidth(), 256U);
        EXPECT_EQ(brdfLut.GetHeight(), 256U);
        EXPECT_EQ(brdfLut.GetFormat(), duct::resource::TextureFormat::R16G16_SFloat);

        for (const auto& info : sidecarData.assetInfos) {
            if (info.kind == duct::resource::asset_kind_ids::kMaterial) {
                auto loaded = LoadRegisteredAsset<duct::resource::MaterialResource>(
                    assetRegistry, registry, info.assetId);
                ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
                auto material = registry.Get<duct::resource::MaterialResource>(loaded.Unwrap());
                ASSERT_TRUE(material.IsOk()) << material.GetError().Message();
                std::printf("[INFO] Material slot %u: alphaMode=%u cutoff=%.3f doubleSided=%u\n",
                            info.slot,
                            static_cast<unsigned>(material.Unwrap().get().GetAlphaMode()),
                            static_cast<double>(material.Unwrap().get().GetAlphaCutoff()),
                            static_cast<unsigned>(material.Unwrap().get().IsDoubleSided()));
            } else {
                auto loaded = LoadRegisteredAsset<duct::resource::TextureResource>(
                    assetRegistry, registry, info.assetId);
                ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
            }
        }

        auto materialLoad = LoadRegisteredAsset<duct::resource::MaterialResource>(
            assetRegistry, registry, materialInfo->assetId);
        ASSERT_TRUE(materialLoad.IsOk()) << materialLoad.GetError().Message();
        auto materialHandle = std::move(materialLoad).Unwrap();
        auto materialGet = registry.Get<duct::resource::MaterialResource>(materialHandle);
        ASSERT_TRUE(materialGet.IsOk()) << materialGet.GetError().Message();

        // Round-trip preserves geometry exactly.
        EXPECT_EQ(loadedMesh.GetVertexCount(), importedVerts);
        EXPECT_EQ(loadedMesh.GetIndexCount(), importedIndices);
        EXPECT_EQ(loadedMesh.GetSubMeshes().size(), importData.mesh.GetSubMeshes().size());

        const auto& bounds = loadedMesh.GetBoundingBox();
        const auto boundsCenter = duct::math::Center(bounds);
        const auto boundsRadius = (std::max)(duct::math::Length(duct::math::Extents(bounds)), 0.5F);
        const float auxiliaryViewDistance = boundsRadius * 3.25F;
        auto cameraDistance = auxiliaryViewDistance;
        duct::math::float3 cameraPosition{0, 0, cameraDistance};
        duct::math::float3 cameraTarget{};
        auto cameraRotation = duct::math::Quat::Identity();
        auto cameraFovY = duct::camera::CameraComponent{}.fovY;
        float cameraNear = 0.1F;
        float cameraFar = (std::max)(100.0F, cameraDistance + boundsRadius * 8.0F);
        if (settings.camera.has_value()) {
            const auto& camera = *settings.camera;
            const auto fit = duct::editor::FrameCameraBounds(bounds, camera.forward, camera.fovY,
                                                             camera.fovY, 1e-3F);
            cameraDistance = camera.distance.value_or(fit.distance * 1.05F);
            cameraTarget = camera.target;
            cameraPosition = cameraTarget - camera.forward * cameraDistance;
            auto rotation = duct::math::TryLookRotation(-camera.forward);
            ASSERT_TRUE(rotation.IsOk()) << rotation.GetError().Message();
            cameraRotation = rotation.Unwrap();
            cameraFovY = camera.fovY;
            cameraNear = (std::max)(fit.radius * 0.001F, 0.0001F);
            cameraFar = cameraDistance + fit.radius * 4.0F;
        }
        if (settings.editorClipPlanes) {
            cameraNear = 0.1F;
            cameraFar = 1000.0F;
        }
        std::printf("[INFO] Mesh bounds: min(%.3f, %.3f, %.3f) max(%.3f, %.3f, %.3f), "
                    "center(%.3f, %.3f, %.3f), radius %.3f, cameraZ %.3f\n",
                    static_cast<double>(bounds.min.x), static_cast<double>(bounds.min.y),
                    static_cast<double>(bounds.min.z), static_cast<double>(bounds.max.x),
                    static_cast<double>(bounds.max.y), static_cast<double>(bounds.max.z),
                    static_cast<double>(boundsCenter.x), static_cast<double>(boundsCenter.y),
                    static_cast<double>(boundsCenter.z), static_cast<double>(boundsRadius),
                    static_cast<double>(cameraDistance));

        duct::ecs::World world;
        const bool night = settings.calibration.has_value();
        std::optional<CalibrationSurface> pointSurface, spotSurface;
        std::optional<CalibrationSurface> pointTwoMeters, spotReceiver;

        auto renderableEntity = world.CreateEntity();
        {
            duct::scene::Transform transform;
            transform.position = -boundsCenter;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::Transform>(renderableEntity, transform).IsOk());
            duct::scene::TransformDirty dirty{true};
            EXPECT_TRUE(
                world.AddComponent<duct::scene::TransformDirty>(renderableEntity, dirty).IsOk());
            duct::scene::LocalToWorld ltw;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::LocalToWorld>(renderableEntity, ltw).IsOk());

            duct::scene::MeshRenderer meshRenderer;
            meshRenderer.meshRef.assetId = meshAssetId;
            auto materials = duct::tests::rendering::SelectMeshMaterials(
                importData.materialSlotCount, sidecarData.assetInfos);
            ASSERT_TRUE(materials.IsOk()) << materials.GetError().Message();
            for (const auto& id : materials.Unwrap()) {
                meshRenderer.materials.push_back(
                    duct::resource::Ref<duct::resource::MaterialResource>{.assetId = id});
            }
            meshRenderer.visible = true;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::MeshRenderer>(renderableEntity, meshRenderer)
                    .IsOk());
        }
        duct::tests::scene::QueueTransformDirty(world, renderableEntity);

        auto cameraEntity = world.CreateEntity();
        {
            duct::scene::Transform camTransform;
            camTransform.position = cameraPosition;
            camTransform.rotation = cameraRotation;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::Transform>(cameraEntity, camTransform).IsOk());
            duct::scene::TransformDirty camDirty{true};
            EXPECT_TRUE(
                world.AddComponent<duct::scene::TransformDirty>(cameraEntity, camDirty).IsOk());
            duct::scene::LocalToWorld camLtw;
            EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(cameraEntity, camLtw).IsOk());

            duct::camera::CameraComponent cameraComp;
            cameraComp.active = true;
            cameraComp.fovY = cameraFovY;
            cameraComp.nearPlane = cameraNear;
            cameraComp.farPlane = cameraFar;
            EXPECT_TRUE(
                world.AddComponent<duct::camera::CameraComponent>(cameraEntity, cameraComp).IsOk());
        }
        duct::tests::scene::QueueTransformDirty(world, cameraEntity);

        auto lightEntity = world.CreateEntity();
        {
            duct::scene::DirectionalLight light;
            duct::scene::LocalToWorld lightPose;
            lightPose.rotation =
                duct::math::TryFromToRotation({0, 0, -1}, {0.35F, 0.8F, 0.45F}).Unwrap();
            EXPECT_TRUE(
                world.AddComponent<duct::scene::LocalToWorld>(lightEntity, lightPose).IsOk());
            light.castsShadow = settings.shadows;
            light.shadowDepthBias = settings.shadowDepthBias;
            light.shadowNormalOffset = settings.shadowNormalOffset;
            light.intensity = night ? 0.0F : 4.0F;
            light.ambientStrength = 0.12F;
            EXPECT_TRUE(
                world.AddComponent<duct::scene::DirectionalLight>(lightEntity, light).IsOk());
        }

        auto environmentEntity = world.CreateEntity();
        if (!night) {
            duct::scene::EnvironmentComponent environment;
            environment.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
            environment.isActive = true;
            EXPECT_TRUE(
                world
                    .AddComponent<duct::scene::EnvironmentComponent>(environmentEntity, environment)
                    .IsOk());
        }

        if (night) {
            using namespace duct::math;
            const auto wallRay = Normalize(float3{-1, -0.04F, 0.54F});
            // Start in the aisle, beyond the back of the trim immediately in front of this camera.
            pointSurface = FindCalibrationSurface(loadedMesh, boundsCenter,
                                                  {cameraPosition + 0.2F * wallRay, wallRay});
            spotSurface =
                FindCalibrationSurface(loadedMesh, boundsCenter, {{4.2F, -3.7F, 3.25F}, {0, 1, 0}});
            ASSERT_TRUE(pointSurface.has_value());
            ASSERT_TRUE(spotSurface.has_value());
            const auto makeLight = [&](const CalibrationSurface& surface, float offset) {
                auto entity = world.CreateEntity();
                EXPECT_TRUE(
                    world
                        .AddComponent<duct::scene::SceneId>(
                            entity, duct::scene::SceneId{duct::core::GenerateSceneEntityIdV4()})
                        .IsOk());
                duct::scene::Transform pose;
                pose.position = surface.position + offset * surface.inwardNormal;
                pose.rotation = TryFromToRotation({0, 0, 1}, surface.inwardNormal).Unwrap();
                EXPECT_TRUE(world.AddComponent<duct::scene::Transform>(entity, pose).IsOk());
                EXPECT_TRUE(world
                                .AddComponent<duct::scene::TransformDirty>(
                                    entity, duct::scene::TransformDirty{true})
                                .IsOk());
                EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(entity).IsOk());
                duct::tests::scene::QueueTransformDirty(world, entity);
                return entity;
            };
            const auto& params = *settings.calibration;
            const auto alongWall = Normalize(Cross(pointSurface->inwardNormal, float3{0, 1, 0}));
            const auto twoMeterTarget =
                pointSurface->position -
                std::sqrt(4.0F - params.pointOffset * params.pointOffset) * alongWall;
            pointTwoMeters = FindCalibrationSurface(
                loadedMesh, boundsCenter,
                {twoMeterTarget + 0.15F * pointSurface->inwardNormal, -pointSurface->inwardNormal});
            ASSERT_TRUE(pointTwoMeters.has_value());
            EXPECT_NEAR(
                Length(pointTwoMeters->position -
                       (pointSurface->position + params.pointOffset * pointSurface->inwardNormal)),
                2.0F, 0.025F);
            const auto point = makeLight(*pointSurface, params.pointOffset);
            const auto spot = makeLight(*spotSurface, 0.1F);
            spotReceiver =
                FindCalibrationSurface(loadedMesh, boundsCenter,
                                       {spotSurface->position + 0.1F * spotSurface->inwardNormal,
                                        spotSurface->inwardNormal});
            ASSERT_TRUE(spotReceiver.has_value());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::PointLight>(
                                point, duct::scene::PointLight{.color = {1, 1, 1},
                                                               .intensity = params.candela,
                                                               .range = 5.0F,
                                                               .enabled = params.candela != 0.0F})
                            .IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::SpotLight>(
                                spot, duct::scene::SpotLight{.color = {1, 1, 1},
                                                             .intensity = params.candela,
                                                             .range = 5.0F,
                                                             .innerHalfAngle = kPi / 9,
                                                             .outerHalfAngle = kPi / 6,
                                                             .enabled = params.candela != 0.0F})
                            .IsOk());
        }

        if (settings.bakeReflections || settings.bakeIrradiance) {
            for (auto entity : {renderableEntity, lightEntity, environmentEntity})
                ASSERT_TRUE(
                    world
                        .AddComponent<duct::scene::SceneId>(
                            entity, duct::scene::SceneId{duct::core::GenerateSceneEntityIdV4()})
                        .IsOk());
            duct::scene::Transform lightTransform;
            lightTransform.rotation =
                world.TryGetComponent<duct::scene::LocalToWorld>(lightEntity)->rotation;
            ASSERT_TRUE(
                world.AddComponent<duct::scene::Transform>(lightEntity, lightTransform).IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::TransformDirty>(
                                lightEntity, duct::scene::TransformDirty{true})
                            .IsOk());
            ASSERT_TRUE(world.AddComponent<duct::scene::Transform>(environmentEntity).IsOk());
            ASSERT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(environmentEntity).IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::TransformDirty>(
                                environmentEntity, duct::scene::TransformDirty{true})
                            .IsOk());
            duct::scene::World author(world);
            ASSERT_TRUE(author.RebuildIndices().IsOk());
            const duct::math::float3 centers[]{{0, -3.4F, 4.5F}, {0, .1F, 0}};
            const duct::math::float3 sizes[]{{22, 4.8F, 4}, {22, 11.8F, 4.8F}};
            const duct::math::float3 captures[]{{0, -4.2F, 3.7F}, {0, -3, 0}};
            for (std::size_t i = 0; i < (settings.bakeReflections ? 2U : 0U); ++i) {
                auto entity = author.CreateEntity();
                ASSERT_TRUE(entity.IsOk());
                ASSERT_TRUE(
                    author
                        .SetTransform(entity.Unwrap(), {.position = centers[i], .scale = sizes[i]})
                        .IsOk());
                ASSERT_TRUE(
                    world
                        .AddComponent<duct::scene::ReflectionProbe>(
                            entity.Unwrap(),
                            duct::scene::ReflectionProbe{.captureOffset = captures[i] - centers[i],
                                                         .blendDistance = i == 0 ? .7F : 1.F})
                        .IsOk());
            }
        }
        if (settings.bakeIrradiance) {
            duct::scene::World author(world);
            ASSERT_TRUE(author.RebuildIndices().IsOk());
            const auto entity = author.CreateEntity().Unwrap();
            ASSERT_TRUE(
                author.SetTransform(entity, {.position = {0, 0, 0}, .scale = {30, 16, 18}}).IsOk());
            ASSERT_TRUE(world
                            .AddComponent<duct::scene::IrradianceVolume>(
                                entity, duct::scene::IrradianceVolume{.spacing = 8})
                            .IsOk());
        }
        // Resolve transforms and camera view.
        duct::scene::ComputeWorldTransforms cwt(world);
        cwt.OnUpdate();
        world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0f / 9.0f});
        duct::camera::CameraSystem camSys(world);
        camSys.OnUpdate();
        duct::scene_renderer::RenderCameraSystem renderCamSys(world);
        renderCamSys.OnUpdate();
        duct::scene_renderer::RenderLightingSystem renderLightingSys(world);
        renderLightingSys.OnUpdate();
        duct::scene_renderer::RenderEnvironmentSystem renderEnvironmentSys(world);
        renderEnvironmentSys.OnUpdate();
        auto environmentDataResult =
            world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
        ASSERT_TRUE(environmentDataResult.IsOk()) << environmentDataResult.GetError().Message();
        const auto& environmentData = environmentDataResult.Unwrap().get();
        if (!night) {
            auto environmentStatusResult = ValidateRealModelEnvironmentData(environmentData);
            ASSERT_TRUE(environmentStatusResult.IsOk())
                << environmentStatusResult.GetError().Message();
        }

        ASSERT_NE(failureEvidence, nullptr);
        auto captureStarted = failureEvidence->MarkCaptureStarted();
        ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
        auto forwardRuntimeResult = RenderForwardRealModelGoldenFrames(
            platform, window, device, primaryTarget, gpuRuntime, vfs, assetRegistry, registry,
            world, cwt, camSys, 1, (std::max)(cameraDistance, auxiliaryViewDistance),
            forwardCapture, settings.extent, settings.indirectLightingView,
            settings.bakeReflections || settings.bakeIrradiance, night);
        ASSERT_TRUE(forwardRuntimeResult.IsOk()) << forwardRuntimeResult.GetError().Message();
        PrintUploadSubmissionDiagnostics(gpuRuntime);
        const auto uploadDiagnostics = gpuRuntime.CaptureUploadSubmissionDiagnostics();
        if (!settings.bakeReflections && !settings.bakeIrradiance) {
            EXPECT_EQ(uploadDiagnostics.blockingSubmissionCount, 1U)
                << "real-model startup uploads must remain one explicit blocking batch";
            EXPECT_GT(uploadDiagnostics.stagingCopyOperationCount, 1U);
            EXPECT_EQ(uploadDiagnostics.maxCopyOperationsPerSubmission,
                      uploadDiagnostics.stagingCopyOperationCount)
                << "all real-model startup copies must remain consolidated in one submission";
        } else {
            EXPECT_GT(uploadDiagnostics.blockingSubmissionCount, 1U);
        }

        std::ostringstream cameraRecord;
        cameraRecord << "{\"sample\":\"" << sample.name << "\",\"width\":" << settings.extent.width
                     << ",\"height\":" << settings.extent.height
                     << ",\"fovYRadians\":" << cameraFovY << ",\"position\":[" << cameraPosition.x
                     << ',' << cameraPosition.y << ',' << cameraPosition.z
                     << "],\"rotationQuaternion\":[" << cameraRotation.x << ',' << cameraRotation.y
                     << ',' << cameraRotation.z << ',' << cameraRotation.w << "],\"target\":["
                     << cameraTarget.x << ',' << cameraTarget.y << ',' << cameraTarget.z
                     << "],\"sourceBoundsCenter\":[" << boundsCenter.x << ',' << boundsCenter.y
                     << ',' << boundsCenter.z << "],\"near\":" << cameraNear
                     << ",\"far\":" << cameraFar
                     << ",\"shadows\":" << (settings.shadows ? "true" : "false")
                     << ",\"depthBiasTexels\":" << settings.shadowDepthBias
                     << ",\"normalOffsetTexels\":" << settings.shadowNormalOffset;
        if (night) {
            const auto writeVec = [&](std::string_view name, duct::math::float3 v) {
                cameraRecord << ",\"" << name << "\":[" << v.x << ',' << v.y << ',' << v.z << ']';
            };
            cameraRecord << ",\"case\":\"" << settings.calibration->label << '"'
                         << ",\"candela\":" << settings.calibration->candela
                         << ",\"pointOffsetMeters\":" << settings.calibration->pointOffset
                         << ",\"spotOffsetMeters\":0.1,\"rangeMeters\":5,\"exposure\":1"
                         << ",\"ambientStrength\":0.12,\"environment\":false";
            writeVec("pointSurface", pointSurface->position);
            writeVec("pointNormal", pointSurface->inwardNormal);
            writeVec("pointTwoMeters", pointTwoMeters->position);
            writeVec("spotSurface", spotSurface->position);
            writeVec("spotAxis", spotSurface->inwardNormal);
            writeVec("spotReceiver", spotReceiver->position);
        }
        cameraRecord << "}\n";
        forwardCapture.cameraRecord = cameraRecord.str();
    };
    render();
    if (::testing::Test::HasFailure()) {
        return duct::Result<RealModelCaptureImage>::Err(
            ErrorCode::InvalidData, "Real model rendering reported a test failure",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<RealModelCaptureImage>::Ok(std::move(forwardCapture));
}

#if !defined(DUCT_REAL_MODEL_COMPARISON)
void TestRenderModelGolden(duct::platform::Platform& platform, duct::platform::Window& window,
                           duct::rhi::Device& device,
                           duct::rhi::PresentationTargetHandle primaryTarget,
                           duct::gpu_runtime::Runtime& gpuRuntime,
                           const duct::tests::rendering::GltfSample& sample,
                           duct::tests::rendering::GpuFailureEvidence* failureEvidence) {
    auto rendered = RenderImportedModelImage(platform, window, device, primaryTarget, gpuRuntime,
                                             sample, failureEvidence, {});
    if (rendered.IsErr()) {
        PrintResultError("Forward golden rendering", rendered);
        return;
    }
    const auto forwardCapture = std::move(rendered).Unwrap();
    ASSERT_EQ(forwardCapture.width, kRealModelCaptureWidth);
    ASSERT_EQ(forwardCapture.height, kRealModelCaptureHeight);
    ASSERT_EQ(forwardCapture.pixels.size(), kRealModelCaptureByteCount);
    auto actualEvidence = failureEvidence->WriteRgba8Ppm(
        "actual/viewport.ppm", forwardCapture.width, forwardCapture.height, forwardCapture.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();

    const auto backend = device.GetBackend() == duct::rhi::Backend::D3D12 ? "d3d12" : "vulkan";
    const auto actualRoot = std::filesystem::path(DUCT_REAL_MODEL_ACTUAL_DIR) / backend;
    const auto filename = sample.name + ".ppm";
    const std::string header = "P6\n" + std::to_string(forwardCapture.width) + " " +
                               std::to_string(forwardCapture.height) + "\n255\n";
    std::vector<std::byte> ppm;
    const auto headerBytes = std::as_bytes(std::span{header.data(), header.size()});
    ppm.insert(ppm.end(), headerBytes.begin(), headerBytes.end());
    for (std::size_t i = 0; i < forwardCapture.pixels.size(); i += 4) {
        ppm.insert(ppm.end(), forwardCapture.pixels.begin() + i,
                   forwardCapture.pixels.begin() + i + 3);
    }
    auto writeActual =
        duct::tests::rendering::detail::WriteEvidenceBytes(actualRoot, filename, ppm);
    ASSERT_TRUE(writeActual.IsOk()) << writeActual.GetError().Message();
    const auto baseline = std::filesystem::path(DUCT_REAL_MODEL_BASELINE_DIR) / backend / filename;
    const std::string metadata = "{\"sample\":\"" + sample.name +
                                 "\",\"comparison\":\"exact-rgb-ppm\",\"baseline\":\"" +
                                 baseline.generic_string() + "\"}\n";
    auto comparison = failureEvidence->WriteText("metadata/comparison.json", metadata);
    ASSERT_TRUE(comparison.IsOk()) << comparison.GetError().Message();
    auto ready = failureEvidence->MarkEvidenceReady();
    ASSERT_TRUE(ready.IsOk()) << ready.GetError().Message();
    ASSERT_TRUE(std::filesystem::is_regular_file(baseline))
        << "Missing golden baseline: " << baseline << "; actual image: " << actualRoot / filename;
    auto expected = ReadBinaryFileBytes(baseline);
    ASSERT_TRUE(expected.IsOk()) << expected.GetError().Message();
    EXPECT_EQ(expected.Unwrap(), ppm) << "Golden image differs; actual: " << actualRoot / filename;
    auto completed = failureEvidence->MarkCompleted();
    EXPECT_TRUE(completed.IsOk()) << completed.GetError().Message();
    return;
}
#endif // !DUCT_REAL_MODEL_COMPARISON
#endif

void TestRenderImportedModel(duct::platform::Platform& platform, duct::platform::Window& window,
                             duct::rhi::Device& device,
                             duct::rhi::PresentationTargetHandle primaryTarget,
                             duct::gpu_runtime::Runtime& gpuRuntime,
                             const duct::tests::rendering::GltfSample& sample,
                             duct::tests::rendering::GpuFailureEvidence* failureEvidence) {
#if !defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
    (void)window;
    (void)failureEvidence;
#endif
    auto tempDirResult = duct::tests::TempDir::Create("gpu_real_model_e2e");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    auto tempDir = std::move(tempDirResult).Unwrap();
    const auto modelPath = sample.ModelPath(DUCT_GLTF_SAMPLE_ASSETS_DIR);
    auto sourceBytesResult = ReadBinaryFileBytes(modelPath);
    ASSERT_TRUE(sourceBytesResult.IsOk()) << sourceBytesResult.GetError().Message();
    auto sourceBytes = std::move(sourceBytesResult).Unwrap();
    const auto sourceContentHash =
        duct::core::Sha256(std::span<const std::byte>{sourceBytes.data(), sourceBytes.size()});

    auto copyResult =
        duct::tests::rendering::CopyGltfSample(sample, DUCT_GLTF_SAMPLE_ASSETS_DIR, tempDir.Path());
    ASSERT_TRUE(copyResult.IsOk()) << copyResult.GetError().Message();
    const auto sourcePath = copyResult.Unwrap();

    std::printf("[TEST] Importing real model: %s\n", sourcePath.string().c_str());

    // 1. Import the glTF in-process through the asset importer core.
    auto importResult = duct::asset_importer::ImportMesh(sourcePath);
    ASSERT_TRUE(importResult.IsOk()) << importResult.GetError().Message();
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
    auto meshOutputPath = sourcePath;
    meshOutputPath.replace_extension(".ductmesh");

    auto writeResult = duct::resource::WriteMeshToBytes(importData.mesh);
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();
    WriteBinaryFile(meshOutputPath, std::move(writeResult).Unwrap());

    auto assetDatabaseResult = duct::asset_database::CreateDatabase(tempDir.Path());
    ASSERT_TRUE(assetDatabaseResult.IsOk()) << assetDatabaseResult.GetError().Message();
    auto assetDatabase = std::move(assetDatabaseResult).Unwrap();

    auto meshAssetIdResult = assetDatabase.PrepareAsset(
        sourcePath, duct::resource::asset_kind_ids::kMesh, 0,
        std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName()),
        meshOutputPath);
    ASSERT_TRUE(meshAssetIdResult.IsOk()) << meshAssetIdResult.GetError().Message();
    const auto meshAssetId = meshAssetIdResult.Unwrap();

    auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
        importData, sourcePath, meshOutputPath, sourceContentHash,
        duct::asset_importer::BuildImporterProfile(duct::asset_importer::kDefaultImporterProfile),
        assetDatabase);
    ASSERT_TRUE(sidecarResult.IsOk()) << sidecarResult.GetError().Message();
    auto sidecarData = std::move(sidecarResult).Unwrap();

    for (const auto& warning : sidecarData.warnings) {
        std::printf("[INFO] Sidecar warning: %s\n", warning.c_str());
    }
    for (const auto& plan : sidecarData.plans) {
        WriteBinaryFile(plan.finalPath, *plan.bytes);
    }

    auto meshArtifactResult = assetDatabase.RecordArtifact(
        meshAssetId, sourceContentHash,
        std::string(duct::asset_importer::BuildImporterProfile(
            duct::asset_importer::kDefaultImporterProfile)),
        std::string(duct::asset_importer::kImporterPlatform), "ductmesh.v3", meshOutputPath);
    ASSERT_TRUE(meshArtifactResult.IsOk()) << meshArtifactResult.GetError().Message();
    const auto meshArtifactId = std::move(meshArtifactResult).Unwrap();

    const auto manifestPath = duct::asset_importer::MakeManifestOutputPath(meshOutputPath);
    auto manifestResult = duct::asset_importer::BuildImportManifest(
        meshAssetId, meshArtifactId, sidecarData.assetInfos, meshOutputPath, manifestPath);
    ASSERT_TRUE(manifestResult.IsOk()) << manifestResult.GetError().Message();
    auto manifest = std::move(manifestResult).Unwrap();

    const auto* materialInfo =
        FindProducedAssetInfo(sidecarData.assetInfos, duct::resource::asset_kind_ids::kMaterial, 0);
    const auto* albedoInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kBaseColorTexture, 0);
    const auto* normalInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kNormalTexture, 0);
    const auto* mrInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kMetallicRoughnessTexture, 0);
    const auto* emissiveInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kEmissiveTexture, 0);

    const auto* aoInfo = FindProducedAssetInfo(
        sidecarData.assetInfos, duct::resource::asset_kind_ids::kOcclusionTexture, 0);
    ASSERT_NE(aoInfo, nullptr);
    ASSERT_NE(materialInfo, nullptr);

    ASSERT_NE(albedoInfo, nullptr);
    ASSERT_NE(normalInfo, nullptr);
    ASSERT_NE(mrInfo, nullptr);
    ASSERT_NE(emissiveInfo, nullptr);

    const auto textureInfoCount = static_cast<std::size_t>(std::count_if(
        sidecarData.assetInfos.begin(), sidecarData.assetInfos.end(), [](const auto& info) {
            return info.kind == duct::resource::asset_kind_ids::kBaseColorTexture ||
                   info.kind == duct::resource::asset_kind_ids::kNormalTexture ||
                   info.kind == duct::resource::asset_kind_ids::kMetallicRoughnessTexture ||
                   info.kind == duct::resource::asset_kind_ids::kEmissiveTexture ||
                   info.kind == duct::resource::asset_kind_ids::kOcclusionTexture;
        }));
    EXPECT_EQ(textureInfoCount, 5u);
    EXPECT_EQ(manifest.dependencies.size(), 5u);

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/sample";
    mount.physicalRoot = tempDir.Path();
    auto mountResult = vfs.Mount(mount);
    ASSERT_TRUE(mountResult.IsOk()) << mountResult.GetError().Message();

    duct::resource::AssetRegistry assetRegistry;
    auto engineResourceRootResult = ResolveEngineResourceRootForRealModelTest();
    ASSERT_TRUE(engineResourceRootResult.IsOk()) << engineResourceRootResult.GetError().Message();
    auto engineMountResult =
        duct::app::InitializeEngineResources(assetRegistry, vfs, engineResourceRootResult.Unwrap());
    ASSERT_TRUE(engineMountResult.IsOk()) << engineMountResult.GetError().Message();

    duct::resource::Registry registry(vfs);
    duct::resource::ManifestMountDesc manifestMount;
    manifestMount.virtualRoot = "/sample";
    auto manifestMountResult =
        duct::resource::MountAssetManifest(manifest, assetRegistry, manifestMount);
    ASSERT_TRUE(manifestMountResult.IsOk()) << manifestMountResult.GetError().Message();
    auto mountedManifest = std::move(manifestMountResult).Unwrap();
    EXPECT_TRUE(mountedManifest.rootMeshAssetId == meshAssetId);
    EXPECT_EQ(mountedManifest.assets.size(), manifest.assets.size());

    auto loadResult =
        LoadRegisteredAsset<duct::resource::MeshResource>(assetRegistry, registry, meshAssetId);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& loadedMesh = std::move(getResult).Unwrap().get();

    auto environmentLoad = LoadRegisteredAsset<duct::resource::EnvironmentResource>(
        assetRegistry, registry, duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(environmentLoad.IsOk()) << environmentLoad.GetError().Message();
    auto environmentGet =
        registry.Get<duct::resource::EnvironmentResource>(environmentLoad.Unwrap());
    ASSERT_TRUE(environmentGet.IsOk()) << environmentGet.GetError().Message();
    const auto& environmentResource = environmentGet.Unwrap().get();
    EXPECT_GT(environmentResource.GetPrefilterMipLevels(), 1U);
    EXPECT_GT(environmentResource.GetMaxPrefilterLod(), 0.0F);

    auto brdfLutLoad = LoadRegisteredAsset<duct::resource::TextureResource>(
        assetRegistry, registry, duct::scene_renderer::kBrdfLutAssetId);
    ASSERT_TRUE(brdfLutLoad.IsOk()) << brdfLutLoad.GetError().Message();
    auto brdfLutGet = registry.Get<duct::resource::TextureResource>(brdfLutLoad.Unwrap());
    ASSERT_TRUE(brdfLutGet.IsOk()) << brdfLutGet.GetError().Message();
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
            ADD_FAILURE() << textureLoad.GetError().Message();
            return false;
        }
        auto textureGet =
            registry.Get<duct::resource::TextureResource>(std::move(textureLoad).Unwrap());
        if (textureGet.IsErr()) {
            ADD_FAILURE() << textureGet.GetError().Message();
            return false;
        }
        const auto& texture = textureGet.Unwrap().get();
        EXPECT_EQ(texture.GetFormat(), expectedFormat);
        EXPECT_GT(texture.GetWidth(), 0u);
        EXPECT_GT(texture.GetHeight(), 0u);
        EXPECT_GT(texture.GetByteSize(), 0u);
        return true;
    };

    ASSERT_TRUE(
        verifyTexture(albedoInfo, duct::resource::TextureFormat::R8G8B8A8_SRGB, "_albedo.ducttex"));
    ASSERT_TRUE(verifyTexture(emissiveInfo, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                              "_emissive.ducttex"));
    ASSERT_TRUE(verifyTexture(normalInfo, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                              "_normal.ducttex"));
    ASSERT_TRUE(verifyTexture(mrInfo, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                              "_metallic_roughness.ducttex"));
    ASSERT_TRUE(
        verifyTexture(aoInfo, duct::resource::TextureFormat::R8G8B8A8_UNorm, "_occlusion.ducttex"));

    auto materialLoad = LoadRegisteredAsset<duct::resource::MaterialResource>(
        assetRegistry, registry, materialInfo->assetId);
    ASSERT_TRUE(materialLoad.IsOk()) << materialLoad.GetError().Message();
    auto materialHandle = std::move(materialLoad).Unwrap();
    auto materialGet = registry.Get<duct::resource::MaterialResource>(materialHandle);
    ASSERT_TRUE(materialGet.IsOk()) << materialGet.GetError().Message();
    const auto& loadedMaterial = materialGet.Unwrap().get();

    EXPECT_TRUE(loadedMaterial.GetBaseColorMap().assetId == albedoInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetNormalMap().assetId == normalInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetMetallicRoughnessMap().assetId == mrInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetEmissiveMap().assetId == emissiveInfo->assetId);
    EXPECT_TRUE(loadedMaterial.GetOcclusionMap().assetId == aoInfo->assetId);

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
        auto materials = duct::tests::rendering::SelectMeshMaterials(importData.materialSlotCount,
                                                                     sidecarData.assetInfos);
        ASSERT_TRUE(materials.IsOk()) << materials.GetError().Message();
        for (const auto& id : materials.Unwrap()) {
            meshRenderer.materials.push_back(
                duct::resource::Ref<duct::resource::MaterialResource>{.assetId = id});
        }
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
        duct::scene::LocalToWorld lightPose;
        lightPose.rotation =
            duct::math::TryFromToRotation({0, 0, -1}, {0.35F, 0.8F, 0.45F}).Unwrap();
        EXPECT_TRUE(world.AddComponent<duct::scene::LocalToWorld>(lightEntity, lightPose).IsOk());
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
    world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{16.0f / 9.0f});
    duct::camera::CameraSystem camSys(world);
    camSys.OnUpdate();
    duct::scene_renderer::RenderCameraSystem renderCamSys(world);
    renderCamSys.OnUpdate();
    duct::scene_renderer::RenderLightingSystem renderLightingSys(world);
    renderLightingSys.OnUpdate();
    duct::scene_renderer::RenderEnvironmentSystem renderEnvironmentSys(world);
    renderEnvironmentSys.OnUpdate();
    auto environmentDataResult = world.GetSingleton<duct::scene_renderer::RenderEnvironmentData>();
    ASSERT_TRUE(environmentDataResult.IsOk()) << environmentDataResult.GetError().Message();
    const auto& environmentData = environmentDataResult.Unwrap().get();
    auto environmentStatusResult = ValidateRealModelEnvironmentData(environmentData);
    ASSERT_TRUE(environmentStatusResult.IsOk()) << environmentStatusResult.GetError().Message();

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
    ASSERT_NE(failureEvidence, nullptr);
    auto captureStarted = failureEvidence->MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
    RealModelCaptureImage forwardCapture;
    auto forwardRuntimeResult = RenderForwardRealModelGoldenFrames(
        platform, window, device, primaryTarget, gpuRuntime, vfs, assetRegistry, registry, world,
        cwt, camSys, 1, cameraDistance, forwardCapture);
    ASSERT_TRUE(forwardRuntimeResult.IsOk()) << forwardRuntimeResult.GetError().Message();
    PrintUploadSubmissionDiagnostics(gpuRuntime);
    const auto uploadDiagnostics = gpuRuntime.CaptureUploadSubmissionDiagnostics();
    EXPECT_EQ(uploadDiagnostics.blockingSubmissionCount, 1U)
        << "real-model startup uploads must remain one explicit blocking batch";
    EXPECT_GT(uploadDiagnostics.stagingCopyOperationCount, 1U);
    EXPECT_EQ(uploadDiagnostics.maxCopyOperationsPerSubmission,
              uploadDiagnostics.stagingCopyOperationCount)
        << "all real-model startup copies must remain consolidated in one submission";

    ASSERT_EQ(forwardCapture.width, kRealModelCaptureWidth);
    ASSERT_EQ(forwardCapture.height, kRealModelCaptureHeight);
    ASSERT_EQ(forwardCapture.pixels.size(), kRealModelCaptureByteCount);
    auto actualEvidence = failureEvidence->WriteRgba8Ppm(
        "actual/viewport.ppm", forwardCapture.width, forwardCapture.height, forwardCapture.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();

    const std::array<Rgba8Pixel, 8> borderSamples{{
        ReadRgba8Pixel(forwardCapture, 8, 8),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width / 2U, 8),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width - 9U, 8),
        ReadRgba8Pixel(forwardCapture, 8, forwardCapture.height / 2U),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width - 9U, forwardCapture.height / 2U),
        ReadRgba8Pixel(forwardCapture, 8, forwardCapture.height - 9U),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width / 2U, forwardCapture.height - 9U),
        ReadRgba8Pixel(forwardCapture, forwardCapture.width - 9U, forwardCapture.height - 9U),
    }};
    int maxBorderRange = 0;
    std::uint8_t minimumBorderAlpha = 255U;
    for (std::size_t i = 0; i < borderSamples.size(); ++i) {
        minimumBorderAlpha = (std::min)(minimumBorderAlpha, borderSamples[i].a);
        for (std::size_t j = i + 1; j < borderSamples.size(); ++j) {
            maxBorderRange =
                (std::max)(maxBorderRange, PixelDistance(borderSamples[i], borderSamples[j]));
        }
    }
    const auto centerRegionX = forwardCapture.width / 4U;
    const auto centerRegionY = forwardCapture.height / 4U;
    const auto centerAverage = AverageRegion(forwardCapture, centerRegionX, centerRegionY,
                                             forwardCapture.width / 2U, forwardCapture.height / 2U);
    const auto topBorderAverage = AverageRegion(forwardCapture, 0, 0, forwardCapture.width, 12);
    const double centerVsSkybox = AverageDistance(centerAverage, topBorderAverage);
    const double centerLuma = PixelLuma(
        ReadRgba8Pixel(forwardCapture, forwardCapture.width / 2U, forwardCapture.height / 2U));

    const std::string comparisonMetadata = "{\n"
                                           "  \"schemaVersion\": 1,\n"
                                           "  \"comparison\": \"semantic-real-model-rgba8\",\n"
                                           "  \"width\": " +
                                           std::to_string(forwardCapture.width) +
                                           ",\n"
                                           "  \"height\": " +
                                           std::to_string(forwardCapture.height) +
                                           ",\n"
                                           "  \"observed\": {\n"
                                           "    \"minimumBorderAlpha\": " +
                                           std::to_string(minimumBorderAlpha) +
                                           ",\n"
                                           "    \"maxBorderRange\": " +
                                           std::to_string(maxBorderRange) +
                                           ",\n"
                                           "    \"centerVsSkybox\": " +
                                           std::to_string(centerVsSkybox) +
                                           ",\n"
                                           "    \"centerLuma\": " +
                                           std::to_string(centerLuma) +
                                           "\n"
                                           "  },\n"
                                           "  \"thresholds\": {\n"
                                           "    \"minimumBorderAlpha\": 250,\n"
                                           "    \"minimumSkyboxBorderRange\": " +
                                           std::to_string(kMinimumSkyboxBorderRange) +
                                           ",\n"
                                           "    \"minimumHelmetCenterDelta\": " +
                                           std::to_string(kMinimumHelmetCenterDelta) +
                                           ",\n"
                                           "    \"minimumCenterLumaExclusive\": 8.0\n"
                                           "  }\n"
                                           "}\n";
    auto comparisonEvidence =
        failureEvidence->WriteText("metadata/comparison.json", comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto evidenceReady = failureEvidence->MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    EXPECT_GE(minimumBorderAlpha, 250U);
    EXPECT_GE(maxBorderRange, kMinimumSkyboxBorderRange);
    EXPECT_GE(centerVsSkybox, kMinimumHelmetCenterDelta);
    EXPECT_GT(centerLuma, 8.0);
    auto evidenceCompleted = failureEvidence->MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
    if (!::testing::Test::HasFailure()) {
        std::printf("[PASS] Forward runtime rendered imported model (%u indices)\n",
                    importedIndices);
    }
#else

    ScenePresentationRenderResources renderResources(device);
    auto renderResourcesResult =
        CreateRealModelRenderResources(device, primaryTarget, renderResources);
    ASSERT_TRUE(renderResourcesResult.IsOk()) << renderResourcesResult.GetError().Message();
    EXPECT_TRUE(renderResources.skyboxPipeline.IsValid());

    duct::render_residency::Manager residency(device, gpuRuntime,
                                              renderResources.materialBindGroupLayout,
                                              renderResources.environmentBindGroupLayout);
    auto environmentBindingResult = ResolveRealModelEnvironmentBinding(
        environmentData, assetRegistry, registry, residency, renderResources);
    ASSERT_TRUE(environmentBindingResult.IsOk()) << environmentBindingResult.GetError().Message();
    EXPECT_TRUE(renderResources.environmentBindGroup.IsValid());
    EXPECT_TRUE(renderResources.hasEnvironmentLighting);
    EXPECT_GT(renderResources.environmentMaxPrefilterLod, 0.0F);
    EXPECT_GT(renderResources.environmentPrefilterMipLevels, 1U);

    duct::scene_renderer::SceneRenderer sceneRenderer(world, registry, assetRegistry);

    auto updateResult = sceneRenderer.OnUpdate(duct::tests::rendering::ViewFromWorld(world),
                                               duct::tests::rendering::EmptyCulling());
    EXPECT_TRUE(updateResult.IsOk());

    // 5. Verify scene extraction: one render item per submesh of a real model.
    const auto& renderItems = sceneRenderer.GetRenderItemBatch().GetItems();
    EXPECT_FALSE(renderItems.empty());
    EXPECT_EQ(renderItems.size(), loadedMesh.GetSubMeshes().size());

    std::uint32_t extractedIndices = 0;
    for (const auto& item : renderItems) {
        EXPECT_TRUE(!item.resolvedMesh.IsNull());
        EXPECT_TRUE(!item.resolvedMaterial.IsNull());
        EXPECT_TRUE(item.resolvedMaterial == materialHandle);
        EXPECT_GT(item.indexCount, 0u);
        EXPECT_EQ(item.indexCount % 3u, 0u);
        extractedIndices += item.indexCount;
    }
    EXPECT_EQ(extractedIndices, importedIndices);

    auto uploadTextureEntry = [&](const duct::core::AssetId& assetId, std::string_view label,
                                  duct::render_residency::TexturePolicy policy)
        -> duct::Result<std::reference_wrapper<const duct::render_residency::TextureRecord>> {
        auto textureLoad =
            LoadRegisteredAsset<duct::resource::TextureResource>(assetRegistry, registry, assetId);
        if (textureLoad.IsErr()) {
            return duct::
                Result<std::reference_wrapper<const duct::render_residency::TextureRecord>>::Err(
                    std::move(textureLoad).TakeError().Code(),
                    std::string(label) + ": " +
                        std::string(std::move(textureLoad).TakeError().Message()),
                    duct::ErrorSubsystem::Rendering);
        }
        const auto textureHandle = textureLoad.Unwrap();
        auto textureGet = registry.Get<duct::resource::TextureResource>(textureHandle);
        if (textureGet.IsErr()) {
            return duct::
                Result<std::reference_wrapper<const duct::render_residency::TextureRecord>>::Err(
                    std::move(textureGet).TakeError().Code(),
                    std::string(label) + ": " +
                        std::string(std::move(textureGet).TakeError().Message()),
                    duct::ErrorSubsystem::Rendering);
        }
        auto textureGpuResult =
            residency.GetOrUploadTexture(textureHandle, textureGet.Unwrap(), policy);
        if (textureGpuResult.IsErr()) {
            return duct::
                Result<std::reference_wrapper<const duct::render_residency::TextureRecord>>::Err(
                    std::move(textureGpuResult).TakeError().Code(),
                    std::string(label) + ": " +
                        std::string(std::move(textureGpuResult).TakeError().Message()),
                    duct::ErrorSubsystem::Rendering);
        }
        return textureGpuResult;
    };

    auto albedoGpuResult =
        uploadTextureEntry(albedoInfo->assetId, "albedo",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::SRGB,
                           });
    ASSERT_TRUE(albedoGpuResult.IsOk()) << albedoGpuResult.GetError().Message();
    auto normalGpuResult =
        uploadTextureEntry(normalInfo->assetId, "normal",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::Normal,
                           });
    ASSERT_TRUE(normalGpuResult.IsOk()) << normalGpuResult.GetError().Message();
    auto metallicRoughnessGpuResult =
        uploadTextureEntry(mrInfo->assetId, "metallic-roughness",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::Data,
                           });
    ASSERT_TRUE(metallicRoughnessGpuResult.IsOk())
        << metallicRoughnessGpuResult.GetError().Message();
    auto emissiveGpuResult =
        uploadTextureEntry(emissiveInfo->assetId, "emissive",
                           duct::render_residency::TexturePolicy{

                               .colorSpace = duct::resource::MaterialColorSpace::SRGB,
                           });
    ASSERT_TRUE(emissiveGpuResult.IsOk()) << emissiveGpuResult.GetError().Message();

    auto occlusionGpuResult = uploadTextureEntry(
        aoInfo->assetId, "occlusion", {.colorSpace = duct::resource::MaterialColorSpace::Data});
    ASSERT_TRUE(occlusionGpuResult.IsOk()) << occlusionGpuResult.GetError().Message();

    auto drawPayloadResult = BuildRealModelDrawPayloads(
        sceneRenderer, registry, residency, materialHandle, loadedMaterial,
        albedoGpuResult.Unwrap().get(), normalGpuResult.Unwrap().get(),
        metallicRoughnessGpuResult.Unwrap().get(), emissiveGpuResult.Unwrap().get(),
        occlusionGpuResult.Unwrap().get());
    ASSERT_TRUE(drawPayloadResult.IsOk()) << drawPayloadResult.GetError().Message();
    auto drawPayloads = std::move(drawPayloadResult).Unwrap();
    EXPECT_EQ(drawPayloads.size(), loadedMesh.GetSubMeshes().size());
    EXPECT_GE(residency.Metrics().current.materialCount, 1u);
    EXPECT_GT(residency.Metrics().current.materialBytes, 0u);
    EXPECT_GE(residency.Metrics().current.textureCount, 6u);
    EXPECT_GT(residency.Metrics().current.textureBytes, 0u);

    std::uint32_t drawnIndices = 0;
    for (const auto& cmd : drawPayloads) {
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
    EXPECT_EQ(drawnIndices, importedIndices);

    // 6. Metrics agree with scene extraction and report no hard errors.
    const auto& metrics = sceneRenderer.GetFrameMetrics();
    EXPECT_TRUE(metrics.hasActiveCamera);
    EXPECT_EQ(metrics.generatedRenderItemCount, drawPayloads.size());
    EXPECT_EQ(metrics.visibleEntityCount, 1u);
    EXPECT_EQ(metrics.culledEntityCount, 0u);
    EXPECT_EQ(metrics.hardResourceErrorCount, 0u);
    EXPECT_GE(residency.Metrics().current.materialCount, 1u);
    EXPECT_GT(residency.Metrics().current.materialBytes, 0u);

    auto materialRecord = residency.GetOrUploadMaterial(
        materialHandle, loadedMaterial, albedoGpuResult.Unwrap().get(),
        normalGpuResult.Unwrap().get(), metallicRoughnessGpuResult.Unwrap().get(),
        emissiveGpuResult.Unwrap().get(), occlusionGpuResult.Unwrap().get());
    ASSERT_TRUE(materialRecord.IsOk()) << materialRecord.GetError().Message();
    auto lowRoughnessOverrideResult = CreateRealModelMaterialOverride(
        device, gpuRuntime, renderResources.materialBindGroupLayout, loadedMaterial,
        albedoGpuResult.Unwrap().get(), normalGpuResult.Unwrap().get(),
        metallicRoughnessGpuResult.Unwrap().get(), emissiveGpuResult.Unwrap().get(),
        occlusionGpuResult.Unwrap().get(), materialRecord.Unwrap().get().samplers, 0.08F,
        "real_model_low_roughness_material_ubo");
    ASSERT_TRUE(lowRoughnessOverrideResult.IsOk())
        << lowRoughnessOverrideResult.GetError().Message();
    auto lowRoughnessOverride = std::move(lowRoughnessOverrideResult).Unwrap();

    auto highRoughnessOverrideResult = CreateRealModelMaterialOverride(
        device, gpuRuntime, renderResources.materialBindGroupLayout, loadedMaterial,
        albedoGpuResult.Unwrap().get(), normalGpuResult.Unwrap().get(),
        metallicRoughnessGpuResult.Unwrap().get(), emissiveGpuResult.Unwrap().get(),
        occlusionGpuResult.Unwrap().get(), materialRecord.Unwrap().get().samplers, 1.0F,
        "real_model_high_roughness_material_ubo");
    ASSERT_TRUE(highRoughnessOverrideResult.IsOk())
        << highRoughnessOverrideResult.GetError().Message();
    auto highRoughnessOverride = std::move(highRoughnessOverrideResult).Unwrap();

    auto environmentCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, true);
    ASSERT_TRUE(environmentCaptureResult.IsOk()) << environmentCaptureResult.GetError().Message();

    auto directOnlyCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, false);
    ASSERT_TRUE(directOnlyCaptureResult.IsOk()) << directOnlyCaptureResult.GetError().Message();

    auto lowRoughnessCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, true, lowRoughnessOverride.bindGroup);
    ASSERT_TRUE(lowRoughnessCaptureResult.IsOk()) << lowRoughnessCaptureResult.GetError().Message();

    auto highRoughnessCaptureResult = RenderRealModelCaptureFrame(
        device, primaryTarget, world, camSys, renderCamSys, renderLightingSys, renderEnvironmentSys,
        sceneRenderer, drawPayloads, renderResources, true, highRoughnessOverride.bindGroup);
    ASSERT_TRUE(highRoughnessCaptureResult.IsOk())
        << highRoughnessCaptureResult.GetError().Message();

    auto environmentGoldenResult = ValidateRealModelEnvironmentGolden(
        environmentCaptureResult.Unwrap(), directOnlyCaptureResult.Unwrap(),
        lowRoughnessCaptureResult.Unwrap(), highRoughnessCaptureResult.Unwrap());
    ASSERT_TRUE(environmentGoldenResult.IsOk()) << environmentGoldenResult.GetError().Message();

    auto presentResult = RenderRealModelFrames(
        platform, device, primaryTarget, world, camSys, renderCamSys, renderLightingSys,
        renderEnvironmentSys, sceneRenderer, drawPayloads, renderResources);
    ASSERT_TRUE(presentResult.IsOk()) << presentResult.GetError().Message();

    PrintUploadSubmissionDiagnostics(gpuRuntime);

    device.WaitIdle();
    lowRoughnessOverride.Destroy();
    highRoughnessOverride.Destroy();
    residency.Shutdown();
    renderResources.Destroy();
    if (!::testing::Test::HasFailure()) {
        std::printf("[PASS] Rendered and presented imported model (%zu draw payload(s), %u "
                    "indices)\n",
                    drawPayloads.size(), drawnIndices);
    }
#endif
}

} // namespace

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
#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
    gpuDesc.validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy;
#endif
#endif
#if defined(DUCT_REAL_MODEL_COMPARISON)
#if defined(NDEBUG)
    // Release comparison measures runtime cost; the required-validation GPU gates stay separate.
    gpuDesc.validationPolicy = duct::rhi::ValidationPolicy::Disabled;
    std::printf("[MEASUREMENT] configuration=Release validation=disabled\n");
#else
    gpuDesc.validationPolicy = duct::rhi::ValidationPolicy::Required;
    std::printf("[MEASUREMENT] configuration=Debug validation=required\n");
#endif
#endif
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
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

auto RunRealModelE2EIntegration(const duct::tests::rendering::GltfSample& sample)
    -> duct::tests::rendering::GpuTestOutcome {
    return RunRealModelGpuTest(sample, TestRenderImportedModel);
}

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN) && !defined(DUCT_REAL_MODEL_COMPARISON)
auto RunRealModelGoldenIntegration(const duct::tests::rendering::GltfSample& sample)
    -> duct::tests::rendering::GpuTestOutcome {
    return RunRealModelGpuTest(sample, TestRenderModelGolden);
}
#endif

#if !defined(DUCT_REAL_MODEL_COMPARISON)
#if !defined(DUCT_FORWARD_REAL_MODEL_GOLDEN) || defined(DUCT_D3D12_REAL_MODEL_E2E)
TEST(RealModelE2EIntegration, ImportsAndRendersRealGltfModel) {
    const auto entries = duct::tests::rendering::GltfSamples();
    const auto helmet = std::find_if(entries.begin(), entries.end(), [](const auto& sample) {
        return sample.name == "DamagedHelmet";
    });
    ASSERT_NE(helmet, entries.end());
    const auto outcome = RunRealModelE2EIntegration(*helmet);
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}
#endif

#if defined(DUCT_FORWARD_REAL_MODEL_GOLDEN)
TEST(RealModelViewportGrid, AxialGridIsVisibleAndDoesNotChangeTheOtherView) {
    const auto samples = duct::tests::rendering::GltfSamples();
    const auto helmet =
        std::ranges::find(samples, "DamagedHelmet", &duct::tests::rendering::GltfSample::name);
    ASSERT_NE(helmet, samples.end());
    const auto outcome =
        RunRealModelGpuTest(*helmet, [](auto& platform, auto& window, auto& device, auto target,
                                        auto& gpu, const auto& sample, auto* evidence) {
            const auto result = RenderImportedModelImage(platform, window, device, target, gpu,
                                                         sample, evidence, {});
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        });
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped)
        GTEST_SKIP() << outcome.Reason();
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}

class RealModelGolden : public ::testing::TestWithParam<duct::tests::rendering::GltfSample> {};

TEST_P(RealModelGolden, ImportsRendersAndMatchesBaseline) {
    const auto outcome = RunRealModelGoldenIntegration(GetParam());
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}

auto GoldenManifestSamples() -> std::vector<duct::tests::rendering::GltfSample> {
    auto samples = duct::tests::rendering::GltfSamples();
    std::erase_if(samples, [](const auto& sample) { return !sample.IsGoldenEligible(); });
    return samples;
}

INSTANTIATE_TEST_SUITE_P(Manifest, RealModelGolden, ::testing::ValuesIn(GoldenManifestSamples()),
                         [](const auto& info) { return info.param.name; });
#endif

#endif // !DUCT_REAL_MODEL_COMPARISON

#if defined(DUCT_REAL_MODEL_COMPARISON)
namespace {

auto ComparisonOutputRoot() -> std::filesystem::path {
    const auto configured = ReadEnvString("DUCT_REAL_MODEL_CAPTURE_DIR");
    return configured.empty() ? std::filesystem::path(DUCT_REAL_MODEL_COMPARISON_DIR)
                              : std::filesystem::path(configured);
}

auto WriteComparisonPng(const duct::tests::rendering::GltfSample& sample,
                        duct::rhi::Backend backend, const RealModelCaptureImage& image,
                        std::string_view label = {}) -> duct::Result<void> {
    std::vector<std::byte> png;
    const auto append = [](void* context, void* data, int size) {
        auto& bytes = *static_cast<std::vector<std::byte>*>(context);
        const auto* first = static_cast<const std::byte*>(data);
        bytes.insert(bytes.end(), first, first + size);
    };
    if (stbi_write_png_to_func(append, &png, static_cast<int>(image.width),
                               static_cast<int>(image.height), 4, image.pixels.data(),
                               static_cast<int>(image.width * 4)) == 0) {
        return duct::Result<void>::Err(ErrorCode::InvalidData, "PNG encoding failed",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto directory =
        ComparisonOutputRoot() / (backend == duct::rhi::Backend::D3D12 ? "d3d12" : "vulkan");
    const auto stem = label.empty() ? sample.name : sample.name + "-" + std::string(label);
    auto written =
        duct::tests::rendering::detail::WriteEvidenceBytes(directory, stem + ".png", png);
    if (written.IsErr()) {
        return written;
    }
    return duct::io::WriteTextFileAtomic(directory / (stem + ".camera.json"), image.cameraRecord);
}

} // namespace

class RealModelComparison : public ::testing::TestWithParam<duct::tests::rendering::GltfSample> {};

class RealModelLighting : public ::testing::TestWithParam<bool> {};

class SponzaLightCalibration : public ::testing::TestWithParam<LocalLightCalibration> {};

TEST_P(SponzaLightCalibration, CapturesFixedInteriorCamera) {
    const auto samples = duct::tests::rendering::GltfSamples();
    const auto sample =
        std::ranges::find(samples, "Sponza", &duct::tests::rendering::GltfSample::name);
    ASSERT_NE(sample, samples.end());
    const auto outcome = RunRealModelGpuTest(
        *sample,
        [params = GetParam()](auto& platform, auto& window, auto& device, auto primaryTarget,
                              auto& gpuRuntime, const auto& model, auto* evidence) {
            RealModelImageSettings settings;
            settings.extent = {1920, 1080};
            settings.camera = RealModelCamera{
                .forward = {-1, 0, 0}, .target = {-9, -4.4F, 3.7F}, .distance = 18.0F};
            settings.calibration = params;
            auto rendered = RenderImportedModelImage(platform, window, device, primaryTarget,
                                                     gpuRuntime, model, evidence, settings);
            ASSERT_TRUE(rendered.IsOk()) << duct::FormatError(rendered.GetError());
            auto written =
                WriteComparisonPng(model, device.GetBackend(), rendered.Unwrap(), params.label);
            ASSERT_TRUE(written.IsOk()) << duct::FormatError(written.GetError());
        });
    ASSERT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}

INSTANTIATE_TEST_SUITE_P(Sponza, SponzaLightCalibration,
                         ::testing::Values(LocalLightCalibration{"Off", 0.0F, 0.75F},
                                           LocalLightCalibration{"A", 1.0F, 0.50F},
                                           LocalLightCalibration{"B", 2.0F, 0.75F},
                                           LocalLightCalibration{"C", 4.0F, 1.00F}),
                         [](const auto& info) { return info.param.label; });

TEST_P(RealModelLighting, GrazingArchKeepsEnvironmentLighting) {
    const auto samples = duct::tests::rendering::GltfSamples();
    const auto sample =
        std::ranges::find(samples, "Sponza", &duct::tests::rendering::GltfSample::name);
    ASSERT_NE(sample, samples.end());
    const auto outcome = RunRealModelGpuTest(
        *sample,
        [shadows = GetParam()](auto& platform, auto& window, auto& device, auto primaryTarget,
                               auto& gpuRuntime, const auto& model, auto* evidence) {
            RealModelImageSettings settings;
            settings.extent = {1600, 900};
            settings.editorClipPlanes = true;
            const duct::math::float3 direction{-5, 1.1F, 0};
            settings.camera = RealModelCamera{.forward = duct::math::Normalize(direction),
                                              .fovY = duct::math::kPi / 3,
                                              .target = {-8, -2.2F, 0},
                                              .distance = duct::math::Length(direction)};
            settings.shadows = shadows;
            auto rendered = RenderImportedModelImage(platform, window, device, primaryTarget,
                                                     gpuRuntime, model, evidence, settings);
            ASSERT_TRUE(rendered.IsOk()) << duct::FormatError(rendered.GetError());
            // Pinned Sponza's front-facing arch has interpolated normals crossing N.V=0 here.
            // The reported defect replaced IBL with flat ambient, producing RGB sums 8 and 10.
            for (const auto pixel : {std::pair{905U, 485U}, std::pair{930U, 492U}}) {
                const auto offset = (pixel.second * settings.extent.width + pixel.first) * 4U;
                const auto& bytes = rendered.Unwrap().pixels;
                const int sum = std::to_integer<int>(bytes[offset]) +
                                std::to_integer<int>(bytes[offset + 1]) +
                                std::to_integer<int>(bytes[offset + 2]);
                EXPECT_GT(sum, 40) << pixel.first << ',' << pixel.second;
            }
        });
    ASSERT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}

INSTANTIATE_TEST_SUITE_P(ShadowStates, RealModelLighting, ::testing::Bool());

TEST_P(RealModelComparison, RendersForwardPng) {
    const auto outcome = RunRealModelGpuTest(GetParam(), [](auto& platform, auto& window,
                                                            auto& device, auto primaryTarget,
                                                            auto& gpuRuntime, const auto& sample,
                                                            auto* evidence) {
        const auto camera = ReadEnvString("DUCT_REAL_MODEL_CAMERA");
        if (!camera.empty() && camera != "front" && camera != "oblique" && camera != "interior" &&
            camera != "courtyard" && camera != "atrium" && camera != "arch") {
            FAIL() << "Unknown DUCT_REAL_MODEL_CAMERA preset";
        }
        RealModelImageSettings settings;
        const auto reflectionBake = ReadEnvString("DUCT_REAL_MODEL_REFLECTION_BAKE");
        ASSERT_TRUE(reflectionBake.empty() || reflectionBake == "two-boxes");
        settings.bakeReflections = reflectionBake == "two-boxes";
        const auto irradianceBake = ReadEnvString("DUCT_REAL_MODEL_IRRADIANCE_BAKE");
        ASSERT_TRUE(irradianceBake.empty() || irradianceBake == "on");
        settings.bakeIrradiance = irradianceBake == "on";
        ASSERT_TRUE(!settings.bakeIrradiance || sample.name == "Sponza");
        ASSERT_TRUE(!settings.bakeReflections || sample.name == "Sponza");
        const auto indirectView = ReadEnvString("DUCT_REAL_MODEL_INDIRECT_VIEW");
        if (indirectView.empty() || indirectView == "normal") {
            settings.indirectLightingView = duct::render::IndirectLightingView::Normal;
        } else if (indirectView == "indirect-off") {
            settings.indirectLightingView = duct::render::IndirectLightingView::IndirectOff;
        } else if (indirectView == "indirect-only") {
            settings.indirectLightingView = duct::render::IndirectLightingView::IndirectOnly;
        } else if (indirectView == "ao-only") {
            settings.indirectLightingView = duct::render::IndirectLightingView::AOOnly;
        } else {
            FAIL() << "Unknown DUCT_REAL_MODEL_INDIRECT_VIEW";
        }
        const auto clipRange = ReadEnvString("DUCT_REAL_MODEL_CLIP_RANGE");
        ASSERT_TRUE(clipRange.empty() || clipRange == "editor" || clipRange == "tight");
        settings.editorClipPlanes = clipRange == "editor";
        settings.shadows = ReadEnvString("DUCT_REAL_MODEL_SHADOWS") == "on";
        settings.shadowDepthBias =
            static_cast<float>(ReadEnvInt("DUCT_REAL_MODEL_SHADOW_DEPTH_MILLITEXELS",
                                          static_cast<int>(settings.shadowDepthBias * 1000), 0,
                                          16000)) /
            1000.0F;
        settings.shadowNormalOffset =
            static_cast<float>(ReadEnvInt("DUCT_REAL_MODEL_SHADOW_NORMAL_MILLITEXELS",
                                          static_cast<int>(settings.shadowNormalOffset * 1000), 0,
                                          16000)) /
            1000.0F;
        settings.extent = {
            static_cast<std::uint32_t>(ReadEnvInt("DUCT_REAL_MODEL_CAPTURE_WIDTH", 512, 16, 4096)),
            static_cast<std::uint32_t>(
                ReadEnvInt("DUCT_REAL_MODEL_CAPTURE_HEIGHT", 512, 16, 4096))};
        settings.camera = RealModelCamera{
            camera == "front" ? duct::math::float3{0, 0, -1}
                              : duct::math::Normalize(duct::math::float3{-1, -1, -1})};
        settings.camera->fovY = static_cast<float>(ReadEnvInt("DUCT_REAL_MODEL_CAMERA_FOV_DEGREES",
                                                              kComparisonFovYDegrees, 1, 175)) *
                                duct::math::kPi / 180.0F;
        if (sample.name == "Sponza" &&
            (camera.empty() || camera == "interior" || camera == "courtyard" ||
             camera == "atrium" || camera == "arch")) {
            duct::math::float3 eye{7.0F, -4.2F, 0.0F};
            settings.camera->target = {-9.0F, -1.8F, 0.0F};
            if (camera == "interior") {
                eye = {9, -4.4F, 3.7F};
                settings.camera->target = {-9, -4.4F, 3.7F};
            } else if (camera == "atrium") {
                eye = {0, -4.0F, 0};
                settings.camera->target = {0, 4.0F, 0.5F};
            } else if (camera == "arch") {
                eye = {-3, -3.3F, 0};
                settings.camera->target = {-8, -2.2F, 0};
            }
            const auto direction = settings.camera->target - eye;
            settings.camera->forward = duct::math::Normalize(direction);
            settings.camera->distance = duct::math::Length(direction);
        }
        auto rendered = RenderImportedModelImage(platform, window, device, primaryTarget,
                                                 gpuRuntime, sample, evidence, settings);
        ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
        const auto& image = rendered.Unwrap();
        ASSERT_EQ(image.width, settings.extent.width);
        ASSERT_EQ(image.height, settings.extent.height);
        ASSERT_EQ(image.pixels.size(),
                  std::size_t(image.width) * image.height * kRealModelCaptureBytesPerPixel);
        auto written = WriteComparisonPng(sample, device.GetBackend(), image);
        ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    });
    if (outcome.Status() == duct::tests::rendering::GpuTestOutcomeStatus::Skipped) {
        GTEST_SKIP() << outcome.Reason();
    }
    EXPECT_EQ(outcome.Status(), duct::tests::rendering::GpuTestOutcomeStatus::Passed)
        << outcome.Reason();
}

class ProjectImportComparison
    : public ::testing::TestWithParam<duct::tests::rendering::GltfSample> {};

TEST_P(ProjectImportComparison, RecordsProductImportOutcome) {
    const auto& sample = GetParam();
    const auto directory = ComparisonOutputRoot() / "project-import" / sample.name;
    duct::config::Project project;
    project.id = duct::core::GenerateProjectIdV4();
    project.projectRoot = std::filesystem::absolute(directory);
    project.contentRoot = project.projectRoot / "Content";
    std::error_code error;
    std::filesystem::create_directories(project.contentRoot, error);
    ASSERT_FALSE(error) << error.message();
    duct::jobs::JobSystem jobs;
    auto initialized = jobs.Initialize({.singleThread = true});
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    duct::io::VFS vfs;
    duct::resource::AssetRegistry registry;
    duct::editor::ProjectAssets assets;
    const auto import = [&] {
        auto opened = assets.Open(project, jobs, &registry, &vfs);
        ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
        auto pumped = jobs.PumpMainThreadJobs();
        ASSERT_TRUE(pumped.IsOk()) << pumped.GetError().Message();
        auto initial = assets.Poll();
        ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
        auto submitted = assets.ImportSource(sample.ModelPath(DUCT_GLTF_SAMPLE_ASSETS_DIR), {});
        std::string diagnostic;
        bool succeeded = false;
        if (submitted.IsErr()) {
            diagnostic = duct::FormatError(submitted.GetError());
        } else {
            auto completed = jobs.PumpMainThreadJobs();
            ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
            auto published = assets.Poll();
            succeeded = published.IsOk() && assets.OperationReceipt().commitState ==
                                                duct::editor::AssetCommitState::Committed;
            diagnostic = published.IsErr() ? duct::FormatError(published.GetError())
                                           : std::string(assets.Diagnostic());
            ASSERT_TRUE(assets.OperationReceipt().terminal);
        }
        const std::string report = "{\"sample\":\"" + sample.name +
                                   "\",\"entry\":\"ProjectAssets::ImportSource\","
                                   "\"status\":\"" +
                                   (succeeded ? "success" : "rejected") + "\",\"diagnostic\":\"" +
                                   duct::tests::rendering::detail::JsonEscape(diagnostic) + "\"}\n";
        auto recorded = duct::io::WriteTextFileAtomic(directory / "import.json", report);
        ASSERT_TRUE(recorded.IsOk()) << recorded.GetError().Message();
        std::printf("[PROJECT_IMPORT] %s", report.c_str());
    };
    import();
    assets.Close();
    auto shutdown = jobs.Shutdown();
    ASSERT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
}

INSTANTIATE_TEST_SUITE_P(Manifest, RealModelComparison,
                         ::testing::ValuesIn(duct::tests::rendering::GltfSamples()),
                         [](const auto& info) { return info.param.name; });
INSTANTIATE_TEST_SUITE_P(Manifest, ProjectImportComparison,
                         ::testing::ValuesIn(duct::tests::rendering::GltfSamples()),
                         [](const auto& info) { return info.param.name; });
#endif
