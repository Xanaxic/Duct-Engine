#pragma once

#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/transform.h"
#include "forward_frame_fixture.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include <array>
#include <optional>
#include <tuple>

namespace duct::tests::rendering::forward_fixture {

class ForwardMeshAttributes : public ::testing::Test {
  protected:
    virtual auto GpuBasedValidation() const noexcept -> bool { return true; }

    void SetUp() override;

    static constexpr AssetId kTextureId{0x7103, 0};

    auto Capture(MeshResource mesh, std::vector<MaterialResource> materials,
                 std::optional<duct::resource::TextureResource> texture = std::nullopt,
                 bool normalLighting = false, bool editorViewport = false)
        -> duct::Result<ViewportReadback>;

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation_;
    std::optional<duct::tests::rendering::GpuWindowSetupResult> setup_;
};

class ForwardIndirectLighting : public ForwardMeshAttributes {
  protected:
    auto Prepare(std::uint8_t ao, bool direct = false, float3 emissive = {},
                 std::optional<std::uint16_t> irradiance = std::nullopt,
                 bool preserveSceneDepth = false, float3 albedo = {1, 1, 1}, float roughness = 1,
                 bool unitSpecular = false) -> duct::Result<void>;

    auto Capture(duct::render::IndirectLightingView mode,
                 const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& readback = {})
        -> duct::Result<ViewportReadback>;
    void TearDown() override;
    std::unique_ptr<duct::tests::rendering::ForwardGpuScene> scene_;
};

class ForwardDepthNormal : public ForwardIndirectLighting {
  protected:
    struct Pixel {
        std::uint32_t depth;
        std::uint32_t normal;
        float green;
        float blue;
        auto operator==(const Pixel&) const -> bool = default;
        auto Color() const -> std::array<float, 3> {
            return {std::bit_cast<float>(depth), green, blue};
        }
    };

    struct Capture {
        ViewportReadback viewport;
        std::vector<Pixel> pixels;
        duct::rhi::TextureHandle sampledTexture;
    };

    auto SetupReadback() -> duct::Result<void>;

    void TearDown() override;

    auto Read(std::vector<duct::render_runtime::ViewRequest> views, bool abort = false,
              std::string_view texture = {}, std::uint32_t mip = 0,
              std::optional<std::size_t> activeGtaoViews = std::nullopt,
              std::optional<bool> dynamicMotion = std::nullopt,
              const std::function<void(const duct::frame_graph::Builder&)>& inspect = {},
              const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& seed = {})
        -> duct::Result<Capture>;

  private:
    duct::rhi::ShaderHandle readShader_;
    duct::rhi::BindGroupLayoutHandle readBindings_;
    duct::rhi::PipelineHandle readLayout_, readPipeline_;
    duct::rhi::SamplerHandle sampler_;
};

class ForwardGtao : public ForwardDepthNormal {
  protected:
    auto Camera(bool perspective, duct::render::Extent2D extent, float3 eye = {0, 0, 3},
                float3 target = {0, 0, 0}, float3 up = {0, 1, 0}) -> duct::scene::CameraView;

    auto View(duct::scene::CameraView camera, duct::render::Extent2D extent)
        -> duct::render_runtime::ViewRequest;

    auto Surface(AssetId mesh, const char* path, MeshResource data,
                 duct::scene::Transform pose = {}) -> duct::ecs::EntityHandle;

    void HideSeedMesh();

    auto Environment() -> duct::scene::EnvironmentComponent&;

    static auto Byte(Pixel pixel) -> unsigned {
        return static_cast<unsigned>(std::lround(std::bit_cast<float>(pixel.depth) * 255.0F));
    }

    static auto LinearDepth(float depth, const float4x4& projection) -> double;
};

class ForwardTaa : public ForwardGtao {
  protected:
    auto LitView(duct::scene::CameraView camera, duct::render::Extent2D extent)
        -> duct::render_runtime::ViewRequest;

    auto TaaResources(std::string_view prefix = "taa_") const {
        const auto report = setup_->context.gpuRuntime->CaptureLeakReport();
        std::vector<std::tuple<std::string, std::string, std::uint32_t, std::uint32_t>> ids;
        for (const auto* category : {&report.poolAllocations, &report.descriptorAllocations})
            for (const auto& record : *category)
                if (record.debugName.starts_with(prefix) && record.handleKind != "Sampler")
                    ids.emplace_back(record.handleKind, record.debugName, record.handleIndex,
                                     record.handleGeneration);
        std::ranges::sort(ids);
        return ids;
    }
};

class ForwardClusteredLights : public ForwardIndirectLighting {
  protected:
    struct LinearFrame {
        std::vector<std::byte> image;
        std::vector<std::uint32_t> table;
        std::uint32_t rowPitch = 0;
        ViewportReadback display;
    };

    static constexpr duct::render::Extent2D kExtent{129, 97};
    static constexpr float3 kPointPosition{0, 0, 1};
    static constexpr float kRange = 2.0F;

    auto CaptureLinear(
        std::size_t lightCount,
        std::shared_ptr<const duct::scene_renderer::RenderIrradianceVolume> irradiance = {},
        std::optional<duct::scene::CameraView> cameraOverride = {},
        const std::function<void(const duct::frame_graph::Builder&)>& inspect = {})
        -> duct::Result<LinearFrame>;

    static auto Sample(const LinearFrame& frame, std::uint32_t x, std::uint32_t y,
                       std::uint32_t channel) -> float;

    // Independent double-precision oracle for the known white, dielectric roughness-1 quad.
    static auto Expected(float3 pixel, float3 light, float cd,
                         std::optional<std::array<float, 2>> cone) -> double;
};

class ForwardLocalReflections : public ForwardClusteredLights {
  protected:
    auto Capture(duct::render::IndirectLightingView mode,
                 const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& readback = {})
        -> duct::Result<ViewportReadback>;
    std::uint32_t captures_ = 0;
    auto PrepareLocal(float roughness = .5F, const std::filesystem::path& shaders = DUCT_SHADER_DIR,
                      float metallic = 1, bool diffuseGreen = false,
                      bool allowNoEnvironment = false, bool preserveSceneDepth = false,
                      bool addReceiver = true) -> duct::Result<void>;
    auto AddProbe(std::string_view fixture, std::uint64_t id, float3 lo = {-1, -1, -1},
                  float3 hi = {1, 1, 1}, float3 capture = {}, float blend = .1F,
                  std::int32_t priority = 0) -> duct::Result<duct::ecs::EntityHandle>;
    static void ExpectRgb(const ViewportReadback& image, std::uint32_t x, std::uint32_t y,
                          float3 expected);
};

} // namespace duct::tests::rendering::forward_fixture
