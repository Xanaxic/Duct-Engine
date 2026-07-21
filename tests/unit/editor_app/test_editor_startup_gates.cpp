#include "editor-app/app/bootstrap/editor_startup_gates.h"

#include "engine/application/startup_gates.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using duct::app::StartupGateSpec;

constexpr std::array<std::pair<std::string_view, std::string_view>, 18> kExpectedGates{{
    {"bootstrap.validate_workspace_request", "Validating project request"},
    {"app.load_project_snapshot", "Loading project manifest"},
    {"app.load_engine_config", "Loading engine configuration"},
    {"app.resolve_engine_resources", "Resolving engine resources"},
    {"app.initialize_profiler", "Initializing diagnostics"},
    {"app.initialize_platform", "Initializing platform services"},
    {"app.create_workspace_window", "Creating workspace window"},
    {"app.create_rhi_device", "Initializing render device"},
    {"app.mount_engine_resources", "Mounting engine resources"},
    {"app.mount_project_content", "Mounting project content"},
    {"app.initialize_runtime_services", "Starting runtime services"},
    {"app.create_gpu_runtime", "Creating GPU runtime"},
    {"editor.load_shader_packages", "Loading shader packages"},
    {"editor.create_render_runtime", "Creating render pipelines"},
    {"editor.initialize_document_services", "Initializing document services"},
    {"editor.open_startup_scene", "Opening startup scene"},
    {"editor.initialize_workspace_model", "Initializing editor workspace"},
    {"workspace.complete_startup_handoff", "Preparing workspace"},
}};

TEST(EditorStartupGates, OwnerAccessorsReferenceTheirOrderedSegments) {
    const auto applicationGates = duct::app::ApplicationCreateStartupGates();
    ASSERT_EQ(applicationGates.size(), 11U);
    EXPECT_EQ(&duct::app::ApplicationLoadProjectSnapshotGate(), &applicationGates[0]);
    EXPECT_EQ(&duct::app::ApplicationLoadEngineConfigGate(), &applicationGates[1]);
    EXPECT_EQ(&duct::app::ApplicationResolveEngineResourcesGate(), &applicationGates[2]);
    EXPECT_EQ(&duct::app::ApplicationInitializeProfilerGate(), &applicationGates[3]);
    EXPECT_EQ(&duct::app::ApplicationInitializePlatformGate(), &applicationGates[4]);
    EXPECT_EQ(&duct::app::ApplicationCreateWorkspaceWindowGate(), &applicationGates[5]);
    EXPECT_EQ(&duct::app::ApplicationCreateRhiDeviceGate(), &applicationGates[6]);
    EXPECT_EQ(&duct::app::ApplicationMountEngineResourcesGate(), &applicationGates[7]);
    EXPECT_EQ(&duct::app::ApplicationMountProjectContentGate(), &applicationGates[8]);
    EXPECT_EQ(&duct::app::ApplicationInitializeRuntimeServicesGate(), &applicationGates[9]);
    EXPECT_EQ(&duct::app::ApplicationCreateGpuRuntimeGate(), &applicationGates[10]);

    const auto editorGates = duct::editor::EditorRenderPathStartupGates();
    ASSERT_EQ(editorGates.size(), 5U);
    EXPECT_EQ(&duct::editor::EditorLoadShaderPackagesGate(), &editorGates[0]);
    EXPECT_EQ(&duct::editor::EditorCreateRenderRuntimeGate(), &editorGates[1]);
    EXPECT_EQ(&duct::editor::EditorInitializeDocumentServicesGate(), &editorGates[2]);
    EXPECT_EQ(&duct::editor::EditorOpenStartupSceneGate(), &editorGates[3]);
    EXPECT_EQ(&duct::editor::EditorInitializeWorkspaceModelGate(), &editorGates[4]);
}

TEST(EditorStartupGates, ProductPlanAndTextCatalogMatchTheStableEighteenGateContract) {
    auto planResult = duct::editor::BuildEditorProductStartupPlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const std::vector<StartupGateSpec>& plan = planResult.Unwrap();
    ASSERT_EQ(plan.size(), kExpectedGates.size());

    const auto catalog = duct::editor::EditorStartupTextCatalog();
    ASSERT_EQ(catalog.size(), kExpectedGates.size());
    ASSERT_TRUE(duct::editor::ValidateEditorStartupTextCatalog(plan).IsOk());

    for (std::size_t index = 0; index < kExpectedGates.size(); ++index) {
        EXPECT_EQ(plan[index].id.Value(), kExpectedGates[index].first) << "gate index " << index;
        EXPECT_EQ(catalog[index].gate.get().id, plan[index].id) << "catalog index " << index;
        EXPECT_EQ(catalog[index].text, kExpectedGates[index].second) << "catalog index " << index;

        auto text = duct::editor::FindEditorStartupText(plan[index].id);
        ASSERT_TRUE(text.IsOk()) << text.GetError().Message();
        EXPECT_EQ(text.Unwrap(), kExpectedGates[index].second);
    }

    for (std::size_t left = 0; left < catalog.size(); ++left) {
        EXPECT_FALSE(catalog[left].text.empty());
        for (std::size_t right = left + 1; right < catalog.size(); ++right) {
            EXPECT_NE(catalog[left].gate.get().id, catalog[right].gate.get().id);
        }
    }
}

TEST(EditorStartupGates, TextCatalogRejectsAnUnmappedFrozenPlanGate) {
    auto unknownId = duct::app::StartupGateId::Parse("editor.unknown_gate");
    ASSERT_TRUE(unknownId.IsOk()) << unknownId.GetError().Message();
    const std::array<StartupGateSpec, 1> plan{{StartupGateSpec{
        .id = std::move(unknownId).Unwrap(),
    }}};

    auto validation = duct::editor::ValidateEditorStartupTextCatalog(plan);
    ASSERT_TRUE(validation.IsErr());
    EXPECT_EQ(validation.GetError().Code(), duct::ErrorCode::InvalidData);

    auto text = duct::editor::FindEditorStartupText(plan[0].id);
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
