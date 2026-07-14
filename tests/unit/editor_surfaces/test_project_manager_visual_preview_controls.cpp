#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/project_manager_visual_preview_controls.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"

#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <utility>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "FontResolver: invalid font specification",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct ControlsFixture {
    duct::ui_theme::UiThemeRuntimeStore theme{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};
    duct::editor::ProjectManagerVisualPreviewColors colors{};
    duct::editor::ProjectManagerVisualPreviewFonts fonts{};

    ControlsFixture() {
        FontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::PreviewGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());

        auto appliedIcons = icons.ApplyAtlases(kGeneratedTestAtlases,
                                               duct::ui_runtime::GeneratedEditorIconManifest());
        EXPECT_TRUE(appliedIcons.IsOk()) << appliedIcons.GetError().Message();
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
        policyDesc.availability = &availability;
        policyDesc.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policyDesc).IsOk());

        ui = duct::ui_runtime::UiDrawContext{
            .theme = &theme,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
        auto resolvedColors = duct::editor::ResolveProjectManagerVisualPreviewColors(theme);
        EXPECT_TRUE(resolvedColors.IsOk()) << resolvedColors.GetError().Message();
        colors = resolvedColors.Unwrap();
        auto resolvedFonts = duct::editor::ResolveProjectManagerVisualPreviewFonts(resolver, 1.0F);
        EXPECT_TRUE(resolvedFonts.IsOk()) << resolvedFonts.GetError().Message();
        fonts = resolvedFonts.Unwrap();
    }
};

template <typename ResultType, typename Draw>
[[nodiscard]] auto DrawControlFrame(duct::dgui::DguiRuntime& runtime, ControlsFixture& fixture,
                                    Draw&& draw) -> duct::Result<ResultType> {
    duct::dgui::test::ImGuiWindowScope window{"project manager visual controls", 760.0F, 720.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<ResultType>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        static_cast<void>(frame.Abort());
        return duct::Result<ResultType>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const duct::editor::ProjectManagerVisualCanvasContext context{
        .dgui = &frame.Context(),
        .canvas = canvas,
        .icons = fixture.icons,
        .colors = fixture.colors,
        .fonts = fixture.fonts,
    };
    auto result = draw(context);
    if (result.IsOk()) {
        auto ended = frame.End();
        EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    } else {
        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    }
    return result;
}

template <typename ResultType, typename Draw>
[[nodiscard]] auto ClickControl(duct::dgui::DguiRuntime& runtime, ControlsFixture& fixture, float x,
                                float y, Draw&& draw) -> duct::Result<ResultType> {
    auto baseline = DrawControlFrame<ResultType>(runtime, fixture, draw);
    if (baseline.IsErr()) {
        return baseline;
    }
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawControlFrame<ResultType>(runtime, fixture, draw);
    if (pressed.IsErr()) {
        return pressed;
    }
    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    return DrawControlFrame<ResultType>(runtime, fixture, draw);
}

} // namespace

TEST(ProjectManagerVisualControls, ProjectToolbarReturnsImportAndScanClicks) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    duct::dgui::DguiRuntime runtime;
    char search[128]{};
    constexpr std::array actions{
        duct::editor::ProjectManagerVisualToolbarActionDesc{
            .stableId = "new", .label = "New", .width = 100.0F},
        duct::editor::ProjectManagerVisualToolbarActionDesc{
            .stableId = "import", .label = "Import", .width = 100.0F},
        duct::editor::ProjectManagerVisualToolbarActionDesc{
            .stableId = "scan", .label = "Scan", .width = 100.0F},
    };
    const auto draw = [&](const duct::editor::ProjectManagerVisualCanvasContext& context) {
        return duct::editor::DrawProjectManagerVisualProjectToolbar(
            context, duct::editor::ProjectManagerVisualProjectToolbarDesc{
                         .min = duct::dgui::DguiVec2{0.0F, 0.0F},
                         .max = duct::dgui::DguiVec2{700.0F, 100.0F},
                         .actions = actions,
                         .outerMargin = 10.0F,
                         .searchBuffer = search,
                         .searchBufferSize = sizeof(search),
                     });
    };

    auto import = ClickControl<duct::editor::ProjectManagerVisualProjectToolbarResult>(
        runtime, fixture, 168.0F, 38.0F, draw);
    ASSERT_TRUE(import.IsOk()) << import.GetError().Message();
    EXPECT_TRUE(import.Unwrap().importProjectClicked);

    auto scan = ClickControl<duct::editor::ProjectManagerVisualProjectToolbarResult>(
        runtime, fixture, 276.0F, 38.0F, draw);
    ASSERT_TRUE(scan.IsOk()) << scan.GetError().Message();
    EXPECT_TRUE(scan.Unwrap().scanFolderClicked);
}

TEST(ProjectManagerVisualControls, ProjectDetailReturnsEveryNonModalActionClick) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto draw = [](const duct::editor::ProjectManagerVisualCanvasContext& context) {
        return duct::editor::DrawProjectManagerVisualProjectDetail(
            context, duct::editor::ProjectManagerVisualProjectDetailDesc{
                         .name = "Project",
                         .path = "D:/project",
                         .engineVersion = "Duct",
                         .created = "Today",
                         .lastEdited = "Today",
                         .projectType = "C++",
                         .min = duct::dgui::DguiVec2{0.0F, 0.0F},
                         .max = duct::dgui::DguiVec2{360.0F, 600.0F},
                     });
    };

    auto open = ClickControl<duct::editor::ProjectManagerVisualProjectDetailResult>(
        runtime, fixture, 180.0F, 135.0F, draw);
    ASSERT_TRUE(open.IsOk()) << open.GetError().Message();
    EXPECT_TRUE(open.Unwrap().openProjectClicked);
    auto folder = ClickControl<duct::editor::ProjectManagerVisualProjectDetailResult>(
        runtime, fixture, 180.0F, 195.0F, draw);
    ASSERT_TRUE(folder.IsOk()) << folder.GetError().Message();
    EXPECT_TRUE(folder.Unwrap().openProjectFolderClicked);
    auto duplicate = ClickControl<duct::editor::ProjectManagerVisualProjectDetailResult>(
        runtime, fixture, 180.0F, 255.0F, draw);
    ASSERT_TRUE(duplicate.IsOk()) << duplicate.GetError().Message();
    EXPECT_TRUE(duplicate.Unwrap().duplicateProjectClicked);
    auto rename = ClickControl<duct::editor::ProjectManagerVisualProjectDetailResult>(
        runtime, fixture, 180.0F, 375.0F, draw);
    ASSERT_TRUE(rename.IsOk()) << rename.GetError().Message();
    EXPECT_TRUE(rename.Unwrap().renameProjectClicked);
}

TEST(ProjectManagerVisualControls, TemplateDetailReturnsOpenFolderClick) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto layout =
        duct::editor::ResolveProjectManagerTemplateDetailActionsLayout(360.0F, 600.0F, false);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    const auto draw = [](const duct::editor::ProjectManagerVisualCanvasContext& context) {
        return duct::editor::DrawProjectManagerVisualTemplateDetail(
            context, duct::editor::ProjectManagerVisualTemplateDetailDesc{
                         .name = "Template",
                         .category = "Core",
                         .descriptionLine1 = "Description",
                         .descriptionLine2 = "Continued",
                         .engineVersion = "Duct",
                         .min = duct::dgui::DguiVec2{0.0F, 0.0F},
                         .max = duct::dgui::DguiVec2{360.0F, 600.0F},
                         .hasTemplate = true,
                     });
    };
    const auto& openFolder = layout.Unwrap().openFolder;
    auto result = ClickControl<duct::editor::ProjectManagerVisualTemplateDetailResult>(
        runtime, fixture, openFolder.x + openFolder.width * 0.5F,
        openFolder.y + openFolder.height * 0.5F, draw);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().openTemplateFolderClicked);
}

TEST(ProjectManagerVisualControls, PathFieldReturnsBrowseClickWithoutChangingText) {
    duct::dgui::test::ImGuiContextGuard guard{800.0F, 760.0F};
    ControlsFixture fixture;
    duct::dgui::DguiRuntime runtime;
    char path[64] = "D:/projects";
    const auto draw = [&](const duct::editor::ProjectManagerVisualCanvasContext& context) {
        return duct::editor::DrawProjectManagerVisualPathField(context, "path", path, sizeof(path),
                                                               duct::dgui::DguiVec2{10.0F, 10.0F},
                                                               duct::dgui::DguiVec2{310.0F, 54.0F});
    };

    auto result = ClickControl<duct::editor::ProjectManagerVisualPathFieldResult>(
        runtime, fixture, 288.0F, 32.0F, draw);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().browseClicked);
    EXPECT_STREQ(path, "D:/projects");
}
