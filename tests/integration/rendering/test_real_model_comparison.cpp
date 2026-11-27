#if defined(DUCT_REAL_MODEL_COMPARISON)
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#endif

#include "real_model_fixture.h"

namespace duct::tests::rendering::real_model_fixture {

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

} // namespace duct::tests::rendering::real_model_fixture
