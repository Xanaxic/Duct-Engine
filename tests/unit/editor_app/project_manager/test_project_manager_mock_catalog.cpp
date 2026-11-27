#include "editor-app/app/manager/project_manager/mock/project_manager_mock_catalog.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace {

using namespace duct::editor;

void ExpectTag(const project_manager::TagView& tag, std::string_view label,
               project_manager::TagTone tone = project_manager::TagTone::Neutral) {
    EXPECT_EQ(tag.label, label);
    EXPECT_EQ(tag.tone, tone);
}

} // namespace

TEST(ProjectManagerMockCatalog, PreservesExactApprovedProjectFixture) {
    const auto content = project_manager::MockContentView();
    ASSERT_TRUE(project_manager::ValidateContentView(content).IsOk());
    ASSERT_EQ(content.projects.size(), 5U);

    const auto& ocean = content.projects[0];
    EXPECT_EQ(ocean.stableId, "preview.project.fft_ocean");
    EXPECT_EQ(ocean.name, "FFT Ocean");
    EXPECT_EQ(ocean.path, R"(D:\project\FFT OCEAN)");
    EXPECT_EQ(ocean.meta, "Duct 0.1.0-dev   |   Edited 2026-07-02 11:45");
    EXPECT_TRUE(ocean.status.empty());
    EXPECT_TRUE(ocean.favorite);
    EXPECT_FALSE(ocean.missingPath);
    ASSERT_EQ(ocean.tags.size(), 3U);
    ExpectTag(ocean.tags[0], "C++");
    ExpectTag(ocean.tags[1], "Vulkan");
    ExpectTag(ocean.tags[2], "WIP", project_manager::TagTone::Warning);
    EXPECT_EQ(ocean.engineVersion, "0.1.0-dev");
    EXPECT_EQ(ocean.created, "2026-06-18");
    EXPECT_EQ(ocean.lastEdited, "2026-07-02");
    EXPECT_EQ(ocean.projectType, "C++ Project");

    const auto& material = content.projects[1];
    EXPECT_EQ(material.stableId, "preview.project.material_lab");
    EXPECT_EQ(material.name, "Material Lab");
    EXPECT_EQ(material.path, R"(D:\duct\samples\material_lab)");
    EXPECT_EQ(material.meta, "Duct 0.1.0-dev   |   Edited 2026-07-01 15:28");
    EXPECT_TRUE(material.status.empty());
    EXPECT_FALSE(material.favorite);
    EXPECT_FALSE(material.missingPath);
    ASSERT_EQ(material.tags.size(), 3U);
    ExpectTag(material.tags[0], "C++");
    ExpectTag(material.tags[1], "Vulkan");
    ExpectTag(material.tags[2], "Sample", project_manager::TagTone::Info);
    EXPECT_EQ(material.engineVersion, "0.1.0-dev");
    EXPECT_EQ(material.created, "2026-06-20");
    EXPECT_EQ(material.lastEdited, "2026-07-01");
    EXPECT_EQ(material.projectType, "C++ Project");

    const auto& sandbox = content.projects[2];
    EXPECT_EQ(sandbox.stableId, "preview.project.duct_sandbox");
    EXPECT_EQ(sandbox.name, "Duct Sandbox");
    EXPECT_EQ(sandbox.path, R"(D:\duct\sandbox)");
    EXPECT_EQ(sandbox.meta, "Duct 0.1.0-dev   |   Edited 2026-06-29 18:02");
    EXPECT_TRUE(sandbox.status.empty());
    EXPECT_FALSE(sandbox.favorite);
    EXPECT_FALSE(sandbox.missingPath);
    ASSERT_EQ(sandbox.tags.size(), 4U);
    ExpectTag(sandbox.tags[0], "C++");
    ExpectTag(sandbox.tags[1], "Vulkan");
    ExpectTag(sandbox.tags[2], "Jolt");
    ExpectTag(sandbox.tags[3], "WIP", project_manager::TagTone::Warning);
    EXPECT_EQ(sandbox.engineVersion, "0.1.0-dev");
    EXPECT_EQ(sandbox.created, "2026-06-10");
    EXPECT_EQ(sandbox.lastEdited, "2026-06-29");
    EXPECT_EQ(sandbox.projectType, "C++ Project");

    const auto& desert = content.projects[3];
    EXPECT_EQ(desert.stableId, "preview.project.desert_test");
    EXPECT_EQ(desert.name, "Desert Test");
    EXPECT_EQ(desert.path, R"(D:\project\Desert Test)");
    EXPECT_EQ(desert.meta, "Duct 0.0.9   |   Edited 2026-06-20 09:11");
    EXPECT_EQ(desert.status, "Needs Upgrade");
    EXPECT_EQ(desert.statusTone, project_manager::TagTone::Warning);
    EXPECT_FALSE(desert.favorite);
    EXPECT_FALSE(desert.missingPath);
    EXPECT_TRUE(desert.tags.empty());
    EXPECT_EQ(desert.engineVersion, "0.0.9");
    EXPECT_EQ(desert.created, "2026-05-30");
    EXPECT_EQ(desert.lastEdited, "2026-06-20");
    EXPECT_EQ(desert.projectType, "C++ Project");

    const auto& old = content.projects[4];
    EXPECT_EQ(old.stableId, "preview.project.old_prototype");
    EXPECT_EQ(old.name, "Old Prototype");
    EXPECT_EQ(old.path, R"(D:\backup\old_prototype)");
    EXPECT_EQ(old.meta, "Duct 0.0.7   |   Edited 2026-05-11 22:17");
    EXPECT_EQ(old.status, "Missing Path");
    EXPECT_EQ(old.statusTone, project_manager::TagTone::Error);
    EXPECT_FALSE(old.favorite);
    EXPECT_TRUE(old.missingPath);
    EXPECT_TRUE(old.tags.empty());
    EXPECT_EQ(old.engineVersion, "0.0.7");
    EXPECT_EQ(old.created, "2026-04-01");
    EXPECT_EQ(old.lastEdited, "2026-05-11");
    EXPECT_EQ(old.projectType, "C++ Project");
}

TEST(ProjectManagerMockCatalog, ExplicitlySupportsEveryApprovedPreviewCapability) {
    const auto capabilities = project_manager::MockContentView().capabilities;

    EXPECT_TRUE(capabilities.newProject);
    EXPECT_TRUE(capabilities.importProject);
    EXPECT_TRUE(capabilities.scanFolder);
    EXPECT_TRUE(capabilities.openProject);
    EXPECT_TRUE(capabilities.openProjectFolder);
    EXPECT_TRUE(capabilities.duplicateProject);
    EXPECT_TRUE(capabilities.renameProject);
    EXPECT_TRUE(capabilities.saveProjectAsTemplate);
    EXPECT_TRUE(capabilities.removeProject);
    EXPECT_TRUE(capabilities.createProject);
    EXPECT_TRUE(capabilities.openTemplateFolder);
    EXPECT_TRUE(capabilities.deleteTemplate);
    EXPECT_TRUE(capabilities.checkForUpdates);
}

TEST(ProjectManagerMockCatalog, EmptyAndIndexErrorScenariosDoNotSynthesizeProjectRows) {
    const auto empty =
        project_manager::PreviewContentView(project_manager::PreviewScenario::ProjectsEmpty);
    const auto indexError =
        project_manager::PreviewContentView(project_manager::PreviewScenario::RecentIndexError);

    ASSERT_TRUE(empty.IsOk()) << empty.GetError().Message();
    ASSERT_TRUE(indexError.IsOk()) << indexError.GetError().Message();
    EXPECT_TRUE(empty.Unwrap().projects.empty());
    EXPECT_TRUE(indexError.Unwrap().projects.empty());
    EXPECT_EQ(empty.Unwrap().templates.size(), project_manager::MockContentView().templates.size());
    EXPECT_EQ(indexError.Unwrap().templates.size(),
              project_manager::MockContentView().templates.size());
}

TEST(ProjectManagerMockCatalog, PreservesExactApprovedTemplateFixture) {
    const auto content = project_manager::MockContentView();
    ASSERT_EQ(content.templates.size(), 5U);

    constexpr std::array expectedIds{
        "preview.template.empty_project",   "preview.template.basic_3d",
        "preview.template.material_lab",    "preview.template.first_person",
        "preview.template.physics_sandbox",
    };
    constexpr std::array expectedNames{"Empty Project", "Basic 3D", "Material Lab", "First Person",
                                       "Physics Sandbox"};
    for (std::size_t index = 0; index < content.templates.size(); ++index) {
        EXPECT_EQ(content.templates[index].stableId, expectedIds[index]);
        EXPECT_EQ(content.templates[index].name, expectedNames[index]);
        EXPECT_EQ(content.templates[index].engineVersion, "Duct 0.1+");
        EXPECT_EQ(content.templates[index].tags.size(), 2U);
        EXPECT_EQ(content.templates[index].includes.size(), 4U);
        EXPECT_EQ(content.templates[index].includes.back(), "Project manifest");
    }

    const auto& empty = content.templates[0];
    EXPECT_EQ(empty.category, "Built-in Template");
    EXPECT_EQ(empty.descriptionLine1, "Clean project with an empty");
    EXPECT_EQ(empty.descriptionLine2, "default scene.");
    EXPECT_EQ(empty.source, project_manager::TemplateSource::BuiltIn);
    ExpectTag(empty.tags[0], "Built-in", project_manager::TagTone::Warning);
    ExpectTag(empty.tags[1], "Duct 0.1+");
    EXPECT_EQ(empty.includes[0], "Empty default scene");
    EXPECT_EQ(empty.includes[1], "Content and Config directories");
    EXPECT_EQ(empty.includes[2], "Default engine configuration");

    const auto& basic = content.templates[1];
    EXPECT_EQ(basic.category, "Built-in Template");
    EXPECT_EQ(basic.descriptionLine1, "Starter scene with camera, light,");
    EXPECT_EQ(basic.descriptionLine2, "and test geometry.");
    EXPECT_EQ(basic.source, project_manager::TemplateSource::BuiltIn);
    ExpectTag(basic.tags[0], "Built-in", project_manager::TagTone::Warning);
    ExpectTag(basic.tags[1], "Duct 0.1+");
    EXPECT_EQ(basic.includes[0], "Camera and directional light");
    EXPECT_EQ(basic.includes[1], "Primitive test scene");
    EXPECT_EQ(basic.includes[2], "Default input profile");

    const auto& material = content.templates[2];
    EXPECT_EQ(material.category, "Built-in Template");
    EXPECT_EQ(material.descriptionLine1, "Focused workspace for shader and");
    EXPECT_EQ(material.descriptionLine2, "material iteration.");
    EXPECT_EQ(material.source, project_manager::TemplateSource::BuiltIn);
    ExpectTag(material.tags[0], "Built-in", project_manager::TagTone::Warning);
    ExpectTag(material.tags[1], "Rendering", project_manager::TagTone::Info);
    EXPECT_EQ(material.includes[0], "Material preview scene");
    EXPECT_EQ(material.includes[1], "Lighting presets");
    EXPECT_EQ(material.includes[2], "Shader sample assets");

    const auto& firstPerson = content.templates[3];
    EXPECT_EQ(firstPerson.category, "Custom Template");
    EXPECT_EQ(firstPerson.descriptionLine1, "Movement, camera, and basic");
    EXPECT_EQ(firstPerson.descriptionLine2, "interaction setup.");
    EXPECT_EQ(firstPerson.source, project_manager::TemplateSource::Custom);
    ExpectTag(firstPerson.tags[0], "Custom");
    ExpectTag(firstPerson.tags[1], "Gameplay", project_manager::TagTone::Success);
    EXPECT_EQ(firstPerson.includes[0], "First-person controller");
    EXPECT_EQ(firstPerson.includes[1], "Input action map");
    EXPECT_EQ(firstPerson.includes[2], "Interaction sample");

    const auto& physics = content.templates[4];
    EXPECT_EQ(physics.category, "Custom Template");
    EXPECT_EQ(physics.descriptionLine1, "Simple testbed for rigid bodies");
    EXPECT_EQ(physics.descriptionLine2, "and scene experiments.");
    EXPECT_EQ(physics.source, project_manager::TemplateSource::Custom);
    ExpectTag(physics.tags[0], "Custom");
    ExpectTag(physics.tags[1], "Jolt", project_manager::TagTone::Success);
    EXPECT_EQ(physics.includes[0], "Rigid-body test scene");
    EXPECT_EQ(physics.includes[1], "Collision layers");
    EXPECT_EQ(physics.includes[2], "Physics debug setup");
}

TEST(ProjectManagerMockCatalog, PreservesExactApprovedSummaryCopy) {
    const auto summary = project_manager::MockContentView().summary;

    EXPECT_EQ(summary.statusEngineText, "Duct Engine 0.1.0-dev");
    EXPECT_EQ(summary.projectCountText, "4 projects indexed");
    EXPECT_EQ(summary.lastScanText, "Last scan: 14:32");
    EXPECT_EQ(summary.updateActionLabel, "Check for Updates");
    EXPECT_EQ(summary.templateCountText, "5 templates available");
    EXPECT_EQ(summary.newProjectEngineText, "Duct 0.1.0-dev");
    EXPECT_EQ(summary.customTemplateEngineText, "Duct 0.1+");
}
