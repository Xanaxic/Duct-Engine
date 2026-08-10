#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/editor_surfaces/editor_work_tray_surface.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <limits>
#include <utility>
#include <variant>

namespace {

using namespace duct::editor;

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
inline constexpr std::array kOutputChannels{
    EditorOutputLogChannelModel{.stableId = "all", .label = "All Channels", .allChannels = true},
    EditorOutputLogChannelModel{.stableId = "compiler", .label = "Compiler"},
};
inline constexpr std::array kConsoleContexts{
    EditorConsoleContextModel{.stableId = "editor", .label = "Editor"},
    EditorConsoleContextModel{.stableId = "game", .label = "Game"},
};

class TestFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct OutputLogFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;
    EditorWorkTrayFonts fonts;

    OutputLogFixture() {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
        const auto* current = theme.Current();
        EXPECT_NE(current, nullptr);
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Body)],
            .annotation =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Annotation)],
        };
    }
};

[[nodiscard]] constexpr auto MakeWorkTrayStyle() noexcept -> EditorWorkTrayStyle {
    return {.canvas = 0xFF141414U,
            .browser = 0xFF181818U,
            .panel = 0xFF202020U,
            .toolbar = 0xFF1C1C1CU,
            .raised = 0xFF262626U,
            .raisedHover = 0xFF343434U,
            .inset = 0xFF171717U,
            .border = 0xFF383838U,
            .borderStrong = 0xFF505050U,
            .divider = 0xFF323232U,
            .shadow = 0x66000000U,
            .text = 0xFFD0D0D0U,
            .textSecondary = 0xFFA8A8A8U,
            .textMuted = 0xFF787878U,
            .accent = 0xFF2080F5U,
            .accentHigh = 0xFF3D9AFFU,
            .surfaceSelected = 0xFF3F3833U,
            .warning = 0xFF4FC7F9U,
            .error = 0xFF665BF0U,
            .success = 0xFF8BD273U};
}

[[nodiscard]] auto DrawOutputLog(duct::dgui::DguiRuntime& runtime, OutputLogFixture& fixture)
    -> duct::Result<EditorOutputLogResult> {
    duct::dgui::test::ImGuiWindowScope window{"output-log", 900.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<EditorOutputLogResult>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<EditorOutputLogResult>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<EditorOutputLogResult>::Err(std::move(input).TakeError());
    }
    auto result = DrawEditorOutputLog(
        canvas, frame.Context(),
        {.rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 880.0F, .y = 370.0F}},
         .model = {.channels = kOutputChannels, .activeChannelId = "all"},
         .fonts = fixture.fonts,
         .style = MakeWorkTrayStyle(),
         .input = input.Unwrap()});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<EditorOutputLogResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto DrawConsole(duct::dgui::DguiRuntime& runtime, OutputLogFixture& fixture)
    -> duct::Result<EditorConsoleResult> {
    duct::dgui::test::ImGuiWindowScope window{"console", 900.0F, 400.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<EditorConsoleResult>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<EditorConsoleResult>::Err(std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<EditorConsoleResult>::Err(std::move(input).TakeError());
    }
    auto result = DrawEditorConsole(
        canvas, frame.Context(),
        {.rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 880.0F, .y = 370.0F}},
         .model = {.contexts = kConsoleContexts, .activeContextId = "editor"},
         .fonts = fixture.fonts,
         .style = MakeWorkTrayStyle(),
         .input = input.Unwrap()});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<EditorConsoleResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto FindOpenPopup() noexcept -> const ImGuiWindow* {
    if (GImGui == nullptr) {
        return nullptr;
    }
    for (const ImGuiWindow* window : GImGui->Windows) {
        if ((window->Flags & ImGuiWindowFlags_Popup) != 0) {
            return window;
        }
    }
    return nullptr;
}

TEST(EditorWorkTrayLayout, ComputesOneDrawerGeometryForShellAndViewportOcclusion) {
    auto layout = ComputeEditorWorkTrayLayout({
        .viewport = {.min = {.x = 300.0F, .y = 100.0F}, .max = {.x = 2100.0F, .y = 900.0F}},
        .strip = {.min = {.x = 300.0F, .y = 904.0F}, .max = {.x = 2100.0F, .y = 933.0F}},
        .preferredDrawerHeight = 300.0F,
    });

    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_TRUE(layout.Unwrap().open);
    EXPECT_FLOAT_EQ(layout.Unwrap().drawerHeight, 300.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().drawer.min.y, 633.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().header.max.y, 662.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().content.min.y, 662.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().content.max.y, 933.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().resizeHandle.min.y, 630.0F);
}

TEST(EditorWorkTrayLayout, ClampsDrawerAndKeepsClosedStripIndependent) {
    constexpr duct::dgui::DguiRect kViewport{.min = {.x = 10.0F, .y = 20.0F},
                                             .max = {.x = 1010.0F, .y = 620.0F}};
    constexpr duct::dgui::DguiRect kStrip{.min = {.x = 10.0F, .y = 624.0F},
                                          .max = {.x = 1010.0F, .y = 653.0F}};
    auto minimum = ComputeEditorWorkTrayLayout(
        {.viewport = kViewport, .strip = kStrip, .preferredDrawerHeight = 1.0F});
    auto maximum = ComputeEditorWorkTrayLayout(
        {.viewport = kViewport, .strip = kStrip, .preferredDrawerHeight = 900.0F});
    auto closed = ComputeEditorWorkTrayLayout(
        {.viewport = kViewport, .strip = kStrip, .preferredDrawerHeight = 300.0F, .open = false});

    ASSERT_TRUE(minimum.IsOk());
    ASSERT_TRUE(maximum.IsOk());
    ASSERT_TRUE(closed.IsOk());
    EXPECT_FLOAT_EQ(minimum.Unwrap().drawerHeight, 220.0F);
    EXPECT_FLOAT_EQ(maximum.Unwrap().drawerHeight, 504.0F);
    EXPECT_FALSE(closed.Unwrap().open);
    EXPECT_FLOAT_EQ(closed.Unwrap().drawerHeight, 0.0F);
    EXPECT_FLOAT_EQ(closed.Unwrap().strip.Width(), kStrip.Width());
}

TEST(EditorWorkTrayLayout, RejectsAStripThatOverlapsTheViewport) {
    EXPECT_TRUE(
        ComputeEditorWorkTrayLayout(
            {
                .viewport = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 1010.0F, .y = 620.0F}},
                .strip = {.min = {.x = 10.0F, .y = 619.0F}, .max = {.x = 1010.0F, .y = 648.0F}},
                .preferredDrawerHeight = 300.0F,
            })
            .IsErr());
}

TEST(EditorWorkTrayLayout, ReservesANonOverlayGutterOnlyForOverflow) {
    auto fitting = ComputeEditorWorkTrayScrollMetrics(180.0F, 180.0F, 1.25F);
    auto overflowing = ComputeEditorWorkTrayScrollMetrics(180.0F, 224.0F, 1.25F);

    ASSERT_TRUE(fitting.IsOk());
    ASSERT_TRUE(overflowing.IsOk());
    EXPECT_FALSE(fitting.Unwrap().visible);
    EXPECT_FLOAT_EQ(fitting.Unwrap().gutterWidth, 0.0F);
    EXPECT_TRUE(overflowing.Unwrap().visible);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().gutterWidth, 13.75F);
    EXPECT_FLOAT_EQ(overflowing.Unwrap().maximumOffset, 44.0F);
    EXPECT_TRUE(ComputeEditorWorkTrayScrollMetrics(0.0F, 10.0F, 1.0F).IsErr());
}

TEST(EditorWorkTrayContract, RejectsInvalidTabAndDrawerHeight) {
    EXPECT_TRUE(ValidateEditorWorkTrayModel({}).IsOk());
    EXPECT_TRUE(
        ValidateEditorWorkTrayModel({.activeTab = static_cast<EditorWorkTrayTab>(255)}).IsErr());
    EXPECT_TRUE(ValidateEditorWorkTrayModel(
                    {.preferredDrawerHeight = std::numeric_limits<float>::quiet_NaN()})
                    .IsErr());
}

TEST(EditorConsoleContract, RequiresStableUniqueContextsAndTranscriptEntries) {
    constexpr std::array contexts{EditorConsoleContextModel{"editor", "Editor"},
                                  EditorConsoleContextModel{"game", "Game"}};
    constexpr std::array transcript{
        EditorConsoleTranscriptEntryModel{"entry-1", "Editor", "stat fps", "FPS: 117.3"}};
    const EditorConsoleModel valid{
        .contexts = contexts, .transcript = transcript, .activeContextId = "editor"};
    EXPECT_TRUE(ValidateEditorConsoleModel(valid).IsOk());

    auto missingActive = valid;
    missingActive.activeContextId = "script";
    EXPECT_TRUE(ValidateEditorConsoleModel(missingActive).IsErr());
    constexpr std::array duplicateContexts{EditorConsoleContextModel{"editor", "Editor"},
                                           EditorConsoleContextModel{"editor", "Game"}};
    auto duplicate = valid;
    duplicate.contexts = duplicateContexts;
    EXPECT_TRUE(ValidateEditorConsoleModel(duplicate).IsErr());
}

TEST(EditorOutputLogContract, RequiresStableFiltersEntriesAndExpansionTargets) {
    constexpr std::array channels{EditorOutputLogChannelModel{"all", "All Channels", true},
                                  EditorOutputLogChannelModel{"compiler", "Compiler"}};
    constexpr std::array entries{
        EditorOutputLogEntryModel{"shader", "22:41:06", EditorOutputLogSeverity::Error, "compiler",
                                  "Shader compilation failed", "duct_surface.glsl:128",
                                  EditorOutputLogEntryAction::OpenSource}};
    const EditorOutputLogModel valid{.channels = channels,
                                     .entries = entries,
                                     .activeChannelId = "all",
                                     .expandedEntryId = "shader"};
    EXPECT_TRUE(ValidateEditorOutputLogModel(valid).IsOk());

    auto missingChannel = valid;
    missingChannel.activeChannelId = "renderer";
    EXPECT_TRUE(ValidateEditorOutputLogModel(missingChannel).IsErr());
    auto missingExpansion = valid;
    missingExpansion.expandedEntryId = "missing";
    EXPECT_TRUE(ValidateEditorOutputLogModel(missingExpansion).IsErr());
    constexpr std::array missingEntryChannel{
        EditorOutputLogEntryModel{"shader", "22:41:06", EditorOutputLogSeverity::Error, "renderer",
                                  "Shader compilation failed", "duct_surface.glsl:128",
                                  EditorOutputLogEntryAction::OpenSource}};
    auto invalidEntryChannel = valid;
    invalidEntryChannel.entries = missingEntryChannel;
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidEntryChannel).IsErr());
    constexpr std::array duplicateAggregate{
        EditorOutputLogChannelModel{"all", "All Channels", true},
        EditorOutputLogChannelModel{"everything", "Everything", true},
        EditorOutputLogChannelModel{"compiler", "Compiler"}};
    auto invalidAggregate = valid;
    invalidAggregate.channels = duplicateAggregate;
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidAggregate).IsErr());
    constexpr std::array nonSourceEntries{
        EditorOutputLogEntryModel{"script", "22:41:06", EditorOutputLogSeverity::Warning,
                                  "compiler", "Deprecated API used", "script.lua:14"}};
    auto invalidExpansionTarget = valid;
    invalidExpansionTarget.entries = nonSourceEntries;
    invalidExpansionTarget.expandedEntryId = "script";
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidExpansionTarget).IsErr());
    auto invalidOpenedTarget = invalidExpansionTarget;
    invalidOpenedTarget.expandedEntryId = {};
    invalidOpenedTarget.openedEntryId = "script";
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidOpenedTarget).IsErr());
    auto invalidSeverity = valid;
    invalidSeverity.severity = static_cast<EditorOutputLogSeverity>(255);
    EXPECT_TRUE(ValidateEditorOutputLogModel(invalidSeverity).IsErr());
}

TEST(EditorOutputLogPresentation, UsesRuntimeCountsAndKeepsTheRootDiagnosticVisible) {
    const EditorOutputLogCounts counts{.errors = 12, .warnings = 7, .messages = 31};
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(EditorOutputLogSeverity::Error, counts),
              "Error 12");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(EditorOutputLogSeverity::Warning, counts),
              "Warning 7");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(EditorOutputLogSeverity::Info, counts), "Info");
    EXPECT_EQ(detail::OutputLogSeverityControlLabel(EditorOutputLogSeverity::Debug, counts),
              "Debug");

    constexpr std::string_view diagnostic =
        "[Rendering/InvalidState] resource state mismatch @ frame_graph.cpp:42\n"
        "  context: DrawScene @ editor_product_surface.cpp:1785";
    EXPECT_EQ(detail::OutputLogCollapsedMessage(diagnostic),
              "[Rendering/InvalidState] resource state mismatch @ frame_graph.cpp:42");
    EXPECT_EQ(detail::OutputLogCollapsedMessage("single-line warning"), "single-line warning");
}

TEST(EditorOutputLogInteraction, ChannelDropdownCommitsTheChosenStableIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    duct::dgui::DguiRuntime runtime;

    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 29.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 29.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawOutputLog(runtime, fixture);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().intents.empty());
    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());

    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    ASSERT_TRUE(popup->DC.CursorMaxPos.y > popup->DC.CursorStartPos.y);
    const float optionX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float optionY = popup->DC.CursorStartPos.y +
                          (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) * 0.75F;

    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawOutputLog(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto selected = DrawOutputLog(runtime, fixture);

    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_EQ(selected.Unwrap().intents.size(), 1U);
    const auto* channel =
        std::get_if<EditorSetOutputLogChannelIntent>(&selected.Unwrap().intents.front());
    ASSERT_NE(channel, nullptr);
    EXPECT_EQ(channel->stableId, "compiler");
}

TEST(EditorConsoleInteraction, ContextDropdownOpensWithoutCyclingAndCommitsChosenIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(900.0F, 400.0F);
    OutputLogFixture fixture;
    duct::dgui::DguiRuntime runtime;

    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 28.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(76.0F, 28.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto opened = DrawConsole(runtime, fixture);
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_TRUE(opened.Unwrap().intents.empty());
    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());

    const ImGuiWindow* popup = FindOpenPopup();
    ASSERT_NE(popup, nullptr);
    ASSERT_TRUE(popup->DC.CursorMaxPos.y > popup->DC.CursorStartPos.y);
    const float optionX = (popup->WorkRect.Min.x + popup->WorkRect.Max.x) * 0.5F;
    const float optionY = popup->DC.CursorStartPos.y +
                          (popup->DC.CursorMaxPos.y - popup->DC.CursorStartPos.y) * 0.75F;

    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawConsole(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(optionX, optionY);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto selected = DrawConsole(runtime, fixture);

    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_EQ(selected.Unwrap().intents.size(), 1U);
    const auto* context =
        std::get_if<EditorSetConsoleContextIntent>(&selected.Unwrap().intents.front());
    ASSERT_NE(context, nullptr);
    EXPECT_EQ(context->stableId, "game");
}

} // namespace
