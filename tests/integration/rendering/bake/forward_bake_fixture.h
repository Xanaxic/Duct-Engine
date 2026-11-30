#pragma once

#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_runtime/hdr_cube_capture.h"
#include "engine/scene/scene_serializer.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "tests/integration/rendering/forward/forward_surface_fixture.h"
#include "tests/shared/temp_dir.h"
#include <array>
#include <memory>
#include <optional>

namespace duct::tests::rendering::forward_fixture {

// Test observation boundary: capture records GPU copies; only a retired complete capture is
// downloaded here. No production capture/readback or CPU filtering mode is involved.
class CapturedHdrFaces {
  public:
    CapturedHdrFaces(duct::gpu_runtime::Runtime& gpu, std::uint32_t size)
        : gpu_(gpu), size_(size) {}
    ~CapturedHdrFaces();
    auto Append(duct::frame_graph::Graph& graph, std::uint32_t face,
                duct::frame_graph::ResourceHandle source) -> duct::Result<void>;
    auto Read() -> duct::Result<duct::render_assets::CubeRadiance>;

  private:
    duct::gpu_runtime::Runtime& gpu_;
    std::uint32_t size_;
    std::array<duct::rhi::TextureHandle, 6> images_{};
};

class ForwardReflectionCapture : public ::testing::Test {
  protected:
    virtual auto GpuBasedValidation() const noexcept -> bool { return true; }
    virtual auto ShaderRoot() const -> std::filesystem::path { return DUCT_SHADER_DIR; }
    virtual auto ViewportFormat() const noexcept -> duct::rhi::Format {
        return duct::rhi::Format::R8G8B8A8_UNorm;
    }
    void SetUp() override;
    void TearDown() override;
    auto Device() -> duct::rhi::Device& { return *setup.context.device; }
    void Capture(bool cancelAfterSubmission);
    void RegisterCaptureMesh(AssetId asset, MeshResource mesh);
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    duct::tests::rendering::GpuWindowSetupResult setup;
    std::optional<duct::tests::TempDir> captureMeshDirectory;
    duct::tests::rendering::ForwardGpuScene scene;
    duct::ecs::EntityHandle room{};
    static constexpr AssetId kRoomMeshId{0x7b82, 1};
    static constexpr std::array<float3, 6> colors{float3{2, 0, 0}, {0, 3, 0}, {0, 0, 4},
                                                  {2, 3, 0},       {0, 3, 4}, {2, 0, 4}};
};

class ForwardReflectionBake : public ForwardReflectionCapture {
  protected:
    void SetUp() override;
    void TearDown() override;
    void CreateDocument();
    void SettleAssets();
    void UseProjectSource();
    void AddReceiver();
    void ExpectReceiver(const ViewportReadback& image, bool lit = true);
    void Request() { ASSERT_TRUE(bake->Request(editorRequest).IsOk()); }
    void EditSource(const char* = "Changed source");
    auto Draw(const std::function<void()>& before = {}) -> duct::Result<ViewportReadback>;
    auto ReadGpuIrradiance(const duct::scene_renderer::GpuIrradianceVolume& volume,
                           std::size_t imageIndex = 0) -> duct::Result<std::vector<std::byte>>;
    auto Views() const -> std::vector<duct::render_runtime::ViewRequest>;
    void AdvanceUntil(const std::function<bool()>& ready);
    void Low() {
        AdvanceUntil([&] { return bake->Status().samples == 1; });
    }
    void Complete();
    void PublishFinal();
    void PublishUnassociatedResult();
    void ExpectRetained(duct::editor::LightingPreviewValidity validity);
    duct::core::TypeRegistry types;
    duct::scene::Serializer serializer{types};
    duct::editor_framework::CommandStack commands;
    duct::editor::SceneDocumentSource source =
        duct::editor::SceneDocumentSource::Unsaved("Reflection room.ductscene");
    std::optional<duct::tests::TempDir> projectDirectory;
    duct::editor::ProjectAssets projectAssets;
    std::vector<duct::asset_database::LightingBakeTarget> targets;
    std::vector<std::byte> savedScene;
    std::vector<duct::ecs::EntityHandle> probeEntities;
    std::unique_ptr<duct::editor::SceneDocument> document;
    std::uint64_t generation = 1;
    duct::editor_framework::DocumentRegistry resourceDocuments;
    duct::editor_framework::EditContext resourceEdit{.sceneWorld = &scene.scene};
    duct::editor::SceneInteractionSession resourceInteraction;
    duct::editor::SelectionController resourceSelection;
    duct::editor::SceneEditCoordinator resourceEdits{resourceEdit, resourceInteraction,
                                                     resourceSelection};
    duct::editor::SceneBinding resourceBinding;
    duct::editor::ProjectSession resourceProject;
    duct::editor::DocumentController documentResources;
    std::unique_ptr<duct::editor::LightingBake> bake;
    duct::editor::LightingBakeRequest editorRequest;
    duct::scene::CameraView camera;
};

class ForwardIrradianceIsolation : public ForwardReflectionBake {
  protected:
    std::optional<duct::tests::TempDir> meshDirectory;
    void RegisterRayMesh(AssetId asset, MeshResource mesh);
    static constexpr float kPanelRadiance = 16;
    static constexpr std::uint32_t kWallPixels = 128;
    duct::rhi::BufferHandle hdrBuffer;
    std::uint32_t rowPitch = 0;
    duct::ecs::EntityHandle environmentEntity{};
    std::array<AssetId, 2> environments{{{0x9160, 1}, {0x9160, 2}}};
    std::uint64_t metricSequence = 0;

    void SetUp() override;
    void TearDown() override;

  public:
    static void AddFace(std::vector<StaticMeshVertex>& vertices,
                        std::vector<std::uint32_t>& indices, float3 center, float3 right, float3 up,
                        float3 normal);
    static void AddSlab(std::vector<StaticMeshVertex>& vertices,
                        std::vector<std::uint32_t>& indices, float3 lo, float3 hi);

  protected:
    auto Wall(std::size_t face, duct::editor::IrradiancePreview gi, float3 position = {0, 1.5F, 0},
              duct::core::SceneEntityId preview = {}, float width = 6, float orthographicHeight = 0)
        -> duct::Result<std::vector<float4>>;
    struct Metrics {
        double mean = 0, maximum = 0, corners = 0, middle = 0;
        double diffuseMean = 0, diffuseMaximum = 0, specularMean = 0, specularMaximum = 0;
    };
    auto Measure(std::size_t sky) -> duct::Result<Metrics>;
};

class ForwardRayLightmaps : public ForwardReflectionBake {
  protected:
    using float2 = duct::math::float2;
    void SetUp() override;
    std::optional<duct::tests::TempDir> fixtures;
    const AssetId white{0x73c1, 1}, black{0x73c1, 2};

    struct ProbeReadback {
        duct::render_assets::CubeRadiance hdr;
        unsigned shadowFaces = 0;
        unsigned clears = 0;
        unsigned loads = 0;
    };
    auto ReadProbe() -> duct::Result<ProbeReadback>;

    auto AddMesh(std::uint64_t index, MeshResource mesh, AssetId material, float3 position = {},
                 bool isStatic = true) -> duct::Result<duct::ecs::EntityHandle>;
    auto AddPublishedRayMeshes(const std::filesystem::path& path, duct::scene::World& target)
        -> void;
    auto CaptureBakedViews(std::span<const duct::tests::rendering::IrradianceEvidenceView> views,
                           bool froxel, const std::optional<std::string>& input)
        -> duct::Result<void>;
    auto Quad(float half) -> MeshResource;
    auto Box(float3 lo, float3 hi) -> MeshResource;
    auto Sky(float level) -> duct::Result<void>;
    auto Bake(bool surfaceOnly = false, std::chrono::minutes timeout = std::chrono::minutes(3))
        -> duct::Result<void>;
    auto SampleLightmap(std::uint64_t id, float2 uv = {.5F, .5F}, bool l1 = false) -> float4;
};

} // namespace duct::tests::rendering::forward_fixture
