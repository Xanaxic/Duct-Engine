#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/editor_product_settings.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/scoped_env_var.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <limits>
#include <string_view>

namespace duct::editor {
namespace {

using namespace settings;

class ProductSettingsTest : public ::testing::Test {
  protected:
    void SetUp() override {
        auto temporary = tests::TempDir::Create("product_settings");
        ASSERT_TRUE(temporary.IsOk());
        directory.emplace(std::move(temporary).Unwrap());
        project = {.id = core::GenerateProjectIdV4(),
                   .name = "Project",
                   .projectPath = directory->Subpath("Project.ductproj"),
                   .projectRoot = directory->Path(),
                   .contentRoot = directory->Subpath("Content"),
                   .defaultScene = "Content/Main.ductscene",
                   .engineConfigPath = directory->Subpath("engine.toml")};
        ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
        ASSERT_TRUE(config::UpdateEngineConfigRenderingAtomic(project.engineConfigPath, {}).IsOk());
        ASSERT_TRUE(config::WriteProjectManifestAtomic(project, project.projectPath).IsOk());
    }

    void Open(Page page) { settings.Open(page); }
    void Select(Page page) {
        ASSERT_TRUE(settings.Commit({.selectedPage = page}, preferences, camera).IsOk());
    }
    auto ChangeSetting(Change change) -> Result<void> {
        return settings.Commit({.view = settings.View(), .change = std::move(change)}, preferences,
                               camera);
    }
    auto Fields() const { return settings.ProjectFields(preferences, camera); }
    auto State() const { return settings.Model({}, preferences, camera); }
    static auto Find(std::span<const FieldModel> fields, Field field) -> const FieldModel& {
        return *std::ranges::find(fields, field, &FieldModel::field);
    }

    std::optional<tests::TempDir> directory;
    config::Project project;
    ProductSettings settings;
    SettingsSession preferences;
    ViewportCameraTuning camera;
};

TEST_F(ProductSettingsTest, CameraValuesSeparateUnitsFromNumbers) {
    const auto fields = Fields();
    for (const auto& [field, suffix] :
         std::array{std::pair{Field::MoveSpeed, " m/s"}, std::pair{Field::MinMoveSpeed, " m/s"},
                    std::pair{Field::MaxMoveSpeed, " m/s"}, std::pair{Field::WheelMultiplier, " ×"},
                    std::pair{Field::BoostMultiplier, " ×"},
                    std::pair{Field::MouseSensitivity, " rad/px"}})
        EXPECT_EQ(std::get<Number>(Find(fields, field).control).suffix, suffix);
}

TEST_F(ProductSettingsTest, SearchMatchesEveryWordAndDoesNotRevealHiddenTaaFields) {
    config::RenderingConfig rendering;
    rendering.textureMipBias = -0.85F;
    settings = ProductSettings(&project, {.current = rendering, .update = [&](const auto& value) {
                                              return config::UpdateEngineConfigRenderingAtomic(
                                                  project.engineConfigPath, value);
                                          }});
    Open(Page::Rendering);
    auto fields = Fields();
    EXPECT_EQ(std::ranges::count_if(
                  fields, [](const auto& row) { return Matches(row, "rENdering D3D12"); }),
              1);
    EXPECT_TRUE(Matches(Find(fields, Field::VSync), "dISplay aDaptive"));
    EXPECT_FALSE(Matches(Find(fields, Field::VSync), "display never"));
    EXPECT_TRUE(Matches(Find(fields, Field::MoveSpeed), "VIEWport move navigation"));
    EXPECT_EQ(std::ranges::find(fields, Field::TextureMipBias, &FieldModel::field), fields.end());
    EXPECT_TRUE(State().canResetPage);
    ASSERT_TRUE(
        settings.Commit({.view = {.query = "Editor Navigation", .scroll = 12}}, preferences, camera)
            .IsOk());
    ASSERT_TRUE(ChangeSetting(ResetPage{}).IsOk());
    EXPECT_FALSE(State().canResetPage);
    EXPECT_EQ(settings.View().query, "Editor Navigation");
    Select(Page::Viewport);
    EXPECT_TRUE(settings.View().query.empty());
    EXPECT_EQ(settings.View().scroll, 0);
    auto saved = config::LoadEngineConfig(project.engineConfigPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_FLOAT_EQ(saved.Unwrap().rendering.textureMipBias, -0.5F);
}

TEST_F(ProductSettingsTest, RenderingPersistsRestartsAndRetainsAcceptedValueOnFailure) {
    settings = ProductSettings(&project, {.update = [&](const auto& value) {
        return config::UpdateEngineConfigRenderingAtomic(project.engineConfigPath, value);
    }});
    Open(Page::Rendering);
    ASSERT_TRUE(ChangeSetting(Edit{Field::VSync, std::size_t{1}}).IsOk());
    EXPECT_TRUE(Find(Fields(), Field::VSync).restart);
    ASSERT_TRUE(ChangeSetting(ResetField{Field::VSync}).IsOk());
    EXPECT_FALSE(Find(Fields(), Field::VSync).restart);
#if defined(_WIN32)
    ASSERT_TRUE(ChangeSetting(Edit{Field::Backend, std::size_t{1}}).IsOk());
    EXPECT_TRUE(Find(Fields(), Field::Backend).restart);
    ASSERT_TRUE(ChangeSetting(ResetField{Field::Backend}).IsOk());
    EXPECT_FALSE(Find(Fields(), Field::Backend).restart);
#endif
    ASSERT_TRUE(ChangeSetting(Edit{Field::AntiAliasing, std::size_t{1}}).IsOk());
    ASSERT_TRUE(ChangeSetting(Edit{Field::TaaSharpness, 0.55F}).IsOk());
    auto saved = config::LoadEngineConfig(project.engineConfigPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_FLOAT_EQ(saved.Unwrap().rendering.taaSharpness, 0.55F);
    ASSERT_TRUE(std::filesystem::remove(project.engineConfigPath));
    ASSERT_TRUE(std::filesystem::create_directory(project.engineConfigPath));
    EXPECT_TRUE(ChangeSetting(ResetPage{}).IsErr());
    EXPECT_FLOAT_EQ(std::get<Number>(Find(Fields(), Field::TaaSharpness).control).value, 0.55F);
    EXPECT_TRUE(State().canResetPage);
}

TEST_F(ProductSettingsTest, PresentFallbackDoesNotMarkUnchangedRequestForRestart) {
    settings = ProductSettings(&project, {.runningBackend = config::RenderingBackend::D3D12,
                                          .startupVSyncRequest = "mailbox",
                                          .runningVSync = "on",
                                          .update = [&](const auto& value) {
                                              return config::UpdateEngineConfigRenderingAtomic(
                                                  project.engineConfigPath, value);
                                          }});
    Open(Page::Rendering);
    const auto fields = Fields();
    EXPECT_FALSE(Find(fields, Field::VSync).restart);
    EXPECT_NE(Find(fields, Field::VSync).tooltip.find("FIFO"), std::string_view::npos);
    ASSERT_TRUE(ChangeSetting(Edit{Field::VSync, std::size_t{0}}).IsOk());
    EXPECT_TRUE(Find(Fields(), Field::VSync).restart);
    ASSERT_TRUE(ChangeSetting(ResetField{Field::VSync}).IsOk());
    EXPECT_FALSE(Find(Fields(), Field::VSync).restart);
}

TEST_F(ProductSettingsTest, InvalidEditCannotResetTheLastAcceptedValue) {
    config::RenderingConfig rendering;
    rendering.antiAliasing = config::AntiAliasingMode::TAA;
    settings = ProductSettings(&project, {.current = rendering, .update = [&](const auto& value) {
                                              return config::UpdateEngineConfigRenderingAtomic(
                                                  project.engineConfigPath, value);
                                          }});
    Open(Page::Rendering);
    ASSERT_TRUE(ChangeSetting(Edit{Field::TaaSharpness, .55F}).IsOk());
    auto invalid = ChangeSetting(Edit{Field::TaaSharpness, 1.01F});
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_THROW((void)ChangeSetting(Edit{Field::TaaSharpness, std::size_t{0}}),
                 std::bad_variant_access);
    const auto saved = config::LoadEngineConfig(project.engineConfigPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_FLOAT_EQ(saved.Unwrap().rendering.taaSharpness, .55F);
    EXPECT_FLOAT_EQ(std::get<Number>(Find(Fields(), Field::TaaSharpness).control).value, .55F);
    ASSERT_TRUE(ChangeSetting(ResetField{Field::TaaSharpness}).IsOk());
    EXPECT_FLOAT_EQ(std::get<Number>(Find(Fields(), Field::TaaSharpness).control).value, .30F);
}

TEST_F(ProductSettingsTest, RenameTrimsAndPersistsWithoutInventingADefault) {
    settings = ProductSettings(&project, {});
    Open(Page::Project);
    ASSERT_TRUE(ChangeSetting(Edit{Field::ProjectName, std::string{"  Foundry  "}}).IsOk());
    EXPECT_EQ(settings.ProjectName(), "Foundry");
    EXPECT_FALSE(Find(Fields(), Field::ProjectName).canReset);
    EXPECT_FALSE(State().canResetPage);
    ASSERT_TRUE(ChangeSetting(ResetPage{}).IsOk());
    EXPECT_TRUE(ChangeSetting(Edit{Field::ProjectName, std::string{"   "}}).IsErr());
    EXPECT_EQ(settings.ProjectName(), "Foundry");
    auto saved = config::LoadProject(project.projectPath);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().name, "Foundry");
    EXPECT_EQ(saved.Unwrap().id, project.id);
    EXPECT_EQ(saved.Unwrap().defaultScene, project.defaultScene);
    ASSERT_TRUE(std::filesystem::remove(project.projectPath));
    ASSERT_TRUE(std::filesystem::create_directory(project.projectPath));
    EXPECT_TRUE(ChangeSetting(Edit{Field::ProjectName, std::string{"Lost"}}).IsErr());
    EXPECT_EQ(settings.ProjectName(), "Foundry");
}

TEST_F(ProductSettingsTest, ViewportAndScalePublishOnlyAfterPreferencesPersist) {
#if defined(_WIN32)
    tests::ScopedEnvVar configHome("APPDATA");
#else
    tests::ScopedEnvVar configHome("XDG_CONFIG_HOME");
#endif
    configHome.Set(directory->Path().string());
    ASSERT_NE(preferences.Load().status, SettingsLoadStatus::DefaultsNoPath);
    Open(Page::General);
    ASSERT_TRUE(ChangeSetting(Edit{Field::UiScale, std::size_t{2}}).IsOk());
    EXPECT_EQ(preferences.Settings().uiScale, ui_runtime::UserScale::Percent150);
    Select(Page::Viewport);
    for (const auto& [field, value] : std::array{
             std::pair{Field::MoveSpeed, 9.0F}, std::pair{Field::BoostMultiplier, 2.0F},
             std::pair{Field::MouseSensitivity, 0.003F}, std::pair{Field::WheelMultiplier, 1.5F},
             std::pair{Field::MinMoveSpeed, 7.0F}, std::pair{Field::MaxMoveSpeed, 8.0F}}) {
        ASSERT_TRUE(ChangeSetting(Edit{field, value}).IsOk());
    }
    auto nonFinite = ChangeSetting(Edit{Field::MoveSpeed, std::numeric_limits<float>::infinity()});
    ASSERT_TRUE(nonFinite.IsErr());
    EXPECT_EQ(nonFinite.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_FLOAT_EQ(camera.moveSpeed, 8);
    EXPECT_FLOAT_EQ(camera.boostMultiplier, 2);
    EXPECT_FLOAT_EQ(camera.mouseSensitivity, 0.003F);
    EXPECT_FLOAT_EQ(camera.speedAdjustFactor, 1.5F);
    EXPECT_FLOAT_EQ(camera.minMoveSpeed, 7);
    EXPECT_FLOAT_EQ(camera.maxMoveSpeed, 8);
    ASSERT_TRUE(ChangeSetting(Edit{Field::MaxMoveSpeed, 2.0F}).IsOk());
    EXPECT_GT(camera.maxMoveSpeed, camera.minMoveSpeed);
    EXPECT_EQ(camera.moveSpeed, camera.maxMoveSpeed);
    auto path = ResolveSettingsPath().Unwrap();
    auto saved = editor_framework::LoadSettings(path);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().uiScale, ui_runtime::UserScale::Percent150);
    EXPECT_EQ(saved.Unwrap().viewportCamera.maxMoveSpeed, camera.maxMoveSpeed);
    EXPECT_EQ(saved.Unwrap().viewportCamera.minMoveSpeed, camera.minMoveSpeed);
    EXPECT_EQ(saved.Unwrap().viewportCamera.moveSpeed, camera.moveSpeed);
    ASSERT_TRUE(ChangeSetting(ResetPage{}).IsOk());
    EXPECT_FALSE(State().canResetPage);
    EXPECT_FLOAT_EQ(camera.moveSpeed, 5);
    ASSERT_TRUE(std::filesystem::remove(path));
    ASSERT_TRUE(std::filesystem::create_directory(path));
    EXPECT_TRUE(ChangeSetting(Edit{Field::MoveSpeed, 10.0F}).IsErr());
    EXPECT_FLOAT_EQ(camera.moveSpeed, 5);
    EXPECT_FLOAT_EQ(preferences.Settings().viewportCamera.moveSpeed, 5);
    Select(Page::General);
    EXPECT_TRUE(ChangeSetting(ResetPage{}).IsErr());
    EXPECT_EQ(preferences.Settings().uiScale, ui_runtime::UserScale::Percent150);
}

TEST_F(ProductSettingsTest, LightmapControlsEditAndUndoTheAuthorSceneOnly) {
    core::TypeRegistry types;
    ecs::World components;
    scene::World world{components};
    scene::Serializer serializer{types};
    editor_framework::CommandStack stack;
    auto document = SceneDocument::Create(SceneDocumentSource::Unsaved("Room.ductscene"), world,
                                          serializer, stack, project.contentRoot, 1, true);
    ASSERT_TRUE(document.IsOk()) << FormatError(document.GetError());
    settings = ProductSettings{&project, {}};
    Open(Page::Project);
    const auto withoutAuthor = Fields();
    EXPECT_EQ(std::ranges::find(withoutAuthor, Field::LightmapDensity, &FieldModel::field),
              withoutAuthor.end());
    auto& author = *document.Unwrap();
    const auto fields = settings.ProjectFields(preferences, camera, &author);
    EXPECT_FLOAT_EQ(std::get<Number>(Find(fields, Field::LightmapDensity).control).value, 16.F);
    const auto quality = std::get<Choice>(Find(fields, Field::LightmapQuality).control);
    ASSERT_EQ(quality.options.size(), 2U);
    EXPECT_EQ(quality.options[quality.selected].label, "Final");

    const auto apply = [&](Edit edit) {
        return settings.Commit({.change = edit}, preferences, camera, &author);
    };
    ASSERT_TRUE(apply({Field::LightmapDensity, 24.F}).IsOk());
    ASSERT_TRUE(apply({Field::LightmapPageEdge, 3072.F}).IsOk());
    EXPECT_EQ(world.GetLightmapBakeSettings(), (scene::LightmapBakeSettings{24.F, 3072}));
    EXPECT_TRUE(apply({Field::LightmapPageEdge, 3.5F}).IsErr());
    ASSERT_TRUE(apply({Field::LightmapQuality, std::size_t{0}}).IsOk());
    EXPECT_EQ(world.GetLightmapBakeSettings().quality, scene::LightmapQuality::Preview);
    ASSERT_TRUE(stack.Undo(author.CommandContext()).IsOk());
    EXPECT_EQ(world.GetLightmapBakeSettings().quality, scene::LightmapQuality::Final);
    ASSERT_TRUE(stack.Undo(author.CommandContext()).IsOk());
    ASSERT_TRUE(stack.Undo(author.CommandContext()).IsOk());
    EXPECT_EQ(world.GetLightmapBakeSettings(), scene::LightmapBakeSettings{});
}

} // namespace
} // namespace duct::editor
