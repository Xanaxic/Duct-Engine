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

[[nodiscard]] auto MakePanels() -> duct::editor_framework::EditorPanelRegistry {
    duct::editor_framework::EditorPanelRegistry panels;
    auto viewport =
        panels.Register(std::make_unique<NullPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.viewport",
            .displayTitle = "Viewport",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Center,
            .openByDefault = true}));
    EXPECT_TRUE(viewport.IsOk()) << viewport.GetMessage();
    auto inspector =
        panels.Register(std::make_unique<NullPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.inspector",
            .displayTitle = "Inspector",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Right,
            .openByDefault = true}));
    EXPECT_TRUE(inspector.IsOk()) << inspector.GetMessage();
    auto project =
        panels.Register(std::make_unique<NullPanel>(duct::editor_framework::EditorPanelDesc{
            .stableName = "duct.project",
            .displayTitle = "Project",
            .defaultDockSlot = duct::editor_framework::EditorDockSlot::Bottom,
            .openByDefault = false}));
    EXPECT_TRUE(project.IsOk()) << project.GetMessage();
    return panels;
}

} // namespace

TEST(EditorLayoutManager, BuiltInDefaultProducesVersionedDuctBlob) {
    auto panels = MakePanels();
    duct::editor_framework::EditorLayoutManager layout;

    auto applied = layout.ApplyBuiltInDefaultLayout(
        duct::editor_framework::EditorBuiltInDefaultLayoutDesc{.dockspaceId = 42,
                                                               .dockspaceWidth = 1280.0F,
                                                               .dockspaceHeight = 720.0F,
                                                               .panels = &panels});
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();

    auto blob = layout.BuildDefaultLayoutIni();
    ASSERT_TRUE(blob.IsOk()) << blob.GetMessage();
    EXPECT_NE(blob.Unwrap().find("duct.editor.layout\nversion=1\n"), std::string::npos);
    EXPECT_NE(blob.Unwrap().find("dockspace=42\n"), std::string::npos);
    EXPECT_NE(blob.Unwrap().find("dockspace_width=1280"), std::string::npos);
    EXPECT_NE(blob.Unwrap().find("dockspace_height=720"), std::string::npos);
    EXPECT_NE(blob.Unwrap().find("panel=duct.viewport|slot=center|open=1\n"), std::string::npos);
    EXPECT_NE(blob.Unwrap().find("panel=duct.inspector|slot=right|open=1\n"), std::string::npos);
    EXPECT_NE(blob.Unwrap().find("panel=duct.project|slot=bottom|open=0\n"), std::string::npos);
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

    ASSERT_TRUE(report.IsOk()) << report.GetMessage();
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
    WriteText(recommended, "duct.editor.layout\n"
                           "version=1\n"
                           "dockspace=7\n"
                           "dockspace_width=800\n"
                           "dockspace_height=600\n"
                           "panel=duct.viewport|slot=center|open=1\n");

    duct::editor_framework::EditorLayoutManager layout;
    auto report = layout.Load(duct::editor_framework::EditorLayoutLoadDesc{
        .projectScope =
            duct::editor_framework::EditorLayoutProjectScope{
                .projectRecommendedLayoutPath = recommended, .userProjectLayoutPath = userProject},
        .globalUserLayoutPath = root / "global.ini"});

    ASSERT_TRUE(report.IsOk()) << report.GetMessage();
    EXPECT_EQ(report.Unwrap().source,
              duct::editor_framework::EditorLayoutLoadReport::Source::ProjectRecommended);
    EXPECT_TRUE(report.Unwrap().loaded);
    EXPECT_TRUE(report.Unwrap().recovered);
    EXPECT_EQ(
        report.Unwrap().recoveryReason,
        duct::editor_framework::EditorLayoutLoadReport::RecoveryReason::UnsupportedOrNativeLayout);
    EXPECT_FALSE(layout.NeedsBuiltInDefaultLayout());
}

TEST(EditorLayoutManager, SaveWritesVersionedBlobOnlyAfterExplicitSave) {
    const auto root = TestRoot();
    std::filesystem::remove_all(root);
    auto panels = MakePanels();
    const auto global = root / "global" / "layout.ini";

    duct::editor_framework::EditorLayoutManager layout;
    auto applied = layout.ApplyBuiltInDefaultLayout(
        duct::editor_framework::EditorBuiltInDefaultLayoutDesc{.dockspaceId = 11,
                                                               .dockspaceWidth = 1024.0F,
                                                               .dockspaceHeight = 768.0F,
                                                               .panels = &panels});
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();

    auto saved = layout.Save(duct::editor_framework::EditorLayoutSaveDesc{
        .globalUserLayoutPath = global,
        .target = duct::editor_framework::EditorLayoutSaveDesc::Target::GlobalUser});
    ASSERT_TRUE(saved.IsOk()) << saved.GetMessage();

    const auto savedText = ReadText(global);
    EXPECT_NE(savedText.find("duct.editor.layout\nversion=1\n"), std::string::npos);
    EXPECT_NE(savedText.find("dockspace=11\n"), std::string::npos);
}
