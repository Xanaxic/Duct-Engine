#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/project_id.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::core::ProjectId;
using duct::editor_framework::EditorBuiltInDefaultLayoutDesc;
using duct::editor_framework::EditorLayoutLoadDesc;
using duct::editor_framework::EditorLayoutLoadReport;
using duct::editor_framework::EditorLayoutManager;
using duct::editor_framework::EditorLayoutProjectScope;
using duct::editor_framework::EditorLayoutSaveDesc;
using duct::editor_framework::EditorPanelContext;
using duct::editor_framework::EditorPanelDesc;
using duct::editor_framework::EditorPanelRegistry;
using duct::editor_framework::IEditorPanel;

class LayoutTestPanel final : public IEditorPanel {
  public:
    LayoutTestPanel(std::string stableName, std::string displayTitle)
        : stableName_(std::move(stableName)), displayTitle_(std::move(displayTitle)) {
        desc_.stableName = stableName_;
        desc_.displayTitle = displayTitle_;
    }

    [[nodiscard]] auto Desc() const noexcept -> const EditorPanelDesc& override { return desc_; }
    auto Draw(EditorPanelContext&) -> duct::Result<void> override {
        const std::string label = displayTitle_ + "###" + stableName_;
        ImGui::Begin(label.c_str());
        ImGui::TextUnformatted("layout test panel");
        ImGui::End();
        return duct::Result<void>::Ok();
    }

  private:
    std::string stableName_;
    std::string displayTitle_;
    EditorPanelDesc desc_{};
};

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* px = nullptr;
        int w = 0;
        int h = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2(100.0f, 100.0f);
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
    }
    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::SetCurrentContext(ctx_);
            ImGui::EndFrame();
            ImGui::DestroyContext(ctx_);
        }
    }
    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;
    ImGuiContextGuard(ImGuiContextGuard&&) = delete;
    auto operator=(ImGuiContextGuard&&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

/// Temp dir RAII guard for layout file tests.
class TempDir {
  public:
    TempDir() {
        const auto stamp =
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        path_ = std::filesystem::temp_directory_path() / ("duct_layout_test_" + stamp);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    auto operator=(const TempDir&) -> TempDir& = delete;
    [[nodiscard]] auto Path() const -> const std::filesystem::path& { return path_; }

  private:
    std::filesystem::path path_;
};

void WriteFile(const std::filesystem::path& path, std::string_view content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    f.close();
}

void RegisterDefaultLayoutTestPanels(EditorPanelRegistry& panels) {
    ASSERT_TRUE(
        panels.Register(std::make_unique<LayoutTestPanel>("duct.viewport", "Viewport")).IsOk());
    ASSERT_TRUE(
        panels.Register(std::make_unique<LayoutTestPanel>("duct.hierarchy", "Scene Hierarchy"))
            .IsOk());
    ASSERT_TRUE(
        panels.Register(std::make_unique<LayoutTestPanel>("duct.inspector", "Inspector")).IsOk());
    ASSERT_TRUE(
        panels.Register(std::make_unique<LayoutTestPanel>("duct.project", "Project")).IsOk());
}

void ApplyBuiltInDefaultLayoutForTest(EditorLayoutManager& mgr, const EditorPanelRegistry& panels) {
    ImGui::Begin("Workspace###layout_test_workspace");
    const ImGuiID dockspaceId = ImGui::GetID("duct.editor.main_dockspace");
    ImGui::DockSpace(dockspaceId, ImVec2{100.0F, 100.0F}, ImGuiDockNodeFlags_None);

    auto result =
        mgr.ApplyDockBuilderLayout(EditorBuiltInDefaultLayoutDesc{.dockspaceId = dockspaceId,
                                                                  .dockspaceWidth = 100.0F,
                                                                  .dockspaceHeight = 100.0F,
                                                                  .panels = &panels});
    ImGui::End();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

} // namespace

// ---- io.IniFilename disabled ----

TEST(EditorLayoutManager, LoadDisablesImGuiAutoIni) {
    ImGuiContextGuard guard;
    // ImGui sets a default IniFilename; verify it's non-null before Load.
    EXPECT_NE(ImGui::GetIO().IniFilename, nullptr);

    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    desc.globalUserLayoutPath = ""; // no files -> built-in default
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    EXPECT_EQ(ImGui::GetIO().IniFilename, nullptr);
}

// ---- Load priority: built-in default when no files ----

TEST(EditorLayoutManager, LoadNoFilesReturnsBuiltInDefault) {
    ImGuiContextGuard guard;
    TempDir tmp;
    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    desc.globalUserLayoutPath = tmp.Path() / "nonexistent.ini";
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().source, EditorLayoutLoadReport::Source::BuiltInDefault);
    EXPECT_FALSE(result.Unwrap().loaded);
}

// ---- Load priority: global user layout ----

TEST(EditorLayoutManager, LoadGlobalUserLayoutWhenPresent) {
    ImGuiContextGuard guard;
    TempDir tmp;
    const auto globalPath = tmp.Path() / "global" / "layout.ini";
    WriteFile(globalPath, "[Window][Test###test]\nPos=10,10\nSize=100,100\n");

    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    desc.globalUserLayoutPath = globalPath;
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().source, EditorLayoutLoadReport::Source::GlobalUser);
    EXPECT_TRUE(result.Unwrap().loaded);
}

// ---- Load priority: user project > global user ----

TEST(EditorLayoutManager, LoadUserProjectBeatsGlobalUser) {
    ImGuiContextGuard guard;
    TempDir tmp;
    const auto userProjectPath = tmp.Path() / "project" / "layout.ini";
    const auto globalPath = tmp.Path() / "global" / "layout.ini";
    WriteFile(userProjectPath, "[Window][Project###proj]\nPos=1,1\nSize=50,50\n");
    WriteFile(globalPath, "[Window][Global###glob]\nPos=2,2\nSize=60,60\n");

    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    desc.projectScope = EditorLayoutProjectScope{
        .projectId = ProjectId::Null(),
        .projectRoot = tmp.Path(),
        .projectRecommendedLayoutPath = tmp.Path() / "recommended.ini",
        .userProjectLayoutPath = userProjectPath,
    };
    desc.globalUserLayoutPath = globalPath;
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().source, EditorLayoutLoadReport::Source::UserProject);
}

// ---- Load priority: project-recommended > global user ----

TEST(EditorLayoutManager, LoadProjectRecommendedBeatsGlobalUser) {
    ImGuiContextGuard guard;
    TempDir tmp;
    const auto recommendedPath = tmp.Path() / "recommended" / "default_layout.ini";
    const auto globalPath = tmp.Path() / "global" / "layout.ini";
    WriteFile(recommendedPath, "[Window][Rec###rec]\nPos=3,3\nSize=70,70\n");
    WriteFile(globalPath, "[Window][Global###glob]\nPos=4,4\nSize=80,80\n");

    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    desc.projectScope = EditorLayoutProjectScope{
        .projectId = ProjectId::Null(),
        .projectRoot = tmp.Path(),
        .projectRecommendedLayoutPath = recommendedPath,
        .userProjectLayoutPath = tmp.Path() / "no_user_project.ini", // does not exist
    };
    desc.globalUserLayoutPath = globalPath;
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().source, EditorLayoutLoadReport::Source::ProjectRecommended);
}

// ---- Degradation: corrupt user project -> fall through to global ----

TEST(EditorLayoutManager, LoadCorruptUserProjectFallsThroughToGlobal) {
    ImGuiContextGuard guard;
    TempDir tmp;
    // Write a file that exists but is empty (treated as "not loadable" by
    // FileExistsAndNonEmpty check — empty files are skipped).
    const auto userProjectPath = tmp.Path() / "project" / "layout.ini";
    WriteFile(userProjectPath, ""); // empty
    const auto globalPath = tmp.Path() / "global" / "layout.ini";
    WriteFile(globalPath, "[Window][Global###glob]\nPos=5,5\nSize=90,90\n");

    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    desc.projectScope = EditorLayoutProjectScope{
        .projectId = ProjectId::Null(),
        .projectRoot = tmp.Path(),
        .projectRecommendedLayoutPath = tmp.Path() / "no_recommended.ini",
        .userProjectLayoutPath = userProjectPath,
    };
    desc.globalUserLayoutPath = globalPath;
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().source, EditorLayoutLoadReport::Source::GlobalUser);
}

// ---- forceBuiltInDefault skips all files ----

TEST(EditorLayoutManager, LoadForceBuiltInDefaultSkipsFiles) {
    ImGuiContextGuard guard;
    TempDir tmp;
    const auto globalPath = tmp.Path() / "global" / "layout.ini";
    WriteFile(globalPath, "[Window][Global###glob]\nPos=6,6\nSize=100,100\n");

    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    desc.globalUserLayoutPath = globalPath;
    desc.forceBuiltInDefault = true;
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().source, EditorLayoutLoadReport::Source::BuiltInDefault);
    EXPECT_FALSE(result.Unwrap().loaded);
}

// ---- Save writes a file ----

TEST(EditorLayoutManager, SaveWritesFile) {
    ImGuiContextGuard guard;
    TempDir tmp;
    const auto savePath = tmp.Path() / "save" / "layout.ini";

    EditorLayoutManager mgr;
    EditorLayoutSaveDesc desc{};
    desc.globalUserLayoutPath = savePath;
    desc.target = EditorLayoutSaveDesc::Target::GlobalUser;
    auto result = mgr.Save(desc);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    std::error_code ec;
    ASSERT_TRUE(std::filesystem::exists(savePath, ec));
    EXPECT_GT(std::filesystem::file_size(savePath, ec), 0u);
}

// ---- Save requires projectScope for UserProject target ----

TEST(EditorLayoutManager, SaveUserProjectWithoutScopeReturnsErr) {
    ImGuiContextGuard guard;
    EditorLayoutManager mgr;
    EditorLayoutSaveDesc desc{};
    desc.target = EditorLayoutSaveDesc::Target::UserProject;
    auto result = mgr.Save(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

// ---- Save -> Load round-trip ----

TEST(EditorLayoutManager, SaveLoadRoundTrip) {
    ImGuiContextGuard guard;
    TempDir tmp;
    const auto savePath = tmp.Path() / "roundtrip" / "layout.ini";

    EditorLayoutManager mgr;

    // Save current (empty) state.
    EditorLayoutSaveDesc saveDesc{};
    saveDesc.globalUserLayoutPath = savePath;
    saveDesc.target = EditorLayoutSaveDesc::Target::GlobalUser;
    ASSERT_TRUE(mgr.Save(saveDesc).IsOk());

    // Load it back.
    EditorLayoutLoadDesc loadDesc{};
    loadDesc.globalUserLayoutPath = savePath;
    auto loadResult = mgr.Load(loadDesc);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetMessage();
    EXPECT_EQ(loadResult.Unwrap().source, EditorLayoutLoadReport::Source::GlobalUser);
    EXPECT_TRUE(loadResult.Unwrap().loaded);
}

// ---- ResetToBuiltInDefault clears ini settings ----

TEST(EditorLayoutManager, ResetToBuiltInDefaultSucceeds) {
    ImGuiContextGuard guard;
    EditorLayoutManager mgr;
    auto result = mgr.ResetToBuiltInDefault();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(EditorLayoutManager, ApplyDockBuilderLayoutRejectsZeroDockspaceId) {
    ImGuiContextGuard guard;
    EditorPanelRegistry panels;
    ASSERT_TRUE(
        panels.Register(std::make_unique<LayoutTestPanel>("duct.viewport", "Viewport")).IsOk());

    EditorLayoutManager mgr;
    auto result = mgr.ApplyDockBuilderLayout(EditorBuiltInDefaultLayoutDesc{
        .dockspaceId = 0, .dockspaceWidth = 100.0F, .dockspaceHeight = 100.0F, .panels = &panels});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(EditorLayoutManager, ApplyDockBuilderLayoutRejectsZeroDockspaceSize) {
    ImGuiContextGuard guard;
    EditorPanelRegistry panels;
    ASSERT_TRUE(
        panels.Register(std::make_unique<LayoutTestPanel>("duct.viewport", "Viewport")).IsOk());

    ImGui::Begin("Workspace###layout_test_workspace");
    const ImGuiID dockspaceId = ImGui::GetID("duct.editor.main_dockspace");
    ImGui::DockSpace(dockspaceId, ImVec2{100.0F, 100.0F}, ImGuiDockNodeFlags_None);

    EditorLayoutManager mgr;
    auto result =
        mgr.ApplyDockBuilderLayout(EditorBuiltInDefaultLayoutDesc{.dockspaceId = dockspaceId,
                                                                  .dockspaceWidth = 0.0F,
                                                                  .dockspaceHeight = 100.0F,
                                                                  .panels = &panels});
    ImGui::End();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(EditorLayoutManager, ApplyDockBuilderLayoutUsesRegisteredStableLabels) {
    ImGuiContextGuard guard;
    EditorPanelRegistry panels;
    ASSERT_TRUE(
        panels.Register(std::make_unique<LayoutTestPanel>("duct.hierarchy", "Scene Hierarchy"))
            .IsOk());

    auto stableLabel = panels.StableLabel("duct.hierarchy");
    ASSERT_TRUE(stableLabel.IsOk()) << stableLabel.GetMessage();
    EXPECT_EQ(stableLabel.Unwrap(), "Scene Hierarchy###duct.hierarchy");

    ImGui::GetIO().ConfigDebugIniSettings = true;
    ImGui::Begin("Workspace###layout_test_workspace");
    const ImGuiID dockspaceId = ImGui::GetID("duct.editor.main_dockspace");
    ImGui::DockSpace(dockspaceId, ImVec2{100.0F, 100.0F}, ImGuiDockNodeFlags_None);

    EditorLayoutManager mgr;
    auto result =
        mgr.ApplyDockBuilderLayout(EditorBuiltInDefaultLayoutDesc{.dockspaceId = dockspaceId,
                                                                  .dockspaceWidth = 100.0F,
                                                                  .dockspaceHeight = 100.0F,
                                                                  .panels = &panels});
    ImGui::End();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const ImGuiDockNode* rootNode = ImGui::DockBuilderGetNode(dockspaceId);
    ASSERT_NE(rootNode, nullptr);
    EXPECT_FLOAT_EQ(rootNode->Size.x, 100.0F);
    EXPECT_FLOAT_EQ(rootNode->Size.y, 100.0F);

    constexpr std::string_view kStableLabel = "Scene Hierarchy###duct.hierarchy";
    ImGuiWindowSettings* settings = nullptr;
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    for (ImGuiWindowSettings* candidate = ctx->SettingsWindows.begin(); candidate != nullptr;
         candidate = ctx->SettingsWindows.next_chunk(candidate)) {
        if (candidate->GetName() == kStableLabel) {
            settings = candidate;
            break;
        }
    }
    ASSERT_NE(settings, nullptr);
    EXPECT_NE(settings->DockId, 0u);
}

// ---- BuildDefaultLayoutIni returns non-empty blob ----

TEST(EditorLayoutManager, BuildDefaultLayoutIniReturnsNonEmpty) {
    ImGuiContextGuard guard;
    EditorLayoutManager mgr;
    EditorPanelRegistry panels;
    RegisterDefaultLayoutTestPanels(panels);
    ApplyBuiltInDefaultLayoutForTest(mgr, panels);

    auto result = mgr.BuildDefaultLayoutIni();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(result.Unwrap().empty());
}

TEST(EditorLayoutManager, BuildDefaultLayoutIniWithoutAppliedDefaultReturnsErr) {
    ImGuiContextGuard guard;
    EditorLayoutManager mgr;
    auto result = mgr.BuildDefaultLayoutIni();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

// ---- WriteProjectRecommendedDefaultLayout creates file ----

TEST(EditorLayoutManager, WriteProjectRecommendedDefaultLayoutCreatesFile) {
    ImGuiContextGuard guard;
    TempDir tmp;
    EditorLayoutManager mgr;
    EditorPanelRegistry panels;
    RegisterDefaultLayoutTestPanels(panels);
    ApplyBuiltInDefaultLayoutForTest(mgr, panels);

    auto result = mgr.WriteProjectRecommendedDefaultLayout(tmp.Path());
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    const auto expectedPath = tmp.Path() / ".duct" / "editor" / "default_layout.ini";
    std::error_code ec;
    ASSERT_TRUE(std::filesystem::exists(expectedPath, ec));
    EXPECT_GT(std::filesystem::file_size(expectedPath, ec), 0u);
}

// ---- Load without ImGui context returns Err ----

TEST(EditorLayoutManager, LoadWithoutContextReturnsErr) {
    ImGui::SetCurrentContext(nullptr);
    EditorLayoutManager mgr;
    EditorLayoutLoadDesc desc{};
    auto result = mgr.Load(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}
