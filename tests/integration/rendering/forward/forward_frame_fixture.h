#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/log/log.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string_view>
#include <vector>

namespace duct {
namespace app {
class GpuFrameTimer;
}
namespace editor {
class LightingBake;
}
namespace shader {
class Library;
}
namespace render_runtime {
class HdrCubeCapture;
class Instance;
} // namespace render_runtime
} // namespace duct

namespace duct::tests::rendering::forward_fixture {

using duct::ErrorCode;
using duct::core::AssetId;
using duct::math::float3;
using duct::math::float4;
using duct::math::float4x4;
using duct::resource::MaterialAlphaMode;
using duct::resource::MaterialResource;
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;

inline constexpr std::uint32_t kCaptureWidth = 128;
inline constexpr std::uint32_t kCaptureHeight = 128;
inline constexpr std::size_t kBytesPerPixel = 4;
inline constexpr duct::render::OwnerThreadToken kRenderOwner{11};

struct LogScope {
    ~LogScope() {
        if (active) {
            (void)duct::log::Shutdown();
        }
    }

    bool active = false;
};

inline constexpr auto kBackend = kResourceBackend;
inline constexpr auto kSurfaceIntent = kResourceSurface;

auto AcesByte(float value) -> float;

// Locate an RGBA16F input that the real Tonemap pass reads for this output.
auto FindTonemapHdrInput(const duct::frame_graph::Builder& builder,
                         const duct::render::OutputId& output, duct::render::Extent2D extent,
                         std::string_view name = {})
    -> duct::Result<duct::frame_graph::ResourceHandle>;

// Sample FrameGraph textures using their existing shader-read usage, then copy the compute
// results to a readback buffer. Call Read after the captured frame has retired.
class TonemapHdrReadback {
  public:
    using Pixel = std::array<std::uint32_t, 4>;
    struct Image {
        duct::render::Extent2D extent;
        const char* label;
        duct::rhi::BindGroupHandle bindings;
        duct::rhi::BufferHandle staging;
        std::vector<Pixel> pixels;
        [[nodiscard]] auto At(int x, int y, unsigned component) const -> float;
    };

    explicit TonemapHdrReadback(duct::rhi::Device& device) : device_(device) {}
    TonemapHdrReadback(const TonemapHdrReadback&) = delete;
    auto operator=(const TonemapHdrReadback&) -> TonemapHdrReadback& = delete;
    ~TonemapHdrReadback();

    auto Append(duct::frame_graph::Builder& builder, const duct::shader::Library& library,
                duct::frame_graph::ResourceHandle source, duct::render::Extent2D extent,
                const char* label) -> duct::Result<void>;
    auto Read() -> duct::Result<void>;
    [[nodiscard]] auto GetImage(unsigned index) const -> const Image& { return images_[index]; }

  private:
    auto Initialize(const duct::shader::Library& library) -> duct::Result<void>;
    duct::rhi::Device& device_;
    std::vector<Image> images_;
    duct::rhi::ShaderHandle shader_;
    duct::rhi::SamplerHandle sampler_;
    duct::rhi::BindGroupLayoutHandle bindingLayout_;
    duct::rhi::PipelineHandle layout_;
    duct::rhi::PipelineHandle pipeline_;
};

struct Rgba8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};

struct ViewportReadback {
    duct::rhi::GpuRetirementToken submitted{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels;
    duct::rhi::Format format = duct::rhi::Format::R8G8B8A8_UNorm;
};

struct ForwardTransparencyRuntimeFrame {
    duct::render::FrameLifecycle* lifecycle = nullptr;
    duct::render::FrameToken token;
    duct::render::FrameSerial serial;
    duct::render::FrameSnapshot snapshot;
    duct::render::FrameContext frameContext;
};

[[nodiscard]] auto MakeViewportOutputSet() -> duct::render::OutputSetDesc;

[[nodiscard]] auto
BeginRuntimeFrame(duct::render::FrameLifecycle& lifecycle,
                  duct::render::OutputSetDesc outputSet = MakeViewportOutputSet())
    -> duct::Result<ForwardTransparencyRuntimeFrame>;

// Advances one product frame through the runtime without extraction: the pipeline ticks its
// residency clock, but no record is requested or touched, so last-use ages while nothing new is
// uploaded. The lifecycle frame is released with the unsubmitted-frame contract because no GPU
// work is produced.
[[nodiscard]] auto RunEmptyRuntimeFrame(duct::render::FrameLifecycle& lifecycle,
                                        duct::render_runtime::Instance& runtime)
    -> duct::Result<void>;

[[nodiscard]] auto MakeQuadMesh(float left, float right, float bottom, float top,
                                float3 normal = {0, 0, 1}) -> MeshResource;

void RegisterMesh(duct::resource::Registry& resources, duct::resource::AssetRegistry& assets,
                  AssetId assetId, const char* path, MeshResource mesh);

void RegisterMaterial(duct::resource::Registry& resources, duct::resource::AssetRegistry& assets,
                      AssetId assetId, const char* path, float4 baseColor,
                      MaterialAlphaMode alphaMode, bool doubleSided = false);

void AddRenderable(duct::scene::World& sceneWorld, duct::ecs::World& world, AssetId meshAssetId,
                   AssetId materialAssetId, float z,
                   duct::render::ObjectMaskRequest* selection = nullptr);

void AddAmbientOnlyLight(duct::scene::World& sceneWorld, duct::ecs::World& world);

[[nodiscard]] auto MakeExternalCameraView() -> duct::Result<duct::scene::CameraView>;

auto FindPass(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::PassRecord*;

auto FindResource(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::ResourceRecord*;

[[nodiscard]] auto ValidateTransparencyCompilePlan(const duct::frame_graph::CompilePlan& plan)
    -> duct::Result<void>;

[[nodiscard]] auto
ReadViewportColor(duct::rhi::Device& device, duct::render_runtime::Instance& runtime,
                  const duct::render::OutputId& outputId = {"forward_transparency.viewport"})
    -> duct::Result<ViewportReadback>;

[[nodiscard]] auto RenderAndReadViewport(
    duct::platform::Platform& platform, duct::rhi::Device& device,
    duct::rhi::PresentationTargetHandle primaryTarget, duct::render_runtime::Instance& runtime,
    duct::render::FrameLifecycle& lifecycle, const duct::scene::CameraView& cameraView,
    const duct::render::ObjectMaskRequest& selection = {},
    std::vector<duct::render_runtime::ViewRequest> views = {},
    duct::render_runtime::HdrCubeCapture* capture = nullptr,
    const std::function<void()>& afterCaptureSubmit = {},
    duct::editor::LightingBake* bake = nullptr, const std::function<void()>& beforeSubmission = {},
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& appendReadback = {},
    float deltaSeconds = 0.0F, duct::app::GpuFrameTimer* timer = nullptr,
    const std::function<void(const duct::frame_graph::Physicalization&,
                             duct::rhi::FrameResourceContext)>& inspectPhysicalization = {},
    duct::rhi::Format viewportFormat = duct::rhi::Format::R8G8B8A8_UNorm)
    -> duct::Result<ViewportReadback>;

[[nodiscard]] auto ReadPixel(const ViewportReadback& image, std::uint32_t x, std::uint32_t y)
    -> Rgba8;

void WriteTemporalEvidence(const char* name, std::span<const std::byte> data);

} // namespace duct::tests::rendering::forward_fixture
