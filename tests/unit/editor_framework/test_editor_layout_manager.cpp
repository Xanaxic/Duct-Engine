#include "engine/ui/editor_framework/editor_layout_manager.h"

#include "engine/ui/editor_framework/editor_panel_registry.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

class NullPanel final : public duct::editor_framework::IEditorPanel {
  public:
    explicit NullPanel(duct::editor_framework::EditorPanelDesc desc) : desc_(desc) {}

    [[nodiscard]] auto Desc() const noexcept
        -> const duct::editor_framework::EditorPanelDesc& override {
        return desc_;
    }

    auto Draw(duct::editor_framework::EditorPanelContext&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

  private:
    duct::editor_framework::EditorPanelDesc desc_;
};

[[nodiscard]] auto TestRoot() -> std::filesystem::path {
    return std::filesystem::temp_directory_path() / "duct_test_editor_layout_manager";
}

void WriteText(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

[[nodiscard]] auto ReadText(const std::filesystem::path& path) -> std::string {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

[[nodiscard]] auto MakeSnapshot() -> duct::editor_framework::EditorLayoutSnapshot {
    return duct::editor_framework::EditorLayoutSnapshot{
        .dockLayout =
            duct::dgui::DguiDockLayoutBlob{
                .nativePayload = "[Docking][Data]\nDockSpace ID=0x00000001 Window=0x00000002\n"},
        .panelStates =
            {
                {.stablePanelId = "duct.viewport", .open = true},
                {.stablePanelId = "duct.inspector", .open = false},
            },
    };
}

[[nodiscard]] auto MakePanels() -> duct::editor_framework::EditorPanelRegistry {
    duct::editor_framework::EditorPanelRegistry panels;
    auto viewport =
        panels.Register(std::make_unique<NullPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.viewport",
            .displayTitle = "Viewport",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Center,
            .openByDefault = true}));
    EXPECT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    auto inspector =
        panels.Register(std::make_unique<NullPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.inspector",
            .displayTitle = "Inspector",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Right,
            .openByDefault = true}));
    EXPECT_TRUE(inspector.IsOk()) << inspector.GetError().Message();
    auto project =
        panels.Register(std::make_unique<NullPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.project",
            .displayTitle = "Project",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Bottom,
            .openByDefault = false}));
    EXPECT_TRUE(project.IsOk()) << project.GetError().Message();
    return panels;
}

} // namespace

TEST(EditorLayoutManager, SaveWritesVersionTwoDuctEnvelope) {
    const auto root = TestRoot();
    std::filesystem::remove_all(root);
    const auto global = root / "global" / "layout.ini";

    duct::editor_framework::EditorLayoutManager layout;
    auto saved = layout.Save(
        duct::editor_framework::EditorLayoutSaveDesc{
            .globalUserLayoutPath = global,
            .target = duct::editor_framework::EditorLayoutSaveDesc::Target::GlobalUser},
        MakeSnapshot());
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    const auto savedText = ReadText(global);
    EXPECT_NE(savedText.find("duct.editor.layout\nversion=2\n"), std::string::npos);
    EXPECT_NE(savedText.find("backend=dear-imgui-docking\n"), std::string::npos);
    EXPECT_NE(savedText.find("panel=duct.viewport|open=1\n"), std::string::npos);
    EXPECT_NE(savedText.find("panel=duct.inspector|open=0\n"), std::string::npos);
    EXPECT_NE(savedText.find("payload_begin\n[Docking][Data]\n"), std::string::npos);
    EXPECT_NE(savedText.find("payload_end\n"), std::string::npos);

    duct::editor_framework::EditorLayoutManager reloaded;
    auto report =
        reloaded.Load(duct::editor_framework::EditorLayoutLoadDesc{.globalUserLayoutPath = global});
    ASSERT_TRUE(report.IsOk()) << report.GetError().Message();
    EXPECT_TRUE(report.Unwrap().loaded);
    EXPECT_EQ(report.Unwrap().source,
              duct::editor_framework::EditorLayoutLoadReport::Source::GlobalUser);
    EXPECT_FALSE(reloaded.NeedsBuiltInDefaultLayout());
}

TEST(EditorLayoutManager, LegacyNativeLayoutReportsRecoveryWithoutOverwritingFile) {
    const auto root = TestRoot();
    std::filesystem::remove_all(root);
    const auto global = root / "layout.ini";
    const std::string legacy = "[Window][Viewport]\nDockId=0x00000001\n";
    WriteText(global, legacy);

    duct::editor_framework::EditorLayoutManager layout;
    auto report =
        layout.Load(duct::editor_framework::EditorLayoutLoadDesc{.globalUserLayoutPath = global});

    ASSERT_TRUE(report.IsOk()) << report.GetError().Message();
    EXPECT_EQ(report.Unwrap().source,
              duct::editor_framework::EditorLayoutLoadReport::Source::BuiltInDefault);
    EXPECT_TRUE(report.Unwrap().recovered);
    EXPECT_EQ(
        report.Unwrap().recoveryReason,
        duct::editor_framework::EditorLayoutLoadReport::RecoveryReason::UnsupportedOrNativeLayout);
    EXPECT_EQ(ReadText(global), legacy);
    EXPECT_TRUE(layout.NeedsBuiltInDefaultLayout());
}

TEST(EditorLayoutManager, InvalidUserLayoutFallsBackToProjectRecommendedLayout) {
    const auto root = TestRoot();
    std::filesystem::remove_all(root);
    const auto userProject = root / "user" / "layout.ini";
    const auto recommended = root / "project" / ".duct" / "editor" / "default_layout.ini";
    WriteText(userProject, "duct.editor.layout\nversion=99\n");

    duct::editor_framework::EditorLayoutManager writer;
    auto wrote = writer.Save(
        duct::editor_framework::EditorLayoutSaveDesc{
            .globalUserLayoutPath = recommended,
            .target = duct::editor_framework::EditorLayoutSaveDesc::Target::GlobalUser},
        MakeSnapshot());
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetError().Message();

    duct::editor_framework::EditorLayoutManager layout;
    auto report = layout.Load(duct::editor_framework::EditorLayoutLoadDesc{
        .projectScope =
            duct::editor_framework::EditorLayoutProjectScope{
                .projectRecommendedLayoutPath = recommended, .userProjectLayoutPath = userProject},
        .globalUserLayoutPath = root / "global.ini"});

    ASSERT_TRUE(report.IsOk()) << report.GetError().Message();
    EXPECT_EQ(report.Unwrap().source,
              duct::editor_framework::EditorLayoutLoadReport::Source::ProjectRecommended);
    EXPECT_TRUE(report.Unwrap().loaded);
    EXPECT_TRUE(report.Unwrap().recovered);
    EXPECT_EQ(
        report.Unwrap().recoveryReason,
        duct::editor_framework::EditorLayoutLoadReport::RecoveryReason::UnsupportedOrNativeLayout);
    EXPECT_FALSE(layout.NeedsBuiltInDefaultLayout());
}

TEST(EditorPanelRegistry, OpenStateResetsToDescriptorDefault) {
    auto panels = MakePanels();
    auto inspector = panels.Find("duct.inspector");
    ASSERT_TRUE(inspector.IsOk()) << inspector.GetError().Message();

    ASSERT_TRUE(panels.IsOpen(inspector.Unwrap()).Unwrap());
    ASSERT_TRUE(panels.SetOpen(inspector.Unwrap(), false).IsOk());
    EXPECT_FALSE(panels.IsOpen(inspector.Unwrap()).Unwrap());

    ASSERT_TRUE(panels.ResetOpenStates().IsOk());
    EXPECT_TRUE(panels.IsOpen(inspector.Unwrap()).Unwrap());
}
